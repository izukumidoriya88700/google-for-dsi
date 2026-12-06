#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// Client de recherche
//
// Mode direct (par defaut, aucun serveur) : la DS interroge elle-meme, en
// HTTP pur (libdswifi n'a pas de TLS). Sources encore accessibles SANS
// chiffrement :
//   Tout    -> Bing RSS (secours wiby.me JSON)
//   Images  -> page images Bing (miniatures HTTP ts*.mm.bing.net)
//   Achats  -> page images Bing (photo + lien marchand ; prix via passerelle)
//   Videos  -> API archive.org (miniatures en HTTP)
//   Actus   -> Bing RSS news (vraie URL decodee du lien de suivi)
//
// (DuckDuckGo et Wikimedia Commons redirigent tout HTTP vers HTTPS : ils ne
// sont donc plus joignables directement depuis la DS.)
//
// Mode passerelle (optionnel, REGLAGES) :
//  1) "/ds/search" : le serveur convertit tout (ASCII, tronque, compact) ;
//  2) repli "/search" : JSON SearXNG brut (instance directe ou passerelle).
// ---------------------------------------------------------------------------

static const int CAT_TR[CAT_COUNT] = {
    TR_T_ALL, TR_T_IMAGES, TR_T_SHOPPING, TR_T_VIDEOS, TR_T_NEWS
};
static const char* CAT_PARAMS[CAT_COUNT] = {
    "general", "images", "shopping", "videos", "news"
};

const char* catName(int cat) {
    if (cat < 0 || cat >= CAT_COUNT) return "?";
    return tr(CAT_TR[cat]);
}

const char* catParam(int cat) {
    if (cat < 0 || cat >= CAT_COUNT) return "general";
    return CAT_PARAMS[cat];
}

// Recherche DIRECTE, sans aucun serveur : la DS interroge elle-meme des
// sources accessibles en HTTP pur (libdswifi n'a pas de TLS). Source
// principale : DuckDuckGo Lite ; secours : wiby.me (JSON).

static void urlEncode(const char* s, char* out, int outmax);
static void collapseWs(char* s);

// Videos en direct : API archive.org (HTTP pur, miniatures incluses).
static void fmtLen(JVal* v, char* out, int outmax) {
    out[0] = 0;
    if (!v) return;
    if (v->t == JSTR && v->s && *v->s) {
        strncpy(out, v->s, outmax - 1);
        out[outmax - 1] = 0;
        return;
    }
    if (v->t == JNUM && v->n > 0) {
        int t = (int)v->n;
        if (t >= 3600)
            snprintf(out, outmax, "%d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60);
        else
            snprintf(out, outmax, "%d:%02d", t / 60, t % 60);
    }
}

static int archiveVideoSearch(const char* q, Result* out, int max,
                              char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[512];
    snprintf(url, sizeof(url),
             "http://archive.org/advancedsearch.php?q=%s+AND+mediatype%%3Amovies"
             "&fl%%5B%%5D=identifier&fl%%5B%%5D=title&fl%%5B%%5D=length"
             "&rows=20&page=1&output=json",
             qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 128 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root) {
        snprintf(errbuf, errlen, "Videos: reponse invalide");
        return -1;
    }

    JVal* docs = jget(jget(root, "response"), "docs");
    int n = docs ? jlen(docs) : 0;
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        JVal* d0 = jidx(docs, i);
        if (!d0 || d0->t != JOBJ) continue;
        const char* id = jstr(jget(d0, "identifier"), "");
        if (!id || !*id) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        snprintf(d->url, sizeof(d->url), "https://archive.org/details/%s", id);
        snprintf(d->thumb, sizeof(d->thumb), "http://archive.org/services/img/%s", id);
        strncpy(d->site, "archive.org", sizeof(d->site) - 1);

        const char* t = jstr(jget(d0, "title"), "");
        if (t && *t) {
            strncpy(d->title, t, sizeof(d->title) - 1);
            d->title[sizeof(d->title) - 1] = 0;
            sanitize(d->title);
            collapseWs(d->title);
        }
        if (!d->title[0])
            strncpy(d->title, id, sizeof(d->title) - 1);

        fmtLen(jget(d0, "length"), d->length, (int)sizeof(d->length));
        d->kind = K_VIDEO;
        count++;
    }
    jfree(root);
    if (count == 0) {
        snprintf(errbuf, errlen, "Videos: aucun resultat");
        return -1;
    }
    return count;
}

static void urlDecode(const char* s, int len, char* out, int outmax) {
    int o = 0;
    for (int i = 0; i < len && o < outmax - 1; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = s[i + 1], lo = s[i + 2];
            if (((hi >= '0' && hi <= '9') || (hi >= 'a' && hi <= 'f') ||
                 (hi >= 'A' && hi <= 'F')) &&
                ((lo >= '0' && lo <= '9') || (lo >= 'a' && lo <= 'f') ||
                 (lo >= 'A' && lo <= 'F'))) {
                out[o++] = (char)((((hi <= '9') ? hi - '0' : (hi | 32) - 'a' + 10) << 4) |
                                  ((lo <= '9') ? lo - '0' : (lo | 32) - 'a' + 10));
                i += 2;
                continue;
            }
        }
        out[o++] = s[i];
    }
    out[o] = 0;
}

static void collapseWs(char* s) {
    char out[512];
    int o = 0;
    const char* p = s;
    while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') p++;
    while (*p && o < (int)sizeof(out) - 1) {
        if (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') {
            out[o++] = ' ';
            while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') p++;
        } else {
            out[o++] = *p++;
        }
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = 0;
    strcpy(s, out);
}

static void hostFromUrl(const char* url, char* out, int outmax) {
    const char* p = strstr(url, "://");
    p = p ? p + 3 : url;
    const char* slash = strchr(p, '/');
    int l = slash ? (int)(slash - p) : (int)strlen(p);
    if (l > outmax - 1) l = outmax - 1;
    memcpy(out, p, (size_t)l);
    out[l] = 0;
}

// ---------------------------------------------------------------------------
// Bing en HTTP pur
// ---------------------------------------------------------------------------

// extrait <tag>...</tag> (avec gestion CDATA)
static int xmlTag(const char* s, const char* tag, char* out, int outmax) {
    char open[24], close[24];
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    const char* p = strstr(s, open);
    if (!p) return -1;
    p += strlen(open);
    const char* e;
    if (!strncmp(p, "<![CDATA[", 9)) {
        p += 9;
        e = strstr(p, "]]>");
        if (!e) return -1;
    } else {
        e = strstr(p, close);
        if (!e) return -1;
    }
    int l = (int)(e - p);
    if (l > outmax - 1) l = outmax - 1;
    memcpy(out, p, (size_t)l);
    out[l] = 0;
    return l;
}

// valeur "key":"..." dans un bloc JSON HTML-echappe de Bing images
static int htmlQuoted(const char* s, const char* key, char* out, int outmax) {
    char pat[48];
    snprintf(pat, sizeof(pat), "&quot;%s&quot;:&quot;", key);
    const char* p = strstr(s, pat);
    if (!p) return -1;
    p += strlen(pat);
    int o = 0;
    while (*p && strncmp(p, "&quot;", 6) && o < outmax - 1) {
        if (!strncmp(p, "&amp;", 5)) { out[o++] = '&'; p += 5; }
        else out[o++] = *p++;
    }
    out[o] = 0;
    return 0;
}

// titre deduit d'une URL : dernier segment du chemin, lisible
static void slugFromUrl(const char* url, char* out, int outmax) {
    char clean[256];
    strncpy(clean, url, sizeof(clean) - 1);
    clean[sizeof(clean) - 1] = 0;
    int cl = (int)strlen(clean);
    while (cl > 0 && (clean[cl - 1] == '/' || clean[cl - 1] == '?')) clean[--cl] = 0;
    const char* p = strrchr(clean, '/');
    p = p ? p + 1 : clean;
    char tmp[128];
    int l = 0;
    while (p[l] && p[l] != '?' && p[l] != '#' && l < (int)sizeof(tmp) - 1) {
        tmp[l] = p[l];
        l++;
    }
    tmp[l] = 0;
    char* dot = strrchr(tmp, '.');
    if (dot && dot != tmp && strlen(dot) <= 5) *dot = 0;
    for (char* c = tmp; *c; c++)
        if (*c == '-' || *c == '_' || *c == '+') *c = ' ';
    strncpy(out, tmp, (size_t)(outmax - 1));
    out[outmax - 1] = 0;
    sanitize(out);
    collapseWs(out);
}

// URL reelle d'un resultat d'actus Bing (lien apiclick : parametre url=)
static void realNewsUrl(const char* link, char* out, int outmax) {
    char flat[768];
    int o = 0;
    for (const char* p = link; *p && o < (int)sizeof(flat) - 1; ) {
        if (!strncmp(p, "&amp;", 5)) { flat[o++] = '&'; p += 5; }
        else flat[o++] = *p++;
    }
    flat[o] = 0;
    const char* u = strstr(flat, "url=");
    if (!u) {
        strncpy(out, flat, (size_t)(outmax - 1));
        out[outmax - 1] = 0;
        return;
    }
    u += 4;
    const char* amp = strchr(u, '&');
    urlDecode(u, amp ? (int)(amp - u) : (int)strlen(u), out, outmax);
}

// Tout : Bing RSS (titres + liens + descriptions)
static int bingWebSearch(const char* q, Result* out, int max, int kind,
                         char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[384];
    snprintf(url, sizeof(url),
             "http://www.bing.com/search?q=%s&format=rss&count=20", qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 256 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    int count = 0;
    char* it = body;
    while (count < max && (it = strstr(it, "<item>")) != NULL) {
        char* end = strstr(it, "</item>");
        if (!end) break;
        *end = 0;
        char tmp[768];
        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        if (xmlTag(it, "link", tmp, (int)sizeof(tmp) - 1) >= 0) {
            strncpy(d->url, tmp, sizeof(d->url) - 1);
            d->url[sizeof(d->url) - 1] = 0;
        }
        if (xmlTag(it, "title", tmp, (int)sizeof(tmp) - 1) >= 0) {
            sanitize(tmp);
            collapseWs(tmp);
            strncpy(d->title, tmp, sizeof(d->title) - 1);
            d->title[sizeof(d->title) - 1] = 0;
        }
        if (xmlTag(it, "description", tmp, (int)sizeof(tmp) - 1) >= 0) {
            sanitize(tmp);
            collapseWs(tmp);
            strncpy(d->snippet, tmp, sizeof(d->snippet) - 1);
            d->snippet[sizeof(d->snippet) - 1] = 0;
        }
        *end = '<';
        it = end + 1;
        if (!d->url[0]) continue;
        hostFromUrl(d->url, d->site, (int)sizeof(d->site));
        if (!d->title[0])
            strncpy(d->title, d->site, sizeof(d->title) - 1);
        d->kind = kind;
        count++;
    }
    free(body);
    if (count == 0) {
        snprintf(errbuf, errlen, "Recherche directe: aucun resultat");
        return -1;
    }
    return count;
}

// Actus : Bing news RSS, vraie URL decodee
static int bingNewsSearch(const char* q, Result* out, int max, int kind,
                          char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[512];
    snprintf(url, sizeof(url),
             "http://www.bing.com/news/search?q=%s&format=rss&setmkt=fr-FR&setlang=fr",
             qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 256 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    int count = 0;
    char* it = body;
    while (count < max && (it = strstr(it, "<item>")) != NULL) {
        char* end = strstr(it, "</item>");
        if (!end) break;
        *end = 0;
        char tmp[768], link[768];
        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        if (xmlTag(it, "link", link, (int)sizeof(link) - 1) >= 0)
            realNewsUrl(link, d->url, (int)sizeof(d->url));
        if (xmlTag(it, "title", tmp, (int)sizeof(tmp) - 1) >= 0) {
            sanitize(tmp);
            collapseWs(tmp);
            strncpy(d->title, tmp, sizeof(d->title) - 1);
            d->title[sizeof(d->title) - 1] = 0;
        }
        if (xmlTag(it, "description", tmp, (int)sizeof(tmp) - 1) >= 0) {
            sanitize(tmp);
            collapseWs(tmp);
            strncpy(d->snippet, tmp, sizeof(d->snippet) - 1);
            d->snippet[sizeof(d->snippet) - 1] = 0;
        }
        *end = '<';
        it = end + 1;
        if (!d->url[0] || !strncmp(d->url, "http://www.bing.com", 19)) continue;
        hostFromUrl(d->url, d->site, (int)sizeof(d->site));
        if (!d->title[0])
            strncpy(d->title, d->site, sizeof(d->title) - 1);
        d->kind = kind;
        count++;
    }
    free(body);
    if (count == 0) {
        snprintf(errbuf, errlen, "Actus: aucun resultat");
        return -1;
    }
    return count;
}

// Images / Achats : page images Bing en HTTP. Chaque vignette a un bloc JSON
// HTML-echappe : turl (miniature, servee en HTTP), murl (image originale),
// purl (page d'origine).
static int bingImageSearch(const char* q, Result* out, int max, int kind,
                           char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[384];
    snprintf(url, sizeof(url),
             "http://www.bing.com/images/search?q=%s&format=rsstop", qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 400 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    static const char* TKEY = "&quot;turl&quot;:&quot;";
    int count = 0;
    char* p = body;
    char* bodyEnd = body + blen;
    while (count < max && (p = strstr(p, TKEY)) != NULL && p < bodyEnd) {
        p += strlen(TKEY);
        char* q2 = strstr(p, "&quot;");
        int tl = q2 ? (int)(q2 - p) : -1;
        if (tl <= 0 || tl > 255) { p += 6; continue; }
        char turl[256];
        memcpy(turl, p, (size_t)tl);
        turl[tl] = 0;
        p = q2 + 6;

        char* nxt = strstr(p, TKEY);
        int wl = nxt ? (int)(nxt - p) : 4000;
        if (wl > 4000) wl = 4000;
        char win[4096];
        if (wl > 0) memcpy(win, p, (size_t)wl);
        win[wl] = 0;
        p = nxt ? nxt : bodyEnd;

        char murl[256], purl[256];
        int hasM = htmlQuoted(win, "murl", murl, (int)sizeof(murl) - 1) == 0;
        int hasP = htmlQuoted(win, "purl", purl, (int)sizeof(purl) - 1) == 0;
        if (!hasM && !hasP) continue;
        if (strncmp(turl, "http", 4)) continue;
        if (!strncmp(turl, "https://", 8))
            memcpy(turl, "http://", 7);          // la DS ne fait pas de TLS

        const char* link = (kind == K_SHOPPING)
            ? (hasP ? purl : murl)
            : (hasM ? murl : purl);

        int dup = 0;
        for (int j = 0; j < count; j++)
            if (!strcmp(out[j].url, link)) { dup = 1; break; }
        if (dup) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        strncpy(d->url, link, sizeof(d->url) - 1);
        d->url[sizeof(d->url) - 1] = 0;
        strncpy(d->thumb, turl, sizeof(d->thumb) - 1);
        d->thumb[sizeof(d->thumb) - 1] = 0;
        strncpy(d->img, turl, sizeof(d->img) - 1);
        d->img[sizeof(d->img) - 1] = 0;
        hostFromUrl(hasP ? purl : murl, d->site, (int)sizeof(d->site));
        slugFromUrl(hasP ? purl : murl, d->title, (int)sizeof(d->title));
        if (!d->title[0])
            strncpy(d->title, d->site, sizeof(d->title) - 1);
        d->kind = kind;
        count++;
    }
    free(body);
    if (count == 0) {
        snprintf(errbuf, errlen, kind == K_SHOPPING
                                     ? "Achats: aucun resultat"
                                     : "Images: aucun resultat");
        return -1;
    }
    return count;
}

static int wibySearch(const char* q, Result* out, int max, int kind,
                      char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[256];
    snprintf(url, sizeof(url), "http://wiby.me/json/?q=%s", qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 96 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root || root->t != JARR) {
        if (root) jfree(root);
        snprintf(errbuf, errlen, "Recherche directe indisponible");
        return -1;
    }

    int n = jlen(root);
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        JVal* r = jidx(root, i);
        if (!r || r->t != JOBJ) continue;
        const char* u = jstr(jget(r, "URL"), "");
        if (!u || !*u) continue;
        const char* t = jstr(jget(r, "Title"), "");

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        strncpy(d->url, u, sizeof(d->url) - 1);
        d->url[sizeof(d->url) - 1] = 0;
        sanitize(d->url);
        hostFromUrl(d->url, d->site, (int)sizeof(d->site));
        if (t && *t) {
            strncpy(d->title, t, sizeof(d->title) - 1);
            d->title[sizeof(d->title) - 1] = 0;
            sanitize(d->title);
        } else {
            strncpy(d->title, d->site, sizeof(d->title) - 1);
        }
        d->kind = kind;
        count++;
    }
    jfree(root);
    if (count == 0) {
        snprintf(errbuf, errlen, "Recherche directe: aucun resultat");
        return -1;
    }
    return count;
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

    // 0) mode direct : aucune passerelle configuree -> la DS cherche elle-meme
    if (!base || !*base) {
        int kind = K_GENERAL;
        if (cat == CAT_SHOPPING) kind = K_SHOPPING;
        else if (cat == CAT_NEWS) kind = K_NEWS;
        if (cat == CAT_IMAGES)
            return bingImageSearch(q, out, max, K_IMAGE, errbuf, errlen);
        if (cat == CAT_SHOPPING)
            return bingImageSearch(q, out, max, K_SHOPPING, errbuf, errlen);
        if (cat == CAT_NEWS) {
            int n = bingNewsSearch(q, out, max, kind, errbuf, errlen);
            if (n > 0) return n;
            return wibySearch(q, out, max, kind, errbuf, errlen);
        }
        if (cat == CAT_VIDEOS)
            return archiveVideoSearch(q, out, max, errbuf, errlen);
        int n = bingWebSearch(q, out, max, kind, errbuf, errlen);
        if (n > 0) return n;
        return wibySearch(q, out, max, kind, errbuf, errlen);
    }

    // 1) mode compact : la passerelle convertit (optionnel, pour tout)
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
        // 3) dernier recours : recherche directe (aucun serveur)
        if (cat == CAT_GENERAL) {
            int n = bingWebSearch(q, out, max, K_GENERAL, errbuf, errlen);
            if (n > 0) return n;
            n = wibySearch(q, out, max, K_GENERAL, errbuf, errlen);
            if (n > 0) return n;
        }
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

// Fetch an image. Plain http: direct. https: only through gateway /img proxy.
int searxFetchImage(const char* url, char** out, int* outlen,
                    char* errbuf, int errlen) {
    char target[768];
    if (!strncmp(url, "http://", 7)) {
        snprintf(target, sizeof(target), "%s", url);
    } else if (!strncmp(url, "https://", 8)) {
        if (!g_gateway[0]) {
            snprintf(errbuf, errlen, "Miniature : passerelle non configuree");
            return -1;
        }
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
