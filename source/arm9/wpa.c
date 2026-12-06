#include "app.h"
#include <wfc.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Derivation de la cle WPA (PMK = PBKDF2-HMAC-SHA1(cle, ssid, 4096)).
//
// La voie normale utilise le SHA1 materiel de la DSi (svcSha1CalcTWL via
// wfcDeriveWpaKey). Sur certaines configurations (nds-bootstrap), ce service
// peut echouer silencieusement -> PMK fausse -> handshake WPA2 refuse
// ("Connexion impossible (etat 0)") alors que le slot de la console marche.
// On verifie donc le SHA1 materiel avec un vecteur de test connu, et on
// bascule sur une implementation logicielle en cas d'echec.
// ---------------------------------------------------------------------------

// --- SHA1 logiciel ---------------------------------------------------------
typedef struct {
    u32 h[5];
    u64 len;
    u8  buf[64];
    u32 buflen;
} Sha1Ctx;

static u32 sha1rol(u32 v, int s) { return (v << s) | (v >> (32 - s)); }

static void sha1Block(Sha1Ctx* c, const u8* p) {
    u32 w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i*4] << 24) | ((u32)p[i*4+1] << 16)
             | ((u32)p[i*4+2] << 8) | p[i*4+3];
    for (int i = 16; i < 80; i++)
        w[i] = sha1rol(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
    u32 a = c->h[0], b = c->h[1], d = c->h[3], e = c->h[4];
    u32 f = 0, k = 0, cc = c->h[2];
    for (int i = 0; i < 80; i++) {
        u32 tmp;
        if (i < 20)      { f = (b & cc) | (~b & d);      k = 0x5A827999; }
        else if (i < 40) { f = b ^ cc ^ d;               k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & cc) | (b & d) | (cc & d); k = 0x8F1BBCDC; }
        else             { f = b ^ cc ^ d;               k = 0xCA62C1D6; }
        tmp = sha1rol(a, 5) + f + e + k + w[i];
        e = d; d = cc; cc = sha1rol(b, 30); b = a; a = tmp;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}

static void sha1Init(Sha1Ctx* c) {
    c->h[0] = 0x67452301; c->h[1] = 0xEFCDAB89; c->h[2] = 0x98BADCFE;
    c->h[3] = 0x10325476; c->h[4] = 0xC3D2E1F0;
    c->len = 0; c->buflen = 0;
}

static void sha1Update(Sha1Ctx* c, const void* data, size_t len) {
    const u8* p = data;
    c->len += len;
    while (len) {
        u32 n = 64 - c->buflen;
        if (n > len) n = len;
        memcpy(c->buf + c->buflen, p, n);
        c->buflen += n; p += n; len -= n;
        if (c->buflen == 64) { sha1Block(c, c->buf); c->buflen = 0; }
    }
}

static void sha1Final(Sha1Ctx* c, u8 out[20]) {
    u64 bits = c->len * 8;
    u8 pad = 0x80;
    sha1Update(c, &pad, 1);
    u8 z = 0;
    while (c->buflen != 56) sha1Update(c, &z, 1);
    u8 lenbuf[8];
    for (int i = 0; i < 8; i++) lenbuf[i] = (u8)(bits >> (56 - i * 8));
    sha1Update(c, lenbuf, 8);
    for (int i = 0; i < 5; i++) {
        out[i*4]   = (u8)(c->h[i] >> 24);
        out[i*4+1] = (u8)(c->h[i] >> 16);
        out[i*4+2] = (u8)(c->h[i] >> 8);
        out[i*4+3] = (u8)c->h[i];
    }
}

static void sha1(const u8* data, size_t len, u8 digest[20]) {
    Sha1Ctx c;
    sha1Init(&c);
    sha1Update(&c, data, len);
    sha1Final(&c, digest);
}

static void hmacSha1(const u8* key, size_t klen, const u8* data, size_t dlen,
                     u8 out[20]) {
    u8 kblock[64];
    memset(kblock, 0, sizeof(kblock));
    if (klen > 64) sha1(key, klen, kblock);
    else memcpy(kblock, key, klen);

    u8 inner[64], dig[20];
    Sha1Ctx c;
    for (int i = 0; i < 64; i++) inner[i] = kblock[i] ^ 0x36;
    sha1Init(&c); sha1Update(&c, inner, 64); sha1Update(&c, data, dlen);
    sha1Final(&c, dig);

    for (int i = 0; i < 64; i++) inner[i] = kblock[i] ^ 0x5c;
    sha1Init(&c); sha1Update(&c, inner, 64); sha1Update(&c, dig, 20);
    sha1Final(&c, out);
}

// PBKDF2-HMAC-SHA1, 4096 iterations, 32 octets (PMK WPA)
static void pbkdf2Soft(u8* out, const char* ssid, unsigned ssid_len,
                       const char* key, unsigned klen) {
    for (int blk = 1; blk <= 2; blk++) {
        u8 salt[36];
        if (ssid_len > 32) ssid_len = 32;
        memcpy(salt, ssid, ssid_len);
        salt[ssid_len+0] = 0; salt[ssid_len+1] = 0;
        salt[ssid_len+2] = 0; salt[ssid_len+3] = (u8)blk;

        u8 u[20], sum[20];
        hmacSha1((const u8*)key, klen, salt, ssid_len + 4, u);
        memcpy(sum, u, 20);
        for (int i = 1; i < 4096; i++) {
            hmacSha1((const u8*)key, klen, u, 20, u);
            for (int j = 0; j < 20; j++) sum[j] ^= u[j];
        }
        int off = (blk - 1) * 20;
        int n = off + 20 <= 32 ? 20 : 32 - off;
        memcpy(out + off, sum, n);
    }
}

// --- auto-test + derivation ------------------------------------------------
// vecteur connu : PBKDF2-HMAC-SHA1("azerty123", "google4ds-test", 4096, 32)
static const u8 s_pmkKnown[32] = {
    0xb0, 0x68, 0x97, 0x42, 0x38, 0x31, 0x75, 0x26,
    0x30, 0x25, 0x09, 0x3c, 0x04, 0xa9, 0x66, 0x15,
    0x76, 0x41, 0x0b, 0x8f, 0x36, 0x52, 0x41, 0x07,
    0x86, 0x4c, 0xb8, 0xf9, 0xc3, 0x3d, 0xb1, 0xff
};
#define SELF_SSID "google4ds-test"
#define SELF_KEY  "azerty123"

static int s_hwSha1Ok = 0;   // 0 = pas encore teste, 1 = materiel OK, -1 = KO

static int hwSha1SelfTest(void) {
    if (s_hwSha1Ok) return s_hwSha1Ok;
    u8 test[32];
    if (!wfcDeriveWpaKey((WlanAuthData*)test, SELF_SSID,
                         sizeof(SELF_SSID) - 1, SELF_KEY,
                         sizeof(SELF_KEY) - 1)) {
        s_hwSha1Ok = -1;
        return -1;
    }
    s_hwSha1Ok = memcmp(test, s_pmkKnown, 32) == 0 ? 1 : -1;
    return s_hwSha1Ok;
}

int wifiWpaDerivePmk(u8* pmk, const char* ssid, unsigned ssid_len,
                     const char* key, unsigned klen) {
    if (hwSha1SelfTest() == 1) {
        wfcDeriveWpaKey((WlanAuthData*)pmk, ssid, ssid_len, key, klen);
        return 0;
    }
    pbkdf2Soft(pmk, ssid, ssid_len, key, klen);
    return 0;
}
