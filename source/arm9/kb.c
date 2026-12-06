#include "app.h"
#include <string.h>

// ---------------------------------------------------------------------------
// QWERTY touch keyboard (bottom screen)
// ---------------------------------------------------------------------------

#define KW   24
#define KH   22
#define KY0  40
#define KX0  8

typedef struct { int x, y, w, h; char label[4]; char out; int special; } Key;
static Key keys[48];
static int nkeys = 0;
static int shiftState = 0;
static int layout = 0;      // 0 = qwerty, 1 = azerty, 2 = qwertz

void kbSetLayout(int l) {
    if (l >= 0 && l <= 2) layout = l;
    nkeys = 0;                              // reconstruire le clavier
}

int kbLayoutGet(void) { return layout; }

void kbSetLayoutForLang(int lang) {
    if (lang == LANG_FR) layout = 1;        // azerty
    else if (lang == LANG_DE) layout = 2;   // qwertz
    else layout = 0;                        // qwerty
    nkeys = 0;                              // reconstruire le clavier
}

const char* kbLayoutName(void) {
    static const char* n[3] = { "QWERTY", "AZERTY", "QWERTZ" };
    return n[layout];
}

static void addKey(int x, int y, int w, int h, const char* label,
                   char out, int special) {
    Key* k = &keys[nkeys++];
    k->x = x; k->y = y; k->w = w; k->h = h;
    strncpy(k->label, label, 3);
    k->label[3] = 0;
    k->out = out;
    k->special = special;
}

static void buildLayout(void) {
    nkeys = 0;
    static const char* r1[] = {"1","2","3","4","5","6","7","8","9","0"};
    for (int i = 0; i < 10; i++)
        addKey(KX0 + i * (KW + 1), KY0, KW, KH, r1[i], r1[i][0], 0);
    static const char* r2q[] = {"q","w","e","r","t","y","u","i","o","p"};
    static const char* r2a[] = {"a","z","e","r","t","y","u","i","o","p"};
    static const char* r2z[] = {"q","w","e","r","t","z","u","i","o","p"};
    static const char* r3q[] = {"a","s","d","f","g","h","j","k","l","-"};
    static const char* r3a[] = {"q","s","d","f","g","h","j","k","l","m"};
    static const char* r4q[] = {"z","x","c","v","b","n","m",".","_"};
    static const char* r4a[] = {"w","x","c","v","b","n","'",".","_"};
    static const char* r4z[] = {"y","x","c","v","b","n","m",".","_"};
    const char** r2 = (layout == 1) ? r2a : (layout == 2) ? r2z : r2q;
    const char** r3 = (layout == 1) ? r3a : r3q;
    const char** r4 = (layout == 1) ? r4a : (layout == 2) ? r4z : r4q;
    for (int i = 0; i < 10; i++)
        addKey(KX0 + i * (KW + 1), KY0 + (KH + 2), KW, KH, r2[i], r2[i][0], 0);
    for (int i = 0; i < 10; i++)
        addKey(KX0 + i * (KW + 1), KY0 + 2 * (KH + 2), KW, KH, r3[i], r3[i][0], 0);
    int y3 = KY0 + 3 * (KH + 2);
    addKey(2, y3, 28, KH, "^", 0, KB_SHIFT);
    for (int i = 0; i < 9; i++)
        addKey(2 + 28 + 2 + i * (KW + 1), y3, KW, KH, r4[i], r4[i][0], 0);
    addKey(2 + 28 + 2 + 9 * (KW + 1), y3, 28, KH, "<-", 0, KB_BS);
    int y4 = KY0 + 4 * (KH + 2);
    addKey(KX0, y4, 118, KH, "ESPACE", ' ', 0);
    addKey(KX0 + 120, y4, 60, KH, "OK", 0, KB_OK);
    addKey(KX0 + 182, y4, 64, KH, "Efface", 0, KB_BS);
}

void kbDraw(u16* fb, int shift) {
    if (!nkeys) buildLayout();
    shiftState = shift;
    for (int i = 0; i < nkeys; i++) {
        Key* k = &keys[i];
        u16 bg = shift && k->special == KB_SHIFT ? col(C_SEL) : col(C_WHITE);
        char label[4];
        strncpy(label, k->label, 3);
        label[3] = 0;
        if (shift && label[0] >= 'a' && label[0] <= 'z' && !k->special)
            label[0] -= 32;
        drawButton(fb, k->x, k->y, k->w, k->h, label, bg, col(C_BLACK));
    }
}

int kbHit(int tx, int ty, int shift) {
    if (!nkeys) buildLayout();
    shiftState = shift;
    for (int i = 0; i < nkeys; i++) {
        Key* k = &keys[i];
        if (inRect(tx, ty, k->x, k->y, k->w, k->h)) {
            if (k->special) return k->special;
            char c = k->out;
            if (shift && c >= 'a' && c <= 'z') c -= 32;
            return c;
        }
    }
    return 0;
}

void kbAppend(char* buf, int max, char c) {
    int l = strlen(buf);
    if (l < max - 1) { buf[l] = c; buf[l + 1] = 0; }
}

void kbBackspace(char* buf) {
    int l = strlen(buf);
    if (l > 0) buf[l - 1] = 0;
}
