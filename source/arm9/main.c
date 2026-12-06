#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// Google for DS - main state machine & screens
//
// Rendu "sur changement" : les ecrans ne sont redessines qu'a l'entree dans un
// etat ou apres une action (evite le clignotement de l'ecran du haut).
// ---------------------------------------------------------------------------

enum {
    S_SPLASH, S_WIFI_AUTO, S_WIFI_SCAN, S_WIFI_PASS,
    S_HOME, S_TYPE, S_SEARCHING, S_RESULTS, S_DETAIL,
    S_SET, S_SET_KB,
};

static char query[MAX_QUERY] = "";
static char passbuf[72];
static char cfgbuf[160];
static Result results[MAX_RESULTS];
static Result cur;
static int nres = 0;
static int g_cat = CAT_GENERAL;
static int page = 0;
static int state = S_SPLASH;
static int needsRedraw = 1;
static int shift = 0;
static char apName[33];
static char apAuth[16] = "";
static char errMsg[96] = "";
static unsigned char* curImg = NULL;
static int curImgW = 0, curImgH = 0;
static char curImgUrl[224] = "";
static int curImgLoaded = 0;
static int wifiHadList = 0;
static int wifiSavedTried = 0;

#define RES_PER_PAGE 6
#define ROW_H 26

// ---------------------------------------------------------------------------
static void gotoState(int s) {
    state = s;
    needsRedraw = 1;
}

static void waitFrames(int n) {
    for (int i = 0; i < n; i++) {
        swiWaitForVBlank();
        gfxPresent();
    }
}

static void drawSearchBarTop(const char* text, int caret) {
    gfxClear(fbTop, col(C_BGTOP));
    fillRect(fbTop, 0, 0, SCR_W, 40, col(C_WHITE));
    fillRect(fbTop, 0, 38, SCR_W, 2, col(C_LGRAY));
    fillRect(fbTop, 4, 6, SCR_W - 8, 26, col(C_BARBG));
    rectOutline(fbTop, 4, 6, SCR_W - 8, 26, col(C_MGRAY));
    char tmp[MAX_QUERY + 2];
    snprintf(tmp, sizeof(tmp), "%s%s", text, caret ? "_" : " ");
    drawTextClip(fbTop, 10, 15, tmp, col(C_BLACK), SCR_W - 24);
}

static void drawTabs(u16* fb) {
    for (int i = 0; i < CAT_COUNT; i++) {
        int x = 2 + i * 51;
        u16 bg = (i == g_cat) ? col(C_SEL) : col(C_WHITE);
        fillRect(fb, x, 2, 49, 18, bg);
        rectOutline(fb, x, 2, 49, 18, col(C_MGRAY));
        const char* n = catName(i);
        drawText(fb, x + (49 - textW(n)) / 2, 7, n, col(C_BLACK));
    }
}

static void drawWrapped(u16* fb, int x, int y, int maxw, const char* s, u16 c) {
    char word[64];
    int cx = x;
    while (*s) {
        int wl = 0;
        while (*s && *s != ' ' && wl < 60) word[wl++] = *s++;
        word[wl] = 0;
        while (*s == ' ') s++;
        if (cx + textW(word) > x + maxw && cx > x) {
            cx = x;
            y += 10;
            if (y > SCR_H - 24) return;
        }
        drawTextClip(fb, cx, y, word, c, x + maxw - cx);
        cx += textW(word) + 8;
        if (cx > x + maxw) { cx = x; y += 10; }
    }
}

// ---------------------------------------------------------------------------
// splash / wifi
// ---------------------------------------------------------------------------
static void drawSplash(const char* msg) {
    drawBannerTop();
    gfxClear(fbBot, col(C_BGTOP));
    drawLogo(fbBot, (SCR_W - 64) / 2, 10, 64);
    drawText(fbBot, (SCR_W - textW(tr(TR_APP_NAME))) / 2, 80, tr(TR_APP_NAME), col(C_BLACK));
    drawText(fbBot, (SCR_W - textW(tr(TR_APP_AUTHOR))) / 2, 92, tr(TR_APP_AUTHOR), col(C_DGRAY));
    fillRect(fbBot, 20, 110, SCR_W - 40, 20, col(C_WHITE));
    rectOutline(fbBot, 20, 110, SCR_W - 40, 20, col(C_MGRAY));
    drawText(fbBot, 28, 116, msg, col(C_DGRAY));
}

static void splashFlash(const char* msg, int frames) {
    if (textW(msg) > SCR_W - 48) {
        drawSplash("");
        drawWrapped(fbBot, 28, 116, SCR_W - 56, msg, col(C_DGRAY));
    } else {
        drawSplash(msg);
    }
    gfxRequestFlip();
    waitFrames(frames);
}

// ecran de diagnostic WiFi : traduction lisible de la trace du handshake
// sur l'ecran du HAUT (lisible / photographiable), attend un appui sur A
static void showDiag(const char* err, int frames) {
    char ev[384], concl[256];
    wifiDiagnose(ev, sizeof(ev), concl, sizeof(concl));
    gfxClear(fbTop, col(C_WHITE));
    gfxClear(fbBot, col(C_BGTOP));
    drawLogo(fbBot, (SCR_W - 64) / 2, 10, 64);
    drawText(fbBot, (SCR_W - textW(tr(TR_APP_NAME))) / 2, 80,
             tr(TR_APP_NAME), col(C_BLACK));
    drawText(fbTop, 8, 4, "Diagnostic WiFi", col(C_BLACK));
    fillRect(fbTop, 8, 16, SCR_W - 16, 2, col(C_MGRAY));
    if (err && err[0]) {
        drawTextClip(fbTop, 8, 22, err, col(C_DGRAY), SCR_W - 16);
        drawWrapped(fbTop, 8, 36, SCR_W - 16, ev, col(C_DGRAY));
    } else {
        drawWrapped(fbTop, 8, 24, SCR_W - 16, ev, col(C_DGRAY));
    }
    fillRect(fbTop, 8, 96, SCR_W - 16, 2, col(C_LGRAY));
    drawWrapped(fbTop, 8, 104, SCR_W - 16, concl, col(C_BLACK));
    drawText(fbTop, 8, 180, "A : continuer", col(C_MGRAY));
    gfxRequestFlip();
    for (int i = 0; i < frames; i++) {
        scanKeys();
        u32 kd = keysDown();
        if (kd & (KEY_A | KEY_B | KEY_START | KEY_SELECT)) break;
        swiWaitForVBlank();
        gfxPresent();
    }
}

// splash a deux lignes : ligne 1 dans la boite, ligne 2 en dessous
static void splashFlash2(const char* l1, const char* l2, int frames) {
    drawSplash(l1);
    drawText(fbBot, 28, 134, l2, col(C_DGRAY));
    gfxRequestFlip();
    waitFrames(frames);
}

// etat en direct pendant l'essai d'un slot console :
// ligne 1 = "Connexion N : <ssid>", ligne 2 = etat de connexion
static void slotProgress(int slotnum, const char* ssid, int status) {
    char l1[48];
    snprintf(l1, sizeof(l1), "%s %d : %s", tr(TR_SLOT_LBL), slotnum, ssid);
    const char* l2;
    if (status < 0) l2 = "";
    else if (status == 1) l2 = tr(TR_ST_SEARCH);
    else if (status == 2) l2 = tr(TR_ST_ASSOC);
    else if (status == 3) l2 = tr(TR_ST_IP);
    else if (status == 4) l2 = tr(TR_NET_OK);
    else l2 = tr(TR_ST_CONN);
    drawSplash(l1);
    drawText(fbBot, 28, 134, l2, col(C_DGRAY));
    gfxRequestFlip();
    waitFrames(2);
}

// niveau d'icone WiFi pour l'accueil : 0 = deconnecte, 1..4 = signal
static int homeWifiLevel(void) {
    if (wifiStatus() != ASSOCSTATUS_ASSOCIATED) return 0;
    return (int)wlmgrGetSignalStrength() + 1;
}

// etat de connexion affiche en direct pendant une tentative WiFi
static void connProgress(int st) {
    const char* m;
    if (st == 1) m = tr(TR_ST_SEARCH);
    else if (st == 2) m = tr(TR_ST_ASSOC);
    else if (st == 3) m = tr(TR_ST_IP);
    else if (st == 4) m = tr(TR_NET_OK);
    else m = tr(TR_ST_CONN);
    drawSplash(m);
    gfxRequestFlip();
    swiWaitForVBlank();
    gfxPresent();
}

static WlanBssDesc* findApByName(const char* ssid) {
    unsigned count = 0;
    WlanBssDesc* list = wifiScanGet(&count);
    if (!list) return NULL;
    for (unsigned i = 0; i < count; i++) {
        int len = list[i].ssid_len;
        if (len > 32) len = 32;
        char s[33];
        memcpy(s, list[i].ssid, len);
        s[len] = 0;
        if (!strcmp(s, ssid)) return &list[i];
    }
    return NULL;
}

static void wifiBackToScan(void) {
    wifiHadList = 0;
    wifiSavedTried = 0;
    wifiStartScan();
    gotoState(S_WIFI_SCAN);
}

// associe : test d'acces internet puis accueil
static void onWifiConnected(void) {
    splashFlash(tr(TR_NET_TESTING), 2);
    char terr[96] = "";
    char* tbody = NULL;
    int tblen = 0;
    int netok = httpGet("http://www.msftconnecttest.com/connecttest.txt",
                        &tbody, &tblen, 4096, terr, sizeof(terr)) == 0;
    if (tbody) free(tbody);
    splashFlash(netok ? tr(TR_NET_OK) : terr, netok ? 60 : 150);
    gotoState(S_HOME);
}

// essayer les reseaux memorises presents dans la liste de scan (une fois)
static void trySavedNetworks(void) {
    SavedNet saved[8];
    int nsaved = savedLoad(saved, 8);
    for (int i = 0; i < nsaved && wifiStatus() != ASSOCSTATUS_ASSOCIATED; i++) {
        WlanBssDesc* ap = findApByName(saved[i].ssid);
        if (!ap) continue;
        splashFlash(tr(TR_CONN_MEM), 2);
        char err[96];
        if (wifiConnect(ap, saved[i].key, err, sizeof(err)) == 0)
            savedAdd(saved[i].ssid, saved[i].key);
    }
}

// ---------------------------------------------------------------------------
// screens
// ---------------------------------------------------------------------------
static void screenHome(void) {
    drawBannerTop();
    gfxClear(fbBot, col(C_BGTOP));
    drawWifiIcon(fbBot, 4, 4, 16, homeWifiLevel(), gfxTheme());
    drawLogo(fbBot, (SCR_W - 56) / 2, 4, 56);
    drawButton(fbBot, SCR_W - 50, 4, 46, 18,
               gfxTheme() ? tr(TR_DARK) : tr(TR_LIGHT),
               col(C_WHITE), col(C_BLACK));

    fillRect(fbBot, 16, 70, 224, 28, col(C_BARBG));
    rectOutline(fbBot, 16, 70, 224, 28, col(C_MGRAY));
    drawText(fbBot, 24, 80, query[0] ? query : tr(TR_SEARCH_PH),
             query[0] ? col(C_BLACK) : col(C_MGRAY));

    u32 ip = wifiIP();
    char buf[48];
    snprintf(buf, sizeof(buf), "WiFi IP: %lu.%lu.%lu.%lu",
             (unsigned long)(ip & 0xff), (unsigned long)((ip >> 8) & 0xff),
             (unsigned long)((ip >> 16) & 0xff), (unsigned long)((ip >> 24) & 0xff));
    drawText(fbBot, 16, 112, buf, col(C_DGRAY));
    drawTextClip(fbBot, 16, 126,
                 g_gateway[0] ? g_gateway : tr(TR_MODE_DIRECT),
                 g_gateway[0] ? col(C_DGRAY) : col(C_GREEN), SCR_W - 32);

    drawButton(fbBot, 16, 166, 90, 20, tr(TR_SETTINGS), col(C_WHITE), col(C_BLACK));
}

static void screenType(void) {
    drawSearchBarTop(query, 1);
    drawText(fbTop, 10, 50, tr(TR_OK_SEARCH), col(C_DGRAY));
    gfxClear(fbBot, col(C_BGTOP));
    drawText(fbBot, 8, 18, tr(TR_TEXT_LBL), col(C_DGRAY));
    kbDraw(fbBot, shift);
}

static void screenSet(void) {
    gfxClear(fbTop, col(C_BGTOP));
    drawText(fbTop, 8, 8, tr(TR_SETTINGS), col(C_BLACK));
    char l[96];
    snprintf(l, sizeof(l), "%s : %s", tr(TR_LANG_LBL), langName(langGet()));
    drawText(fbTop, 8, 32, l, col(C_DGRAY));
    snprintf(l, sizeof(l), "%s : %s", tr(TR_THEME),
             gfxTheme() ? tr(TR_DARK) : tr(TR_LIGHT));
    drawText(fbTop, 8, 48, l, col(C_DGRAY));
    snprintf(l, sizeof(l), "%s : %s", tr(TR_KB_LBL), kbLayoutName());
    drawText(fbTop, 8, 64, l, col(C_DGRAY));
    drawTextClip(fbTop, 8, 92,
                 g_gateway[0] ? g_gateway : tr(TR_MODE_DIRECT),
                 g_gateway[0] ? col(C_DGRAY) : col(C_GREEN), SCR_W - 16);
    drawText(fbTop, 8, SCR_H - 20, tr(TR_B_BACK), col(C_DGRAY));

    gfxClear(fbBot, col(C_BGTOP));
    const char* rows[5] = {
        tr(TR_LANG_LBL), tr(TR_THEME), tr(TR_KB_LBL), "WiFi", tr(TR_GATEWAY)
    };
    for (int i = 0; i < 5; i++) {
        int y = 6 + i * 30;
        fillRect(fbBot, 8, y, SCR_W - 16, 24, col(C_WHITE));
        rectOutline(fbBot, 8, y, SCR_W - 16, 24, col(C_MGRAY));
        drawText(fbBot, 16, y + 8, rows[i], col(C_BLACK));
        drawText(fbBot, SCR_W - 84, y + 8, tr(TR_CHANGE), col(C_DGRAY));
    }
}

static void screenSetKb(void) {
    gfxClear(fbTop, col(C_BGTOP));
    drawText(fbTop, 8, 8, tr(TR_GATEWAY), col(C_BLACK));
    fillRect(fbTop, 4, 24, SCR_W - 8, 26, col(C_BARBG));
    rectOutline(fbTop, 4, 24, SCR_W - 8, 26, col(C_MGRAY));
    drawTextClip(fbTop, 10, 33,
                 cfgbuf[0] ? cfgbuf : tr(TR_DIRECT_EMPTY),
                 cfgbuf[0] ? col(C_BLACK) : col(C_GREEN), SCR_W - 24);
    drawText(fbTop, 8, 60, tr(TR_GW_HINT1), col(C_DGRAY));
    drawText(fbTop, 8, 72, tr(TR_GW_HINT2), col(C_DGRAY));
    gfxClear(fbBot, col(C_BGTOP));
    kbDraw(fbBot, shift);
}

static void screenSearching(const char* status) {
    drawSearchBarTop(query, 0);
    drawText(fbTop, 10, 50, tr(TR_SEARCHING), col(C_DGRAY));
    if (status && *status)
        drawTextClip(fbTop, 10, 66, status, col(C_DGRAY), SCR_W - 20);
    gfxClear(fbBot, col(C_BGTOP));
    drawLogo(fbBot, (SCR_W - 48) / 2, 30, 48);
    fillRect(fbBot, 20, 100, SCR_W - 40, 34, col(C_WHITE));
    rectOutline(fbBot, 20, 100, SCR_W - 40, 34, col(C_MGRAY));
    drawText(fbBot, 28, 106, tr(TR_SEARCH_LBL), col(C_DGRAY));
    drawText(fbBot, 28, 118, tr(TR_CANCEL_B), col(C_DGRAY));
}

// progression reseau (branchee sur http.c) + annulation par B
static volatile int searchCancel = 0;

static void searchProgress(const char* msg) {
    screenSearching(msg);
    gfxRequestFlip();
    swiWaitForVBlank();               // presente la bascule tout de suite :
    gfxPresent();                     // sans ca, rien ne s'affiche pendant
    scanKeys();                       // la recherche (ecran fige)
    if (keysDown() & KEY_B) searchCancel = 1;
}

static int searchCancelled(void) { return searchCancel; }

static void screenResults(void) {
    drawBannerTop();
    gfxClear(fbBot, col(C_BGTOP));
    drawTabs(fbBot);

    int start = page * RES_PER_PAGE;
    for (int i = 0; i < RES_PER_PAGE; i++) {
        int ri = start + i;
        if (ri >= nres) break;
        int y = 24 + i * ROW_H;
        fillRect(fbBot, 2, y, SCR_W - 4, ROW_H - 2, col(C_WHITE));
        drawTextClip(fbBot, 6, y + 3, results[ri].title, col(C_BLUE), SCR_W - 16);
        char u[48];
        snprintf(u, sizeof(u), "%s", results[ri].site);
        drawTextClip(fbBot, 6, y + 14, u, col(C_DGRAY), SCR_W - 100);
        const char* kindTag = "";
        if (results[ri].kind == K_IMAGE) kindTag = "[img]";
        else if (results[ri].kind == K_VIDEO) kindTag = "[vid]";
        else if (results[ri].kind == K_SHOPPING) kindTag = "[shop]";
        if (*kindTag)
            drawText(fbBot, SCR_W - 64, y + 14, kindTag, col(C_GREEN));
        fillRect(fbBot, 2, y + ROW_H - 2, SCR_W - 4, 1, col(C_LGRAY));
    }

    char pg[24];
    snprintf(pg, sizeof(pg), "%d/%d", page + 1, (nres + RES_PER_PAGE - 1) / RES_PER_PAGE);
    drawButton(fbBot, 4, 170, 46, 18, "<", col(C_WHITE), col(C_BLACK));
    drawButton(fbBot, SCR_W - 50, 170, 46, 18, ">", col(C_WHITE), col(C_BLACK));
    drawText(fbBot, (SCR_W - textW(pg)) / 2, 174, pg, col(C_DGRAY));
}

static void freeCurImg(void) {
    free(curImg);
    curImg = NULL;
    curImgW = curImgH = 0;
}

static void loadCurImage(void) {
    freeCurImg();
    curImgUrl[0] = 0;
    const char* u = NULL;
    if (cur.kind == K_IMAGE) u = cur.img[0] ? cur.img : cur.thumb;
    else u = cur.thumb[0] ? cur.thumb : cur.img;
    if (!u || !*u) return;
    strncpy(curImgUrl, u, sizeof(curImgUrl) - 1);

    char err[96];
    char* data = NULL;
    int dlen = 0;
    if (searxFetchImage(curImgUrl, &data, &dlen, err, sizeof(err)) == 0 && data) {
        curImg = stbi_load_from_memory_cb((unsigned char*)data, dlen,
                                          &curImgW, &curImgH);
        free(data);
    }
}

static void drawDetailTopBox(int imgBoxW) {
    if (curImg) {
        blitRgbaFit(fbTop, 4, 4, imgBoxW, SCR_H - 8, curImg, curImgW, curImgH);
    } else {
        fillRect(fbTop, 4, 4, imgBoxW, SCR_H - 8, col(C_LGRAY));
        drawText(fbTop, 4 + imgBoxW / 2 - textW("image") / 2, SCR_H / 2 - 4,
                 curImgUrl[0] ? tr(TR_IMG_UNAVAIL) : tr(TR_NO_IMAGE),
                 col(C_DGRAY));
    }
}

static void screenDetail(void) {
    gfxClear(fbTop, col(C_BGTOP));

    int qrSize = 66;
    int qrX = SCR_W - qrSize - 4;

    if (cur.kind == K_IMAGE) {
        drawDetailTopBox(SCR_W - qrSize - 16);
        drawQrBox(fbTop, qrX, 4, qrSize, cur.url);
        drawText(fbTop, qrX - 4, qrSize + 12, tr(TR_QR_IMAGE), col(C_DGRAY));
    } else if (cur.kind == K_VIDEO) {
        drawDetailTopBox(SCR_W - qrSize - 16);
        drawQrBox(fbTop, qrX, 4, qrSize, cur.url);
        drawText(fbTop, qrX - 4, qrSize + 12, tr(TR_QR_VIDEO), col(C_DGRAY));
    } else if (cur.kind == K_SHOPPING) {
        drawDetailTopBox(SCR_W - qrSize - 16);
        drawQrBox(fbTop, qrX, 4, qrSize, cur.url);
        drawText(fbTop, qrX - 4, qrSize + 12, tr(TR_QR_PRODUCT), col(C_DGRAY));
    } else {
        if (curImgUrl[0]) drawDetailTopBox(120);
        else {
            fillRect(fbTop, 4, 4, 120, 90, col(C_LGRAY));
            drawText(fbTop, 20, 44, tr(TR_NO_IMAGE), col(C_DGRAY));
        }
        drawQrBox(fbTop, qrX, 4, qrSize, cur.url);
        drawText(fbTop, qrX - 4, qrSize + 12, tr(TR_QR_SITE), col(C_DGRAY));
    }

    // bottom: info
    gfxClear(fbBot, col(C_BGTOP));
    drawTextClip(fbBot, 4, 4, cur.title, col(C_BLACK), SCR_W - 12);
    drawTextClip(fbBot, 4, 18, cur.site, col(C_GREEN), SCR_W - 12);
    fillRect(fbBot, 4, 28, SCR_W - 8, 1, col(C_LGRAY));
    if (cur.kind == K_SHOPPING && cur.price[0])
        drawText(fbBot, 4, 34, cur.price, col(C_RED));
    if (cur.kind == K_VIDEO && cur.length[0]) {
        char dur[24];
        snprintf(dur, sizeof(dur), "%s %s", tr(TR_DURATION), cur.length);
        drawText(fbBot, 4, 34, dur, col(C_DGRAY));
    }
    drawWrapped(fbBot, 4, 50, SCR_W - 12, cur.snippet, col(C_BLACK));
    drawTextClip(fbBot, 4, SCR_H - 26, cur.url, col(C_DGRAY), SCR_W - 12);
    drawButton(fbBot, SCR_W - 90, SCR_H - 22, 86, 20, tr(TR_BACK),
               col(C_WHITE), col(C_BLACK));
}

// ---------------------------------------------------------------------------
// wifi screens
// ---------------------------------------------------------------------------
static void screenScan(int scanning) {
    drawBannerTop();
    gfxClear(fbBot, col(C_BGTOP));
    drawText(fbBot, 6, 4, tr(TR_WIFI_LIST), col(C_BLACK));
    if (scanning) {
        drawText(fbBot, 6, 40, tr(TR_SCANNING), col(C_DGRAY));
        drawButton(fbBot, 160, 166, 90, 20, tr(TR_CANCEL_BTN), col(C_WHITE), col(C_BLACK));
        return;
    }
    unsigned count = 0;
    WlanBssDesc* list = wifiScanGet(&count);
    if (!list || !count) {
        drawText(fbBot, 6, 40, tr(TR_NO_NET), col(C_RED));
    } else {
        for (unsigned i = 0; i < count && i < 7; i++) {
            char line[40];
            int len = list[i].ssid_len;
            if (len > 30) len = 30;
            memcpy(line, list[i].ssid, len);
            line[len] = 0;
            int y = 20 + (int)i * 20;
            fillRect(fbBot, 4, y, SCR_W - 8, 18, col(C_WHITE));
            drawTextClip(fbBot, 8, y + 5, line, col(C_BLACK), 180);
            unsigned rssi = wlanCalcSignalStrength(list[i].rssi);
            drawWifiIcon(fbBot, 194, y + 2, 15, (int)(rssi & 3) + 1, gfxTheme());
        }
    }
    drawButton(fbBot, 160, 166, 90, 20, tr(TR_RESCAN), col(C_WHITE), col(C_BLACK));
}

static void screenPass(void) {
    gfxClear(fbTop, col(C_BGTOP));
    char line[80];
    snprintf(line, sizeof(line), "WiFi : %s (%s)", apName, apAuth);
    drawText(fbTop, 8, 8, line, col(C_BLACK));
    drawText(fbTop, 8, 30, tr(TR_KEY_LBL), col(C_DGRAY));
    fillRect(fbTop, 4, 44, SCR_W - 8, 26, col(C_BARBG));
    rectOutline(fbTop, 4, 44, SCR_W - 8, 26, col(C_MGRAY));
    char shown[72];
    snprintf(shown, sizeof(shown), "%s_", passbuf);
    drawTextClip(fbTop, 10, 53, shown, col(C_BLACK), SCR_W - 24);
    drawText(fbTop, 8, 84, tr(TR_KB_OK), col(C_DGRAY));
    if (strcmp(apAuth, "Ouvert") && !isDSiMode())
        drawText(fbTop, 8, 104, tr(TR_WPA_WARN), col(C_RED));
    gfxClear(fbBot, col(C_BGTOP));
    kbDraw(fbBot, shift);
}

// ---------------------------------------------------------------------------
static int handleKeyboard(char* buf, int bufmax, touchPosition t) {
    int r = kbHit(t.px, t.py, shift);
    if (!r) return 0;
    if (r == KB_SHIFT) shift = !shift;
    else if (r == KB_BS) kbBackspace(buf);
    else if (r == KB_OK) return 2;
    else { kbAppend(buf, bufmax, (char)r); shift = 0; }
    return 1;
}

int main(void) {
    gfxInit();
    cfgLoad();
    kbSetLayoutForLang(langGet());
    wifiSetConnProgress(connProgress);

    splashFlash(tr(TR_STARTING), 2);

    if (wifiInit() < 0)
        splashFlash(tr(TR_NO_WIFI), 120);

    // 1) connexions WiFi enregistrees sur la console (slots 1-6)
    int slot = wifiTryConsoleSlots(slotProgress);
    if (slot > 0) {
        onWifiConnected();
    } else if (slot == -2) {
        // slots WPA presents mais app lancee en mode DS (nds-bootstrap)
        splashFlash2(tr(TR_TWL1), tr(TR_TWL2), 240);
    } else if (slot < 0) {
        splashFlash2(tr(TR_NO_SLOTS1), tr(TR_NO_SLOTS2), 180);
    } else {
        char msg[96];
        snprintf(msg, sizeof(msg), "Echec WiFi (raison %u)",
                 wfcGetLastDiscReason());
        showDiag(msg, 900);
    }

    // 2) sinon : reseaux memorises de l'app / selection manuelle
    if (wifiStatus() != ASSOCSTATUS_ASSOCIATED && state != S_HOME)
        wifiBackToScan();

    int uiTick = 0;
    while (1) {
        swiWaitForVBlank();
        gfxPresent();
        scanKeys();
        u32 keys = keysDown();

        // icone WiFi temps reel sur l'ecran d'accueil
        if (state == S_HOME && ++uiTick >= 30) {
            uiTick = 0;
            fillRect(fbBot, 2, 2, 20, 20, col(C_BGTOP));
            drawWifiIcon(fbBot, 4, 4, 16, homeWifiLevel(), gfxTheme());
        }

        // rendu : une seule fois par etat / changement
        if (needsRedraw) {
            switch (state) {
            case S_HOME:      screenHome(); break;
            case S_TYPE:      screenType(); break;
            case S_SET:       screenSet(); break;
            case S_SET_KB:    screenSetKb(); break;
            case S_SEARCHING: screenSearching(NULL); break;
            case S_RESULTS:   screenResults(); break;
            case S_WIFI_SCAN: {
                unsigned count = 0;
                WlanBssDesc* list = wifiScanGet(&count);
                screenScan(list == NULL);
                break;
            }
            case S_WIFI_PASS: screenPass(); break;
            case S_DETAIL:
                if (curImgLoaded) screenDetail();
                else {
                    gfxClear(fbTop, col(C_BGTOP));
                    drawText(fbTop, 60, 90, tr(TR_LOADING), col(C_DGRAY));
                    gfxClear(fbBot, col(C_BGTOP));
                    drawText(fbBot, 24, 90, tr(TR_LOADING_IMG), col(C_DGRAY));
                }
                break;
            default: break;
            }
            gfxRequestFlip();
            needsRedraw = 0;
        }

        switch (state) {
        case S_WIFI_SCAN: {
            if (wifiStatus() == ASSOCSTATUS_ASSOCIATED) {
                onWifiConnected();
                break;
            }
            unsigned count = 0;
            WlanBssDesc* list = wifiScanGet(&count);
            if (list && !wifiHadList) {
                wifiHadList = 1;
                if (!wifiSavedTried) {
                    wifiSavedTried = 1;
                    trySavedNetworks();
                }
                if (wifiStatus() == ASSOCSTATUS_ASSOCIATED) break;
                needsRedraw = 1;
            }
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                if (inRect(t.px, t.py, 160, 166, 90, 20)) {
                    wifiHadList = 0;
                    wifiSavedTried = 0;
                    wifiStartScan();
                    needsRedraw = 1;
                    break;
                }
                if (list) {
                    int sel = -1;
                    for (unsigned i = 0; i < count && i < 7; i++) {
                        int y = 20 + (int)i * 20;
                        if (inRect(t.px, t.py, 4, y, SCR_W - 8, 18)) {
                            sel = (int)i;
                            break;
                        }
                    }
                    if (sel >= 0) {
                        int len = list[sel].ssid_len;
                        if (len > 32) len = 32;
                        memcpy(apName, list[sel].ssid, len);
                        apName[len] = 0;
                        snprintf(apAuth, sizeof(apAuth), "%s",
                                 wifiAuthName(&list[sel]));

                        char skey[64] = "";
                        int si = savedFind(apName);
                        if (si >= 0) {
                            SavedNet s[8];
                            int ns = savedLoad(s, 8);
                            if (si < ns)
                                strncpy(skey, s[si].key, sizeof(skey) - 1);
                        }

                        int isOpen = wifiIsOpen(&list[sel]);
                        if (isOpen || skey[0]) {
                            // reseau ouvert ou deja memorise : connexion directe
                            splashFlash(tr(TR_CONN_AP), 2);
                            char err[96];
                            if (wifiConnect(&list[sel], skey, err,
                                            sizeof(err)) == 0) {
                                if (!isOpen) savedAdd(apName, skey);
                                onWifiConnected();
                                break;
                            }
                            showDiag(err, 900);
                        }
                        if (!isOpen) {
                            strncpy(passbuf, skey, sizeof(passbuf) - 1);
                            passbuf[sizeof(passbuf) - 1] = 0;
                            shift = 0;
                            gotoState(S_WIFI_PASS);
                        }
                    }
                }
            }
            if (keys & KEY_START) gotoState(S_HOME);
            break;
        }

        case S_WIFI_PASS:
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int r = handleKeyboard(passbuf, sizeof(passbuf), t);
                if (r == 2) {
                    splashFlash(tr(TR_CONN_AP), 2);
                    WlanBssDesc* ap = findApByName(apName);
                    if (ap) {
                        char err[96];
                        if (wifiConnect(ap, passbuf, err, sizeof(err)) == 0) {
                            savedAdd(apName, passbuf);
                            onWifiConnected();
                            break;
                        }
                        showDiag(err, 900);
                    } else {
                        splashFlash(tr(TR_NET_NOTFOUND), 90);
                    }
                    wifiBackToScan();
                } else if (r) {
                    needsRedraw = 1;
                }
            }
            if (keys & KEY_B) gotoState(S_WIFI_SCAN);
            break;

        case S_HOME:
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                if (inRect(t.px, t.py, SCR_W - 50, 4, 46, 18)) {
                    gfxSetTheme(!gfxTheme());
                    cfgSave();
                    needsRedraw = 1;
                } else if (inRect(t.px, t.py, 16, 70, 224, 28)) {
                    shift = 0;
                    gotoState(S_TYPE);
                } else if (inRect(t.px, t.py, 16, 166, 90, 20)) {
                    shift = 0;
                    gotoState(S_SET);
                }
            }
            break;

        case S_TYPE:
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int r = handleKeyboard(query, sizeof(query), t);
                if (r == 2 && query[0]) gotoState(S_SEARCHING);
                else if (r) needsRedraw = 1;
            }
            if (keys & KEY_B) gotoState(S_HOME);
            break;

        case S_SET:
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int idx = -1;
                for (int i = 0; i < 5; i++)
                    if (inRect(t.px, t.py, 8, 6 + i * 30, SCR_W - 16, 24)) {
                        idx = i;
                        break;
                    }
                if (idx == 0) {
                    langSet((langGet() + 1) % LANG_COUNT);
                    kbSetLayoutForLang(langGet());
                    cfgSave();
                    needsRedraw = 1;
                } else if (idx == 1) {
                    gfxSetTheme(!gfxTheme());
                    cfgSave();
                    needsRedraw = 1;
                } else if (idx == 2) {
                    kbSetLayout((kbLayoutGet() + 1) % 3);
                    cfgSave();
                    needsRedraw = 1;
                } else if (idx == 3) {
                    wifiBackToScan();
                } else if (idx == 4) {
                    strncpy(cfgbuf, g_gateway, sizeof(cfgbuf) - 1);
                    cfgbuf[sizeof(cfgbuf) - 1] = 0;
                    shift = 0;
                    gotoState(S_SET_KB);
                }
            }
            if (keys & KEY_B) gotoState(S_HOME);
            break;

        case S_SET_KB:
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int r = handleKeyboard(cfgbuf, sizeof(cfgbuf), t);
                if (r == 2) {
                    if (cfgbuf[0] &&
                        strncmp(cfgbuf, "http://", 7) &&
                        strncmp(cfgbuf, "https://", 8)) {
                        char tmp[160];
                        snprintf(tmp, sizeof(tmp), "http://%s", cfgbuf);
                        strncpy(cfgbuf, tmp, sizeof(cfgbuf) - 1);
                    }
                    strncpy(g_gateway, cfgbuf, sizeof(g_gateway) - 1);
                    g_gateway[sizeof(g_gateway) - 1] = 0;
                    cfgSave();
                    gotoState(S_SET);
                } else if (r) needsRedraw = 1;
            }
            if (keys & KEY_B) gotoState(S_SET);
            break;

        case S_SEARCHING: {
            if (wifiStatus() != ASSOCSTATUS_ASSOCIATED) {
                wifiBackToScan();
                break;
            }
            char err[96];
            waitFrames(2);                // affiche l'ecran de recherche
            searchCancel = 0;
            httpSetUi(searchProgress, searchCancelled);
            int n = searxSearch(g_gateway, query, g_cat,
                                results, MAX_RESULTS, err, sizeof(err));
            httpSetUi(NULL, NULL);
            if (searchCancel) { gotoState(S_TYPE); break; }
            if (n > 0) { nres = n; page = 0; gotoState(S_RESULTS); }
            else {
                snprintf(errMsg, sizeof(errMsg), "%s", err);
                if (wifiStatus() != ASSOCSTATUS_ASSOCIATED) {
                    wifiBackToScan();
                    break;
                }
                gfxClear(fbTop, col(C_BGTOP));
                drawText(fbTop, 8, 8, tr(TR_ERR_SEARCH), col(C_RED));
                drawWrapped(fbTop, 8, 24, SCR_W - 16, err, col(C_DGRAY));
                gfxClear(fbBot, col(C_BGTOP));
                fillRect(fbBot, 8, 80, SCR_W - 16, 30, col(C_WHITE));
                rectOutline(fbBot, 8, 80, SCR_W - 16, 30, col(C_RED));
                drawTextClip(fbBot, 14, 90, err, col(C_RED), SCR_W - 32);
                gfxRequestFlip();
                waitFrames(150);
                gotoState(S_TYPE);
            }
            break;
        }

        case S_RESULTS:
            if (keys & KEY_B) { gotoState(S_HOME); break; }
            if (keys & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                int handled = 0;
                for (int i = 0; i < CAT_COUNT && !handled; i++) {
                    if (inRect(t.px, t.py, 2 + i * 51, 2, 49, 18) && i != g_cat) {
                        g_cat = i;
                        gotoState(S_SEARCHING);
                        handled = 1;
                    }
                }
                if (!handled && inRect(t.px, t.py, 4, 170, 46, 18) && page > 0) {
                    page--;
                    needsRedraw = 1;
                    handled = 1;
                }
                if (!handled && inRect(t.px, t.py, SCR_W - 50, 170, 46, 18) &&
                    (page + 1) * RES_PER_PAGE < nres) {
                    page++;
                    needsRedraw = 1;
                    handled = 1;
                }
                if (!handled) {
                    int start = page * RES_PER_PAGE;
                    for (int i = 0; i < RES_PER_PAGE; i++) {
                        int ri = start + i;
                        if (ri >= nres) break;
                        int y = 24 + i * ROW_H;
                        if (inRect(t.px, t.py, 2, y, SCR_W - 4, ROW_H)) {
                            cur = results[ri];
                            freeCurImg();
                            curImgLoaded = 0;
                            gotoState(S_DETAIL);
                            handled = 1;
                            break;
                        }
                    }
                }
            }
            break;

        case S_DETAIL:
            if (!curImgLoaded) {
                waitFrames(2);            // affiche l'ecran de chargement
                loadCurImage();
                curImgLoaded = 1;
                needsRedraw = 1;
                break;
            }
            if (keys & (KEY_B | KEY_TOUCH)) {
                touchPosition t;
                touchRead(&t);
                int back = (keys & KEY_B) ||
                           inRect(t.px, t.py, SCR_W - 90, SCR_H - 22, 86, 20);
                if (back) {
                    freeCurImg();
                    curImgLoaded = 0;
                    gotoState(S_RESULTS);
                }
            }
            break;

        default:
            if (wifiStatus() == ASSOCSTATUS_ASSOCIATED) gotoState(S_HOME);
            else wifiBackToScan();
            break;
        }
    }
    return 0;
}
