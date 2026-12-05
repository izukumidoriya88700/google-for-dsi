#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// Client de recherche
//
// Mode direct (par defaut, aucun serveur) : la DS interroge elle-meme, en
// HTTP pur (libdswifi n'a pas de TLS) :
//   Tout / Shopping / Actus -> DuckDuckGo Lite (secours wiby.me JSON)
//   Images                  -> API Wikimedia Commons (miniatures en HTTP)
//   Videos                  -> API archive.org (miniatures en HTTP)
//
// Mode passerelle (optionnel, REGLAGES) :
//  1) "/ds/search" : le serveur convertit tout (ASCII, tronque, compact) ;
//  2) repli "/search" : JSON SearXNG brut (instance directe ou passerelle).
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

// Recherche DIRECTE, sans aucun serveur : la DS interroge elle-meme des
// sources accessibles en HTTP pur (libdswifi n'a pas de TLS). Source
// principale : DuckDuckGo Lite ; secours : wiby.me (JSON).

static void urlEncode(const char* s, char* out, int outmax);
static void collapseWs(char* s);

// Images en direct : API Wikimedia Commons (HTTP pur). Miniatures servis par
// thumb.wikimedia.org, qui accepte aussi le HTTP.
static int commonsImageSearch(const char* q, Result* out, int max,
                              char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[512];
    snprintf(url, sizeof(url),
             "http://commons.wikimedia.org/w/api.php?action=query"
             "&generator=search&gsrsearch=%s%%20filetype:bitmap&gsrlimit=20"
             "&gsrnamespace=6&prop=imageinfo&iiprop=url&iiurlwidth=240"
             "&format=json",
             qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 128 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root) {
        snprintf(errbuf, errlen, "Images: reponse invalide");
        return -1;
    }

    JVal* pages = jget(jget(root, "query"), "pages");
    int count = 0;
    for (JVal* ch = pages ? pages->c : NULL; ch && count < max; ch = ch->nx) {
        if (ch->t != JOBJ) continue;
        JVal* ii = jidx(jget(ch, "imageinfo"), 0);
        if (!ii) continue;
        const char* thumb = jstr(jget(ii, "thumburl"), "");
        if (!thumb || !*thumb) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        strncpy(d->img, thumb, sizeof(d->img) - 1);
        d->img[sizeof(d->img) - 1] = 0;
        if (!strncmp(d->img, "https://", 8))
            memcpy(d->img, "http://", 7);        // la DS ne fait pas de TLS
        strncpy(d->thumb, d->img, sizeof(d->thumb) - 1);
        snprintf(d->url, sizeof(d->url), "%s",
                 jstr(jget(ii, "descriptionurl"), ""));
        strncpy(d->site, "commons.wikimedia.org", sizeof(d->site) - 1);

        const char* t = jstr(jget(ch, "title"), "");
        if (t && *t) {
            if (!strncmp(t, "File:", 5)) t += 5;
            strncpy(d->title, t, sizeof(d->title) - 1);
            d->title[sizeof(d->title) - 1] = 0;
            sanitize(d->title);
        }
        d->kind = K_IMAGE;
        count++;
    }
    jfree(root);
    if (count == 0) {
        snprintf(errbuf, errlen, "Images: aucun resultat");
        return -1;
    }
    return count;
}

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

static int ddgSearch(const char* q, Result* out, int max, int kind,
                     char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));
    char url[288];
    snprintf(url, sizeof(url), "http://lite.duckduckgo.com/lite/?q=%s", qe);

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 160 * 1024, errbuf, errlen) < 0 || !body)
        return -1;

    // reperer toutes les ancres de resultats (bornes pour les extraits)
    enum { MAXA = 48 };
    const char* anch[MAXA];
    int na = 0;
    const char* p = body;
    while (na < MAXA && (p = strstr(p, "result-link")) != NULL) {
        const char* a = p;
        while (a > body && *a != '<') a--;
        anch[na++] = a;
        p += 11;
    }
    if (na == 0) {
        free(body);
        snprintf(errbuf, errlen, "Recherche directe: aucun resultat");
        return -1;
    }

    int count = 0;
    for (int i = 0; i < na && count < max; i++) {
        const char* a = anch[i];
        const char* end = (i + 1 < na) ? anch[i + 1] : body + blen;

        const char* h = strstr(a, "href=\"");
        if (!h || h > end) continue;
        h += 6;
        const char* hq = strchr(h, '"');
        if (!hq || hq > end) continue;
        char href[512];
        int hl = (int)(hq - h);
        if (hl > (int)sizeof(href) - 1) hl = (int)sizeof(href) - 1;
        memcpy(href, h, (size_t)hl);
        href[hl] = 0;

        // publicites : lien de tracking DDG
        if (strstr(href, "/y.js") || strstr(href, "ad_domain=")) continue;

        // vraie URL : parametre uddg= (sinon pas un resultat)
        char url2[224];
        const char* u = strstr(href, "uddg=");
        if (u) {
            const char* amp = strchr(u + 5, '&');
            urlDecode(u + 5, amp ? (int)(amp - u - 5) : (int)strlen(u + 5),
                      url2, (int)sizeof(url2));
        } else {
            continue;
        }
        if (!url2[0]) continue;
        if (strstr(url2, "duckduckgo.com")) continue;

        // dedoublonnage (les ancres d'extraits repetent la meme URL)
        int dup = 0;
        for (int j = 0; j < count; j++)
            if (!strcmp(out[j].url, url2)) { dup = 1; break; }
        if (dup) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        strncpy(d->url, url2, sizeof(d->url) - 1);
        hostFromUrl(d->url, d->site, (int)sizeof(d->site));
        d->kind = kind;

        // titre : texte de l'ancre
        const char* cls = strstr(a, "result-link");
        const char* gt = strchr(cls, '>');
        if (gt && gt < end) {
            const char* ea = strstr(gt, "</a>");
            if (ea && ea < end) {
                char tmp[256];
                int tl = (int)(ea - gt - 1);
                if (tl > (int)sizeof(tmp) - 1) tl = (int)sizeof(tmp) - 1;
                memcpy(tmp, gt + 1, (size_t)tl);
                tmp[tl] = 0;
                sanitize(tmp);
                collapseWs(tmp);
                strncpy(d->title, tmp, sizeof(d->title) - 1);
            }
        }
        if (!d->title[0])
            strncpy(d->title, "(sans titre)", sizeof(d->title) - 1);

        // extrait : dans la zone jusqu'a l'ancre suivante
        const char* sn = strstr(a, "result-snippet");
        if (sn && sn < end) {
            const char* sgt = strchr(sn, '>');
            if (sgt && sgt < end) {
                const char* std = strstr(sgt, "</td>");
                if (std && std < end) {
                    char tmp[256];
                    int sl = (int)(std - sgt - 1);
                    if (sl > (int)sizeof(tmp) - 1) sl = (int)sizeof(tmp) - 1;
                    memcpy(tmp, sgt + 1, (size_t)sl);
                    tmp[sl] = 0;
                    sanitize(tmp);
                    collapseWs(tmp);
                    strncpy(d->snippet, tmp, sizeof(d->snippet) - 1);
                }
            }
        }
        count++;
    }

    free(body);
    if (count == 0) {
        snprintf(errbuf, errlen, "Recherche directe: aucun resultat");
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
        if (cat == CAT_IMAGES) {
            return commonsImageSearch(q, out, max, errbuf, errlen);
        }
        if (cat == CAT_VIDEOS) {
            int n = archiveVideoSearch(q, out, max, errbuf, errlen);
            if (n > 0) return n;
            return ddgSearch(q, out, max, kind, errbuf, errlen);
        }
        int n = ddgSearch(q, out, max, kind, errbuf, errlen);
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
            int n = ddgSearch(q, out, max, K_GENERAL, errbuf, errlen);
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
