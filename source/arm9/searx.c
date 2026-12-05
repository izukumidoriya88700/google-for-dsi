#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// SearXNG JSON API client
//
// Deux modes, comme "notpipe" pour la video :
//  1) passerelle "/ds/search" : le serveur convertit tout (ASCII, tronque,
//     compact) et la DS ne fait qu'afficher ;
//  2) repli "/search" : JSON SearXNG brut (instance directe ou passerelle
//     plus ancienne).
// ---------------------------------------------------------------------------

static const char* CAT_NAMES[CAT_COUNT] = {
    "Tout", "Images", "Achats", "Videos", "Actus"
};
static const char* CAT_PARAMS[CAT_COUNT] = {
    "general", "images", "shopping", "videos", "news"
};

const char* catName(int cat) {
    if (cat < 0 || cat >= CAT_COUNT) return "?";
    return CAT_NAMES[cat];
}

const char* catParam(int cat) {
    if (cat < 0 || cat >= CAT_COUNT) return "general";
    return CAT_PARAMS[cat];
}

static void urlEncode(const char* s, char* out, int outmax) {
    int o = 0;
    for (; *s && o < outmax - 4; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out[o++] = (char)c;
        } else if (c == ' ') {
            out[o++] = '+';
        } else {
            static const char* hex = "0123456789ABCDEF";
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = 0;
}

static void setField(Result* r, char* dst, int dstmax, const char* src) {
    (void)r;
    if (!src || !*src) return;
    strncpy(dst, src, dstmax - 1);
    dst[dstmax - 1] = 0;
    sanitize(dst);
}

// premiere cle presente (format compact "t" ou complet "title")
static JVal* pick(JVal* r, const char* a, const char* b) {
    JVal* v = jget(r, a);
    return v ? v : jget(r, b);
}

static const char* pickStr(JVal* r, const char* a, const char* b) {
    JVal* v = pick(r, a, b);
    if (v && v->t == JSTR && v->s) return v->s;
    return "";
}

static int parseResults(JVal* root, Result* out, int max) {
    JVal* results = jget(root, "r");
    if (!results) results = jget(root, "results");
    if (!results) return -1;

    int n = jlen(results);
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        JVal* r = jidx(results, i);
        if (!r) break;
        const char* u = pickStr(r, "u", "url");
        if (!*u) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        setField(d, d->url, sizeof(d->url), u);
        setField(d, d->title, sizeof(d->title), pickStr(r, "t", "title"));
        setField(d, d->snippet, sizeof(d->snippet), pickStr(r, "s", "content"));
        setField(d, d->img, sizeof(d->img), pickStr(r, "i", "img_src"));
        setField(d, d->thumb, sizeof(d->thumb), pickStr(r, "h", "thumbnail_src"));
        if (!d->thumb[0])
            setField(d, d->thumb, sizeof(d->thumb), pickStr(r, NULL, "thumbnail"));
        setField(d, d->price, sizeof(d->price), pickStr(r, "p", "price"));
        setField(d, d->length, sizeof(d->length), pickStr(r, "l", "length"));
        setField(d, d->site, sizeof(d->site), pickStr(r, "n", "parsed_url.host"));

        if (!d->title[0])
            strncpy(d->title, "(sans titre)", sizeof(d->title) - 1);

        // nom du site en repli, extrait de l'url
        if (!d->site[0]) {
            const char* p = strstr(d->url, "://");
            p = p ? p + 3 : d->url;
            const char* slash = strchr(p, '/');
            int l = slash ? (int)(slash - p) : (int)strlen(p);
            if (l > 60) l = 60;
            memcpy(d->site, p, l);
            d->site[l] = 0;
        }
        count++;
    }
    return count;
}

int searxSearch(const char* base, const char* q, int cat,
                Result* out, int max, char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[768];

    // 1) mode compact : la passerelle convertit (recommande)
    snprintf(url, sizeof(url),
             "%s/ds/search?q=%s&categories=%s&safesearch=1&language=fr",
             base, qe, catParam(cat));

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 64 * 1024, errbuf, errlen) == 0 && body) {
        JVal* root = jparse(body);
        free(body);
        if (root) {
            int count = parseResults(root, out, max);
            jfree(root);
            if (count > 0) {
                for (int i = 0; i < count; i++) {
                    switch (cat) {
                        case CAT_IMAGES:   out[i].kind = K_IMAGE; break;
                        case CAT_SHOPPING: out[i].kind = K_SHOPPING; break;
                        case CAT_VIDEOS:   out[i].kind = K_VIDEO; break;
                        case CAT_NEWS:     out[i].kind = K_NEWS; break;
                        default:           out[i].kind = K_GENERAL; break;
                    }
                }
                return count;
            }
        }
    }

    // 2) repli : JSON SearXNG complet (instance directe HTTP ou passerelle
    //    sans /ds/search)
    snprintf(url, sizeof(url),
             "%s/search?q=%s&categories=%s&format=json&safesearch=1&language=fr",
             base, qe, catParam(cat));

    body = NULL;
    blen = 0;
    if (httpGet(url, &body, &blen, 128 * 1024, errbuf, errlen) < 0)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root) {
        snprintf(errbuf, errlen, "JSON invalide");
        return -1;
    }

    int count = parseResults(root, out, max);
    jfree(root);
    if (count <= 0) {
        snprintf(errbuf, errlen, "Aucun resultat");
        return -1;
    }
    for (int i = 0; i < count; i++) {
        switch (cat) {
            case CAT_IMAGES:   out[i].kind = K_IMAGE; break;
            case CAT_SHOPPING: out[i].kind = K_SHOPPING; break;
            case CAT_VIDEOS:   out[i].kind = K_VIDEO; break;
            case CAT_NEWS:     out[i].kind = K_NEWS; break;
            default:           out[i].kind = K_GENERAL; break;
        }
    }
    return count;
}

// Mode lecture : demande a la passerelle "/ds/page" de recuperer la page et
// de la convertir (titre + paragraphes ASCII). La DS ne fait qu'afficher.
int searxFetchPage(const char* base, const char* url, char* title, int tmax,
                   char paras[][288], int maxparas, char* errbuf, int errlen) {
    char qe[512];
    urlEncode(url, qe, sizeof(qe));
    char target[768];
    snprintf(target, sizeof(target), "%s/ds/page?url=%s", base, qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(target, &body, &blen, 128 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root) {
        snprintf(errbuf, errlen, "Page illisible");
        return -1;
    }

    int n = 0;
    JVal* t = jget(root, "t");
    if (t && t->t == JSTR && t->s) {
        strncpy(title, t->s, tmax - 1);
        title[tmax - 1] = 0;
        sanitize(title);
    }
    JVal* p = jget(root, "p");
    if (p && p->t == JARR) {
        int m = jlen(p);
        for (int i = 0; i < m && n < maxparas; i++) {
            JVal* it = jidx(p, i);
            if (!it || it->t != JSTR || !it->s || !it->s[0]) continue;
            strncpy(paras[n], it->s, 287);
            paras[n][287] = 0;
            sanitize(paras[n]);
            n++;
        }
    }
    jfree(root);
    return n;
}

// Fetch an image. Plain http: direct. https: only through gateway /img proxy.
int searxFetchImage(const char* url, char** out, int* outlen,
                    char* errbuf, int errlen) {
    char target[768];
    if (!strncmp(url, "http://", 7)) {
        snprintf(target, sizeof(target), "%s", url);
    } else if (!strncmp(url, "https://", 8)) {
        snprintf(target, sizeof(target), "%s/img?url=", g_gateway);
        char qe[512];
        urlEncode(url, qe, sizeof(qe));
        strncat(target, qe, sizeof(target) - strlen(target) - 1);
    } else {
        snprintf(errbuf, errlen, "URL image invalide");
        return -1;
    }
    return httpGet(target, out, outlen, 320 * 1024, errbuf, errlen);
}
