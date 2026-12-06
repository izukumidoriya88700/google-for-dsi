#include "app.h"
#include "font8x8_basic.h"
#include "qrcodegen.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// Double tampon de l'ecran du haut par BASCULE DE BANQUES VRAM (aucune copie,
// aucun DMA) : le rendu se fait dans la banque cachee (A ou B), puis pendant
// le blanking on change la base graphique du fond BG3 -> l'image affichee
// change d'un coup, jamais en cours de balayage : aucun clignotement.
// L'ecran du bas reste en rendu direct (VRAM C).
u16* fbTop = NULL;             // banque du haut actuellement rendue (cachee)
u16* fbBot = NULL;             // rendu direct ecran du bas (VRAM C)

static int topBgId = 0;
static int topFlip = 0;        // 0 = banque A affichee, 1 = banque B affichee
static int topNeedsFlip = 0;
static int g_theme = 0;

void gfxRequestFlip(void) { topNeedsFlip = 1; }

void gfxPresent(void) {
    if (!topNeedsFlip) return;
    topNeedsFlip = 0;
    topFlip ^= 1;
    bgSetMapBase(topBgId, topFlip ? 8 : 0);   // 8 * 16 Ko = 0x06020000 = banque B
    fbTop = topFlip ? (u16*)BG_GFX : (u16*)BG_GFX + 0x10000;
}

unsigned char* stbi_load_from_memory_cb(const unsigned char* buffer, int len,
                                        int* x, int* y);

static u16 pal[C_COUNT];
static unsigned char* bannerRgba = NULL;
static int bannerW, bannerH;
static unsigned char* logoRgba = NULL;
static int logoW, logoH;

static void decodeAssets(void);

#include "gen_banner.h"
#include "gen_logo.h"
#include "gen_wifi.h"

const unsigned char* assetBanner(int* len) {
    *len = banner_png_size; return banner_png;
}
const unsigned char* assetLogo(int* len) {
    *len = logo_png_size; return logo_png;
}

u16 rgb15(int r, int g, int b) {
    return (u16)(RGB15(r >> 3, g >> 3, b >> 3) | BIT(15));
}

void gfxInit(void) {
    videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    videoSetModeSub(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankB(VRAM_B_MAIN_BG);          // banque cachee de l'ecran du haut
    vramSetBankC(VRAM_C_SUB_BG);
    topBgId = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    fbTop = (u16*)BG_GFX + 0x10000;   // rendu = banque B (cachee au depart)
    fbBot = (u16*)BG_GFX_SUB;

    gfxSetTheme(0);

    // pre-remplir les deux banques du haut (evite un flash au premier flip)
    for (int i = 0; i < SCR_W * SCR_H; i++) {
        BG_GFX[i] = pal[C_BGTOP];
        BG_GFX[i + 0x10000] = pal[C_BGTOP];
        BG_GFX_SUB[i] = pal[C_BGTOP];
    }

    decodeAssets();
}

// theme 0 = clair, 1 = sombre (les accents restent identifies)
void gfxSetTheme(int dark) {
    g_theme = dark ? 1 : 0;
    if (dark) {
        pal[C_WHITE]  = rgb15(56, 58, 62);
        pal[C_BLACK]  = rgb15(232, 234, 238);
        pal[C_DGRAY]  = rgb15(155, 159, 166);
        pal[C_MGRAY]  = rgb15(120, 124, 130);
        pal[C_LGRAY]  = rgb15(66, 69, 74);
        pal[C_BLUE]   = rgb15(130, 175, 250);
        pal[C_RED]    = rgb15(240, 120, 105);
        pal[C_GREEN]  = rgb15(110, 200, 140);
        pal[C_YELLOW] = rgb15(240, 200, 90);
        pal[C_BGTOP]  = rgb15(32, 33, 36);
        pal[C_BGBOT]  = rgb15(24, 26, 28);
        pal[C_BARBG]  = rgb15(56, 58, 62);
        pal[C_SEL]    = rgb15(44, 80, 132);
    } else {
        pal[C_WHITE]  = rgb15(255, 255, 255);
        pal[C_BLACK]  = rgb15(20, 22, 26);
        pal[C_DGRAY]  = rgb15(95, 99, 104);
        pal[C_MGRAY]  = rgb15(150, 154, 160);
        pal[C_LGRAY]  = rgb15(224, 226, 229);
        pal[C_BLUE]   = rgb15(66, 133, 244);
        pal[C_RED]    = rgb15(219, 68, 55);
        pal[C_GREEN]  = rgb15(15, 157, 88);
        pal[C_YELLOW] = rgb15(244, 180, 0);
        pal[C_BGTOP]  = rgb15(245, 246, 248);
        pal[C_BGBOT]  = rgb15(235, 237, 240);
        pal[C_BARBG]  = rgb15(255, 255, 255);
        pal[C_SEL]    = rgb15(208, 226, 252);
    }
}

int gfxTheme(void) { return g_theme; }


u16 col(int id) { return pal[id]; }

// Icone signal WiFi : level 0 = deconnecte, 1..4 = niveau 1..4,
// dark = theme sombre
void drawWifiIcon(u16* fb, int x, int y, int size, int level, int dark) {
    if (level < 0 || level > 4) return;
    int idx = (dark ? 5 : 0) + level;
    blitRgbaFit(fb, x, y, size, size,
                wifi_icon_rgba[idx], WIFI_ICON_SIZE, WIFI_ICON_SIZE);
}
void gfxClear(u16* fb, u16 c) {
    for (int i = 0; i < SCR_W * SCR_H; i++) fb[i] = c;
}

void fillRect(u16* fb, int x, int y, int w, int h, u16 c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        u16* row = fb + (y + j) * SCR_W + x;
        for (int i = 0; i < w; i++) row[i] = c;
    }
}

void rectOutline(u16* fb, int x, int y, int w, int h, u16 c) {
    fillRect(fb, x, y, w, 1, c);
    fillRect(fb, x, y + h - 1, w, 1, c);
    fillRect(fb, x, y, 1, h, c);
    fillRect(fb, x + w - 1, y, 1, h, c);
}

void drawText(u16* fb, int x, int y, const char* s, u16 colr) {
    while (*s) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 128) {
            const char* g = font8x8_basic[ch];
            for (int row = 0; row < 8; row++) {
                char bits = g[row];
                for (int c2 = 0; c2 < 8; c2++)
                    if (bits & (1 << c2)) {
                        int px = x + c2, py = y + row;
                        if (px >= 0 && px < SCR_W && py >= 0 && py < SCR_H)
                            fb[py * SCR_W + px] = colr;
                    }
            }
        }
        x += 8;
        s++;
    }
}

void drawTextClip(u16* fb, int x, int y, const char* s, u16 colr, int maxw) {
    int maxch = maxw / 8;
    char tmp[64];
    int n = strlen(s);
    if (n > maxch - 1) n = maxch - 1;
    if (n < 0) n = 0;
    memcpy(tmp, s, n);
    tmp[n] = 0;
    drawText(fb, x, y, tmp, colr);
}

int textW(const char* s) { return (int)strlen(s) * 8; }

void drawButton(u16* fb, int x, int y, int w, int h, const char* label,
                u16 bg, u16 fg) {
    fillRect(fb, x, y, w, h, bg);
    rectOutline(fb, x, y, w, h, pal[C_MGRAY]);
    int lx = x + (w - textW(label)) / 2;
    int ly = y + (h - 8) / 2;
    drawText(fb, lx, ly, label, fg);
}

int inRect(int tx, int ty, int x, int y, int w, int h) {
    return tx >= x && tx < x + w && ty >= y && ty < y + h;
}

// nearest-neighbour fit of an RGBA image into a box
void blitRgbaFit(u16* fb, int bx, int by, int bw, int bh,
                 const unsigned char* rgba, int iw, int ih) {
    if (!rgba || iw <= 0 || ih <= 0 || bw <= 0 || bh <= 0) return;
    double sc = (double)bw / iw;
    if ((double)ih * sc > bh) sc = (double)bh / ih;
    int dw = (int)(iw * sc); if (dw < 1) dw = 1;
    int dh = (int)(ih * sc); if (dh < 1) dh = 1;
    if (dw > bw) dw = bw;
    if (dh > bh) dh = bh;
    int ox = bx + (bw - dw) / 2;
    int oy = by + (bh - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int sy = (int)(y / sc);
        if (sy >= ih) sy = ih - 1;
        const unsigned char* src = rgba + (size_t)sy * iw * 4;
        u16* dst = fb + (size_t)(oy + y) * SCR_W;
        for (int x = 0; x < dw; x++) {
            int sx = (int)(x / sc);
            if (sx >= iw) sx = iw - 1;
            const unsigned char* p = src + sx * 4;
            if (p[3] > 96) {
                int xx = ox + x;
                if (xx >= 0 && xx < SCR_W && oy + y >= 0 && oy + y < SCR_H)
                    dst[xx] = RGB15(p[0] >> 3, p[1] >> 3, p[2] >> 3) | BIT(15);
            }
        }
    }
}

static void decodeAssets(void) {
    int len;
    const unsigned char* d = assetBanner(&len);
    bannerRgba = stbi_load_from_memory_cb(d, len, &bannerW, &bannerH);
    d = assetLogo(&len);
    logoRgba = stbi_load_from_memory_cb(d, len, &logoW, &logoH);
}

void drawBannerTop(void) {
    gfxClear(fbTop, pal[C_BGTOP]);
    if (bannerRgba)
        blitRgbaFit(fbTop, 0, 0, SCR_W, SCR_H, bannerRgba, bannerW, bannerH);
}

void drawLogo(u16* fb, int x, int y, int h) {
    if (!logoRgba) return;
    blitRgbaFit(fb, x, y, h, h, logoRgba, logoW, logoH);
}

// ---------------------------------------------------------------------------
// text sanitizing
// ---------------------------------------------------------------------------
static const char* entity(const char* s, char* out) {
    static const struct { const char* e; char c; } ent[] = {
        {"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'},
        {"apos;", '\''}, {"nbsp;", ' '}, {"eacute;", 'e'}, {"egrave;", 'e'},
        {"ecirc;", 'e'}, {"agrave;", 'a'}, {"ccedil;", 'c'}, {"ocirc;", 'o'},
        {"auml;", 'a'}, {"ouml;", 'o'}, {"uuml;", 'u'}, {"szlig;", 's'},
    };
    for (unsigned i = 0; i < sizeof(ent) / sizeof(ent[0]); i++) {
        size_t l = strlen(ent[i].e);
        if (!strncmp(s, ent[i].e, l)) { *out = ent[i].c; return s + l; }
    }
    // numeric entities ("#39;" / "#x27;")
    if (*s == '#') {
        int v = 0, any = 0;
        const char* p = s + 1;
        if (*p == 'x' || *p == 'X') p++;
        while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f')
               || (*p >= 'A' && *p <= 'F')) {
            int d = (*p <= '9') ? *p - '0'
                  : (*p | 32) - 'a' + 10;
            v = v * 16 + d;
            any = 1; p++;
        }
        if (any && *p == ';') {
            *out = (v > 0 && v < 128) ? (char)v : '?';
            return p + 1;
        }
    }
    *out = '&';
    return s;
}

char* sanitize(char* s) {
    // utf8 2/3-byte sequences -> best-effort ascii
    char tmp[512];
    size_t o = 0;
    for (unsigned char* p = (unsigned char*)s; *p && o < sizeof(tmp) - 1; p++) {
        if (*p == 0xC3 && p[1]) {
            unsigned char c2 = p[1];
            char base = 0;
            if (c2 >= 0xA0 && c2 <= 0xA3) base = 'a';
            else if (c2 == 0xA7) base = 'c';
            else if (c2 >= 0xA8 && c2 <= 0xAB) base = 'e';
            else if (c2 >= 0xAC && c2 <= 0xAF) base = 'i';
            else if (c2 >= 0xB2 && c2 <= 0xB5) base = 'o';
            else if (c2 >= 0xB9 && c2 <= 0xBC) base = 'u';
            if (base) { tmp[o++] = base; p++; continue; }
        }
        if (*p >= 0x80) continue;   // skip other multibyte
        tmp[o++] = (char)*p;
    }
    tmp[o] = 0;

    // html entities + tags
    char out[512];
    o = 0;
    for (char* p = tmp; *p && o < sizeof(out) - 1; p++) {
        if (*p == '<') {
            while (*p && *p != '>') p++;
            if (!*p) break;
            continue;
        }
        if (*p == '&') {
            char c;
            const char* np = entity(p + 1, &c);
            if (np != p + 1) { out[o++] = c; p = (char*)(np - 1); continue; }
        }
        out[o++] = *p;
    }
    out[o] = 0;
    strcpy(s, out);
    return s;
}

// ---------------------------------------------------------------------------
// QR codes
// ---------------------------------------------------------------------------
void drawQrBox(u16* fb, int bx, int by, int bsize, const char* text) {
    u16 qbg = RGB15(31, 31, 31) | BIT(15);
    u16 qfg = RGB15(2, 2, 2) | BIT(15);
    fillRect(fb, bx, by, bsize, bsize, qbg);
    rectOutline(fb, bx, by, bsize, bsize, pal[C_MGRAY]);

    static uint8_t qrcode[qrcodegen_BUFFER_LEN_MAX];
    static uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(text, temp, qrcode, qrcodegen_Ecc_MEDIUM,
                              qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                              qrcodegen_Mask_AUTO, false))
        return;

    int n = qrcodegen_getSize(qrcode);
    int quiet = 2;
    int avail = bsize - 2 - quiet * 2;
    int scale = avail / n;
    if (scale < 1) scale = 1;
    int qs = n * scale;
    int ox = bx + (bsize - qs) / 2;
    int oy = by + (bsize - qs) / 2;
    fillRect(fb, ox - quiet, oy - quiet, qs + quiet * 2, qs + quiet * 2, qbg);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (qrcodegen_getModule(qrcode, x, y))
                fillRect(fb, ox + x * scale, oy + y * scale, scale, scale, qfg);
}

