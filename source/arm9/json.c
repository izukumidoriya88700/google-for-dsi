#include "app.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// ---------------------------------------------------------------------------
// minimal JSON parser (objects / arrays / strings / numbers / bools / null)
// ---------------------------------------------------------------------------

typedef struct {
    const char* p;
    const char* end;
} P;

static JVal* jnew(int t) {
    JVal* v = (JVal*)calloc(1, sizeof(JVal));
    if (v) v->t = t;
    return v;
}

void jfree(JVal* v) {
    while (v) {
        JVal* nx = v->nx;
        if (v->c) jfree(v->c);
        free(v->s);
        free(v->k);
        free(v);
        v = nx;
    }
}

static void skipws(P* p) {
    while (p->p < p->end && (*p->p == ' ' || *p->p == '\t' ||
           *p->p == '\n' || *p->p == '\r')) p->p++;
}

static int hex4(const char* s) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

static void putu(char** o, unsigned u) {
    // encode as latin-1-ish: ascii direct, others -> '?'
    if (u < 128) *(*o)++ = (char)u;
    else *(*o)++ = '?';
}

static char* growStr(char* s, size_t* cap, size_t need) {
    if (need <= *cap) return s;
    while (*cap < need) *cap *= 2;
    char* ns = (char*)realloc(s, *cap);
    return ns ? ns : s;
}

static char* parseStrRaw(P* p) {
    if (p->p >= p->end || *p->p != '"') return NULL;
    p->p++;
    size_t cap = 64, len = 0;
    char* s = (char*)malloc(cap);
    if (!s) return NULL;
    char* w = s;
    while (p->p < p->end && *p->p != '"') {
        unsigned ch = (unsigned char)*p->p;
        if (ch == '\\' && p->p + 1 < p->end) {
            p->p++;
            char e = *p->p;
            if (e == 'u' && p->p + 4 < p->end) {
                int u = hex4(p->p + 1);
                if (u >= 0) {
                    p->p += 4;
                    if (u >= 0xD800 && u <= 0xDBFF && p->p + 6 < p->end &&
                        p->p[1] == '\\' && p->p[2] == 'u') {
                        int lo = hex4(p->p + 3);
                        if (lo >= 0xD800 && lo <= 0xDFFF) {
                            u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                            p->p += 6;
                        }
                    }
                    if (len + 2 > cap) {
                        s = growStr(s, &cap, len + 2);
                        w = s + len;
                    }
                    putu(&w, (unsigned)u);
                    len++;
                    p->p++;
                    continue;
                }
            } else {
                static const char tab[] = {'n', '\n', 't', '\t', 'r', '\r',
                                           'b', '\b', 'f', '\f'};
                int done = 0;
                for (unsigned i = 0; i < sizeof(tab); i += 2)
                    if (e == tab[i]) { ch = tab[i + 1]; done = 1; break; }
                if (!done) ch = (unsigned)e;
                p->p++;
            }
        } else p->p++;
        if (len + 2 > cap) {
            s = growStr(s, &cap, len + 2);
            w = s + len;
        }
        *w++ = (char)(ch & 0xFF);
        len++;
    }
    *w = 0;
    if (p->p < p->end) p->p++;   // closing quote
    return s;
}

static JVal* jval(P* p);

static JVal* jobj(P* p) {
    JVal* o = jnew(JOBJ);
    if (!o) return NULL;
    p->p++;  // {
    JVal** tail = &o->c;
    skipws(p);
    while (p->p < p->end && *p->p != '}') {
        skipws(p);
        char* key = parseStrRaw(p);
        if (!key) { jfree(o); return NULL; }
        skipws(p);
        if (p->p < p->end && *p->p == ':') p->p++;
        JVal* v = jval(p);
        if (!v) { free(key); jfree(o); return NULL; }
        v->k = key;
        *tail = v;
        tail = &v->nx;
        skipws(p);
        if (p->p < p->end && *p->p == ',') p->p++;
        else break;
    }
    if (p->p < p->end) p->p++;  // }
    return o;
}

static JVal* jarr(P* p) {
    JVal* a = jnew(JARR);
    if (!a) return NULL;
    p->p++;  // [
    JVal** tail = &a->c;
    while (p->p < p->end && *p->p != ']') {
        JVal* v = jval(p);
        if (!v) { jfree(a); return NULL; }
        *tail = v;
        tail = &v->nx;
        skipws(p);
        if (p->p < p->end && *p->p == ',') p->p++;
        else break;
    }
    if (p->p < p->end) p->p++;  // ]
    return a;
}

static JVal* jval(P* p) {
    skipws(p);
    if (p->p >= p->end) return NULL;
    char c = *p->p;
    if (c == '{') return jobj(p);
    if (c == '[') return jarr(p);
    if (c == '"') {
        JVal* v = jnew(JSTR);
        if (!v) return NULL;
        v->s = parseStrRaw(p);
        if (!v->s) { jfree(v); return NULL; }
        return v;
    }
    if (c == 't' || c == 'f') {
        JVal* v = jnew(JBOOL);
        v->n = (c == 't');
        p->p += (c == 't') ? 4 : 5;
        return v;
    }
    if (c == 'n') {
        JVal* v = jnew(JNULL);
        p->p += 4;
        return v;
    }
    // number
    JVal* v = jnew(JNUM);
    char buf[40];
    size_t i = 0;
    while (p->p < p->end && i < sizeof(buf) - 1 &&
           ((*p->p >= '0' && *p->p <= '9') || *p->p == '-' || *p->p == '+' ||
            *p->p == '.' || *p->p == 'e' || *p->p == 'E'))
        buf[i++] = *p->p++;
    buf[i] = 0;
    v->n = atof(buf);
    return v;
}

JVal* jparse(const char* buf) {
    P p;
    p.p = buf;
    p.end = buf + strlen(buf);
    JVal* v = jval(&p);
    return v;
}

JVal* jget(JVal* o, const char* key) {
    if (!o || o->t != JOBJ || !key) return NULL;
    for (JVal* c = o->c; c; c = c->nx)
        if (c->k && !strcmp(c->k, key)) return c;
    return NULL;
}

JVal* jidx(JVal* a, int i) {
    if (!a || a->t != JARR) return NULL;
    for (JVal* c = a->c; c; c = c->nx)
        if (i-- == 0) return c;
    return NULL;
}

int jlen(JVal* a) {
    if (!a || a->t != JARR) return 0;
    int n = 0;
    for (JVal* c = a->c; c; c = c->nx) n++;
    return n;
}

const char* jstr(JVal* v, const char* dflt) {
    if (!v) return dflt;
    if (v->t == JSTR) return v->s ? v->s : "";
    if (v->t == JNUM) return dflt;
    return dflt;
}
