#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// SearXNG JSON API client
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

int searxSearch(const char* base, const char* q, int cat,
                Result* out, int max, char* errbuf, int errlen) {
    char qe[192];
    urlEncode(q, qe, sizeof(qe));

    char url[768];
    snprintf(url, sizeof(url),
             "%s/search?q=%s&categories=%s&format=json&safesearch=1&language=fr",
             base, qe, catParam(cat));

    char* body = NULL;
    int blen = 0;
    if (httpGet(url, &body, &blen, 128 * 1024, errbuf, errlen) < 0)
        return -1;

    JVal* root = jparse(body);
    free(body);
    if (!root) {
        snprintf(errbuf, errlen, "JSON invalide");
        return -1;
    }

    JVal* results = jget(root, "results");
    int n = jlen(results);
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        JVal* r = jidx(results, i);
        if (!r) break;
        const char* u = jstr(jget(r, "url"), "");
        if (!*u) continue;

        Result* d = &out[count];
        memset(d, 0, sizeof(Result));
        setField(d, d->url, sizeof(d->url), u);
        setField(d, d->title, sizeof(d->title), jstr(jget(r, "title"), "(sans titre)"));
        setField(d, d->snippet, sizeof(d->snippet), jstr(jget(r, "content"), ""));
        setField(d, d->img, sizeof(d->img), jstr(jget(r, "img_src"), ""));
        setField(d, d->thumb, sizeof(d->thumb), jstr(jget(r, "thumbnail_src"), ""));
        setField(d, d->price, sizeof(d->price), jstr(jget(r, "price"), ""));
        setField(d, d->length, sizeof(d->length), jstr(jget(r, "length"), ""));
        setField(d, d->site, sizeof(d->site), jstr(jget(r, "parsed_url.host"), ""));

        switch (cat) {
            case CAT_IMAGES:   d->kind = K_IMAGE; break;
            case CAT_SHOPPING: d->kind = K_SHOPPING; break;
            case CAT_VIDEOS:   d->kind = K_VIDEO; break;
            case CAT_NEWS:     d->kind = K_NEWS; break;
            default:           d->kind = K_GENERAL; break;
        }

        // site name fallback from url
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
    jfree(root);

    if (count == 0) {
        snprintf(errbuf, errlen, "Aucun resultat");
        return -1;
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
