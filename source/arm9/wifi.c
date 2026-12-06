#include "app.h"
#include <dswifi9.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include <fat.h>
#include <stdlib.h>
#include <sys/stat.h>

// ---------------------------------------------------------------------------
// WiFi + persistence (FAT: /google4ds/*.ini)
// ---------------------------------------------------------------------------

// Vide par defaut : recherche DIRECTE depuis la DS (aucun serveur requis).
// Renseignee, cette URL active une passerelle/instance optionnelle.
char g_gateway[128] = "";

#define CFG_DIR  "/google4ds"
#define CFG_FILE "/google4ds/config.ini"
#define WIFI_FILE "/google4ds/wifi.ini"

static SavedNet g_saved[8];
static int g_nsaved = 0;

int wifiInit(void) {
    return Wifi_InitDefault(false) ? 0 : -1;
}

int wifiStartScan(void) {
    static const WlanBssScanFilter filter = {
        .channel_mask = UINT32_MAX,
        .target_bssid = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
    };
    return wfcBeginScan(&filter) ? 0 : -1;
}

WlanBssDesc* wifiScanGet(unsigned* count) {
    return wfcGetScanBssList(count);
}

int wifiStatus(void) {
    return Wifi_AssocStatus();
}

// progression d'une tentative de connexion (affichage en direct)
static void (*g_connProgress)(int status) = NULL;

void wifiSetConnProgress(void (*cb)(int status)) {
    g_connProgress = cb;
}

// Type de securite annonce par le reseau (bits 4..7 = WPA/WPA2, 1..3 = WEP)
const char* wifiAuthName(WlanBssDesc* ap) {
    unsigned mask = ap->auth_mask;
    if (mask & 0xF0) {
        unsigned t = 31 - __builtin_clz(mask & 0xF0);
        return (t == 5 || t == 7) ? "WPA2" : "WPA";
    }
    if (mask & 0x0E) return "WEP";
    return "Ouvert";
}

int wifiIsOpen(WlanBssDesc* ap) {
    return (ap->auth_mask & 0xFE) == 0;
}

u32 wifiIP(void) {
    return Wifi_GetIP();
}

static WlanBssAuthType authMaskToType(unsigned mask) {
    return mask ? (WlanBssAuthType)(31 - __builtin_clz(mask)) : WlanBssAuthType_Open;
}

int wifiConnect(WlanBssDesc* ap, const char* key, char* err, int errlen) {
    static WlanAuthData auth;   // must live in main RAM, not DTCM stack
    memset(&auth, 0, sizeof(auth));
    ap->auth_type = authMaskToType(ap->auth_mask);

    if (ap->auth_type != WlanBssAuthType_Open) {
        int klen = key ? strlen(key) : 0;
        if (ap->auth_type < WlanBssAuthType_WPA_PSK_TKIP) {
            if (klen == WLAN_WEP_40_LEN) ap->auth_type = WlanBssAuthType_WEP_40;
            else if (klen == WLAN_WEP_104_LEN) ap->auth_type = WlanBssAuthType_WEP_104;
            else if (klen == WLAN_WEP_128_LEN) ap->auth_type = WlanBssAuthType_WEP_128;
            else {
                snprintf(err, errlen, "Cle WEP invalide (10/26/58 car.)");
                return -1;
            }
            memcpy(auth.wep_key, key, klen);
        } else {
            if (klen < 8) {
                snprintf(err, errlen, "Cle WPA trop courte (8 car. min)");
                return -1;
            }
            if (wifiWpaDerivePmk(auth.wpa_psk, ap->ssid, ap->ssid_len,
                                 key, klen) != 0) {
                snprintf(err, errlen, "WPA : derivation de cle impossible");
                return -1;
            }
        }
    }

    // Voie privilegiee : MEME mecanisme que la connexion aux slots de la
    // console (qui fonctionne) : slot construit en RAM + scan cible par SSID
    // + association via le chemin slot de dswifi.
    if (ap->ssid_len > 0 && ap->ssid_len <= 32) {
        static WfcConnSlotEx slot;  // main RAM
        memset(&slot, 0, sizeof(slot));
        memcpy(slot.base.ssid, ap->ssid, ap->ssid_len);
        slot.base.ssid_len = ap->ssid_len;
        if (ap->auth_type < WlanBssAuthType_WPA_PSK_TKIP) {
            slot.base.conn_type = WfcConnType_WepNormal;
            slot.base.wep_mode = (u8)ap->auth_type;  // 1/2/3 = WfcWepMode 40/104/128
            slot.base.wep_is_ascii = 1;
            memcpy(slot.base.wep_keys[0], key, strlen(key));
        } else {
            slot.base.conn_type = WfcConnType_WpaNormal;
            slot.wpa_mode = (u8)ap->auth_type;
            memcpy(slot.wpa_pmk, auth.wpa_psk, WLAN_WPA_PSK_LEN);
        }

        wfcClearConnSlots();
        if (!wfcLoadSlotEx(&slot)) {
            snprintf(err, errlen, "wfcLoadSlotEx a echoue");
            return -1;
        }
        if (wfcBeginAutoConnect())
            goto wait;
        wfcClearConnSlots();
        wlmgrDisassociate();
        // si le demarrage a echoue : retomber sur la voie directe
    }

    if (!wfcBeginConnect(ap, &auth)) {
        snprintf(err, errlen, "wfcBeginConnect a echoue");
        return -1;
    }

wait:
    int ticks = 0;
    int lastSt = -1;
    int sawProgress = 0;
    while (1) {
        swiWaitForVBlank();
        int st = Wifi_AssocStatus();
        if (st != lastSt) {
            lastSt = st;
            if (g_connProgress) g_connProgress(st);
        }
        if (st == ASSOCSTATUS_ASSOCIATED) return 0;
        if (st != ASSOCSTATUS_DISCONNECTED) sawProgress = 1;
        else if (sawProgress) break;      // echec apres avoir commence
        if (++ticks > 60 * 30) break;     // ~30 s max
    }
    if (ap->auth_type >= WlanBssAuthType_WPA_PSK_TKIP && !isDSiMode())
        snprintf(err, errlen, "WPA : mode DSi requis");
    else {
        snprintf(err, errlen, "Connexion impossible (etat %d, raison %u)",
                 lastSt, wfcGetLastDiscReason());
    }
    return -1;
}

// ---------------------------------------------------------------------------
// trace du handshake WPA ecrite par l'ARM7 en RAM partagee (0x02001000),
// traduite ici en phrases simples + conclusion automatique :
// 10=msg2 envoye (keyinfo)  11=assoc  21=verif MIC (1 ok / 2 echec)
// 22=GTK dechiffre  23=GTK echoue  25=msg4 envoye  30=deconnexion (raison)
// 40=PMK chargee (somme 16 bits) -- 8 derniers evenements
// ---------------------------------------------------------------------------
void wifiDiagnose(char* evtxt, int evlen, char* concl, int conlen) {
    volatile u32* t = (volatile u32*)0x02001000;
    u32 seq = t[0];
    if (!seq) {
        snprintf(evtxt, evlen, "Aucune trace : l'echec a lieu avant l'association.");
        snprintf(concl, conlen,
                 "Conclusion: le reseau n'a pas repondu. Verifiez le nom du reseau"
                 " et rapprochez-vous de la box, puis reessayez.");
        return;
    }
    int n = seq > 8 ? 8 : (int)seq;
    u32 ev[8];
    for (int i = 0; i < n; i++)
        ev[i] = t[1 + ((seq - n + i) & 7)];

    int pos = 0;
    int sawMsg2 = 0, micOk = 0, micFail = 0;
    unsigned reason = 0xFFFF, pmkSum = 0;
    int havePmk = 0;
    for (int i = 0; i < n; i++) {
        unsigned e = ev[i] >> 24, a = ev[i] & 0xFFFFFF;
        const char* w = NULL;
        if (e == 0x11) w = "association envoyee";
        else if (e == 0x40) { pmkSum = a; havePmk = 1; }
        else if (e == 0x10) { sawMsg2 = 1; w = "reponse envoyee a la box"; }
        else if (e == 0x21 && a == 1) { micOk = 1; w = "box: cle VALIDE"; }
        else if (e == 0x21 && a == 2) { micFail = 1; w = "box: verif ECHEC"; }
        else if (e == 0x22) w = "cle de groupe recue";
        else if (e == 0x23) w = "cle de groupe: ECHEC";
        else if (e == 0x25) w = "confirmation finale envoyee";
        else if (e == 0x30) { reason = a; w = "deconnexion"; }
        if (w) pos += snprintf(evtxt + pos, evlen - pos, "%s%s",
                               pos ? " > " : "", w);
    }
    if (havePmk && pos < evlen - 24)
        pos += snprintf(evtxt + pos, evlen - pos, "  [cle interne: %04lX]",
                        (unsigned long)pmkSum);
    if (reason != 0xFFFF && pos < evlen - 32)
        pos += snprintf(evtxt + pos, evlen - pos, "  [code %lu]",
                        (unsigned long)reason);

    if (micOk)
        snprintf(concl, conlen,
                 "Conclusion: votre cle est CORRECTE (la box l'a validee)."
                 " Le probleme vient d'ailleurs: reessayez, ou testez un autre reseau."
                 " Notez le code [cle interne: XXXX] affiche.");
    else if (micFail)
        snprintf(concl, conlen,
                 "Conclusion: CLE INCORRECTE. Retapez la cle WiFi"
                 " (attention aux majuscules et aux chiffres)."
                 " Notez le code [cle interne: XXXX] affiche.");
    else if (sawMsg2 && reason == 23)
        snprintf(concl, conlen,
                 "Conclusion: la box REFUSE notre reponse: cle probablement fausse."
                 " Retapez la cle (majuscules/chiffres), ou testez un autre reseau"
                 " (certains sont incompatibles avec la DSi)."
                 " Notez le code [cle interne: XXXX].");
    else if (sawMsg2)
        snprintf(concl, conlen,
                 "Conclusion: la box n'a pas repondu a notre reponse"
                 " (echange interrompu). Reessayez; si cela persiste," 
                 " la box est peut-etre incompatible avec la DSi.");
    else
        snprintf(concl, conlen,
                 "Conclusion: la box a refuse l'association."
                 " Rapprochez-vous de la box et reessayez.");
}

// ---------------------------------------------------------------------------
// connexions WiFi enregistrees dans la console (slots NVRAM 1-6)
// miroir de wfcLoadFromNvram : slots 1-3 reguliers (WEP), 4-6 etendus (WPA,
// DSi uniquement). Chaque slot est teste un par un.
// ---------------------------------------------------------------------------
typedef struct {
    WfcConnSlotEx ex;
    int num;    // 1..6
    int isEx;
} ConsoleSlot;

static int loadConsoleSlots(ConsoleSlot* out, int max) {
    unsigned off_slots = g_envExtraInfo->nvram_offset_div8 * 8
                       - 4 * sizeof(WfcConnSlot);
    int n = 0;
    memset(out, 0, max * sizeof(ConsoleSlot));

    // slots 4-6 etendus (WPA) : lus partout (pour detecter le cas "mode DS"
    // sans TWL) mais utilisables uniquement en mode DSi
    {
        unsigned off_ex = off_slots - 3 * sizeof(WfcConnSlotEx);
        for (int i = 0; i < 3 && n < max; i++) {
            ConsoleSlot* s = &out[n];
            memset(&s->ex, 0, sizeof(s->ex));
            if (!pmReadNvram(&s->ex, off_ex + i * sizeof(WfcConnSlotEx),
                             sizeof(WfcConnSlotEx)))
                continue;
            if (s->ex.base.conn_type == WfcConnType_Invalid)
                continue;
            if (svcGetCRC16(0, &s->ex.base, offsetof(WfcConnSlot, crc16))
                    != s->ex.base.crc16)
                continue;
            if (svcGetCRC16(0, &s->ex.base + 1,
                            offsetof(WfcConnSlotEx, crc16) - sizeof(WfcConnSlot))
                    != s->ex.crc16)
                continue;
            // Securite : si la console a stocke la phrase secrete (wpa_psk),
            // rederivons la PMK nous-memes (PBKDF2 software) au lieu de
            // supposer que le champ wpa_pmk contient une PMK valide.
            {
                const char* psk = s->ex.wpa_psk;
                unsigned plen = 0;
                while (plen < sizeof(s->ex.wpa_psk)
                       && (u8)psk[plen] >= 0x20 && (u8)psk[plen] < 0x7f)
                    plen++;
                if (plen >= 8 && plen < sizeof(s->ex.wpa_psk) && psk[plen] == 0) {
                    u8 pmk[32];
                    if (wifiWpaDerivePmk(pmk, s->ex.base.ssid,
                                         s->ex.base.ssid_len, psk, plen) == 0)
                        memcpy(s->ex.wpa_pmk, pmk, sizeof(pmk));
                }
            }
            s->num = 4 + i;
            s->isEx = 1;
            n++;
        }
    }

    // slots 1-3 reguliers (WEP)
    for (int i = 0; i < 3 && n < max; i++) {
        ConsoleSlot* s = &out[n];
        memset(&s->ex, 0, sizeof(s->ex));
        if (!pmReadNvram(&s->ex.base, off_slots + i * sizeof(WfcConnSlot),
                         sizeof(WfcConnSlot)))
            continue;
        if (s->ex.base.conn_type == WfcConnType_Invalid)
            continue;
        if (svcGetCRC16(0, &s->ex.base, offsetof(WfcConnSlot, crc16))
                != s->ex.base.crc16)
            continue;
        s->num = 1 + i;
        s->isEx = 0;
        n++;
    }
    return n;
}

int wifiTryConsoleSlots(WifiSlotProgress progress) {
    static ConsoleSlot slots[6];
    int n = loadConsoleSlots(slots, 6);
    if (n <= 0) return -1;

    int skippedWpa = 0;
    for (int i = 0; i < n; i++) {
        ConsoleSlot* s = &slots[i];
        if (s->isEx && !systemIsTwlMode()) {
            skippedWpa++;   // WPA impossible en mode DS
            continue;
        }
        char ssid[33];
        unsigned len = s->ex.base.ssid_len;
        if (len > 32) len = 32;
        memcpy(ssid, s->ex.base.ssid, len);
        ssid[len] = 0;
        if (progress) progress(s->num, ssid, -1);

        wfcClearConnSlots();
        if (s->isEx) {
            if (!wfcLoadSlotEx(&s->ex)) continue;
        } else {
            if (!wfcLoadSlot(&s->ex.base)) continue;
        }
        if (!wfcBeginAutoConnect()) continue;

        int ticks = 0;
        int lastSt = -1;
        int sawProgress = 0;
        while (1) {
            swiWaitForVBlank();
            int st = Wifi_AssocStatus();
            if (st != lastSt) {
                lastSt = st;
                if (progress) progress(s->num, ssid, st);
            }
            if (st == ASSOCSTATUS_ASSOCIATED) return s->num;
            if (st != ASSOCSTATUS_DISCONNECTED) sawProgress = 1;
            else if (sawProgress) break;   // echec apres avoir commence
            if (++ticks > 60 * 20) break;  // ~20 s max par slot
        }
        wlmgrDisassociate();
    }
    return skippedWpa ? -2 : 0;   // -2 = WiFi WPA present mais mode DS requis
}

// ---------------------------------------------------------------------------
// saved networks + config
// ---------------------------------------------------------------------------
static void ensureDir(void) {
    mkdir(CFG_DIR, 0777);
}

int savedLoad(SavedNet* out, int max) {
    if (g_nsaved == 0) {
        FILE* f = fopen(WIFI_FILE, "r");
        if (f) {
            char line[160];
            while (g_nsaved < 8 && fgets(line, sizeof(line), f)) {
                line[strcspn(line, "\r\n")] = 0;
                char* sep1 = strchr(line, '|');
                if (!sep1) continue;
                *sep1 = 0;
                char* sep2 = strchr(sep1 + 1, '|');
                char* key = sep2 ? sep2 + 1 : (char*)"";
                if (sep2) *sep2 = 0;
                SavedNet* s = &g_saved[g_nsaved];
                strncpy(s->ssid, line, sizeof(s->ssid) - 1);
                s->ssid[sizeof(s->ssid) - 1] = 0;
                strncpy(s->key, key, sizeof(s->key) - 1);
                s->key[sizeof(s->key) - 1] = 0;
                s->wpa = atoi(sep1 + 1);
                g_nsaved++;
            }
            fclose(f);
        }
    }
    int n = g_nsaved < max ? g_nsaved : max;
    memcpy(out, g_saved, n * sizeof(SavedNet));
    return n;
}

int savedFind(const char* ssid) {
    for (int i = 0; i < g_nsaved; i++)
        if (!strcmp(g_saved[i].ssid, ssid)) return i;
    return -1;
}

void savedAdd(const char* ssid, const char* key) {
    ensureDir();
    int idx = savedFind(ssid);
    if (idx < 0) {
        if (g_nsaved >= 8) return;
        idx = g_nsaved++;
        memset(&g_saved[idx], 0, sizeof(SavedNet));
        strncpy(g_saved[idx].ssid, ssid, sizeof(g_saved[idx].ssid) - 1);
    }
    strncpy(g_saved[idx].key, key, sizeof(g_saved[idx].key) - 1);
    g_saved[idx].key[sizeof(g_saved[idx].key) - 1] = 0;

    FILE* f = fopen(WIFI_FILE, "w");
    if (!f) return;
    for (int i = 0; i < g_nsaved; i++)
        fprintf(f, "%s|-1|%s\n", g_saved[i].ssid, g_saved[i].key);
    fclose(f);
}

void cfgLoad(void) {
    fatInitDefault();
    ensureDir();
    FILE* f = fopen(CFG_FILE, "r");
    if (f) {
        char line[192];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "gateway=", 8)) {
                strncpy(g_gateway, line + 8, sizeof(g_gateway) - 1);
                g_gateway[sizeof(g_gateway) - 1] = 0;
            } else if (!strncmp(line, "lang=", 5)) {
                langSet(atoi(line + 5));
            } else if (!strncmp(line, "theme=", 6)) {
                gfxSetTheme(atoi(line + 6));
            } else if (!strncmp(line, "kbd=", 4)) {
                kbSetLayout(atoi(line + 4));
            }
        }
        fclose(f);
    }
}

void cfgSave(void) {
    ensureDir();
    FILE* f = fopen(CFG_FILE, "w");
    if (!f) return;
    fprintf(f, "gateway=%s\n", g_gateway);
    fprintf(f, "lang=%d\n", langGet());
    fprintf(f, "theme=%d\n", gfxTheme());
    fprintf(f, "kbd=%d\n", kbLayoutGet());
    fclose(f);
}
