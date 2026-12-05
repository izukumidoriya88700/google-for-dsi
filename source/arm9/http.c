#include "app.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <errno.h>

// ---------------------------------------------------------------------------
// tiny HTTP/1.1 client over dswifi sockets (plain http only - no TLS on DS)
// ---------------------------------------------------------------------------

struct Url {
    char host[128];
    int  port;
    char path[512];
};

static int parseUrl(const char* url, struct Url* u) {
    memset(u, 0, sizeof(*u));
    u->port = 80;
    if (!strncmp(url, "http://", 7)) url += 7;
    else if (!strncmp(url, "https://", 8)) {
        // no TLS on the DS: https is only reachable through the gateway
        return -1;
    } else return -1;

    const char* path = strchr(url, '/');
    const char* colon = strchr(url, ':');
    if (path && colon && colon > path) colon = NULL;
    size_t hl = path ? (size_t)(path - url) : strlen(url);
    if (colon && (!path || colon < path)) {
        hl = (size_t)(colon - url);
        u->port = atoi(colon + 1);
    }
    if (hl >= sizeof(u->host)) hl = sizeof(u->host) - 1;
    memcpy(u->host, url, hl);
    u->host[hl] = 0;
    if (path) {
        strncpy(u->path, path, sizeof(u->path) - 1);
    } else strcpy(u->path, "/");
    return 0;
}

static int readSome(int fd, char* buf, int max, int timeoutMs) {
    fd_set fds;
    struct timeval tv;
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    if (select(fd + 1, &fds, NULL, NULL, &tv) <= 0) return -1;
    int n = recv(fd, buf, max, 0);
    return n;
}

static int fetchOnce(const struct Url* u, char** body, int* bodyLen,
                     char* hdrHost, int hdrMax, char* errbuf, int errlen) {
    *body = NULL;
    *bodyLen = 0;

    struct hostent* he = gethostbyname(u->host);
    if (!he || !he->h_addr_list[0]) {
        snprintf(errbuf, errlen, "DNS: %s", u->host);
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { snprintf(errbuf, errlen, "socket()"); return -1; }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(u->port);
    sa.sin_addr.s_addr = *(unsigned long*)he->h_addr_list[0];

    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        snprintf(errbuf, errlen, "connect %s", u->host);
        closesocket(fd);
        return -1;
    }

    char req[768];
    snprintf(req, sizeof(req),
             "GET %s HTTP/1.1\r\n"
             "Host: %s\r\n"
             "User-Agent: Mozilla/5.0 (GoogleForDS)\r\n"
             "Accept: */*\r\n"
             "Connection: close\r\n"
             "\r\n",
             u->path, hdrHost);

    if (send(fd, req, strlen(req), 0) < 0) {
        snprintf(errbuf, errlen, "send()");
        closesocket(fd);
        return -1;
    }

    int cap = 16384;
    char* buf = (char*)malloc(cap);
    if (!buf) { closesocket(fd); snprintf(errbuf, errlen, "oom"); return -1; }
    int len = 0, total = 0;
    int headerEnd = -1;
    int timeout = 8000;

    while (total < 96 * 1024) {
        if (len + 4096 > cap) {
            cap *= 2;
            char* nb = (char*)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        int n = readSome(fd, buf + len, 4096, timeout);
        if (n < 0) break;
        if (n == 0) break;
        len += n;
        total += n;
        if (headerEnd < 0) {
            char* p = strstr(buf, "\r\n\r\n");
            if (p) headerEnd = (int)(p - buf) + 4;
        }
        timeout = 4000;
    }
    closesocket(fd);

    if (headerEnd < 0) {
        free(buf);
        snprintf(errbuf, errlen, "http: pas de reponse");
        return -1;
    }

    // status
    int status = 0;
    {
        char sc[16];
        const char* sp = strstr(buf, " ");
        if (sp) {
            int i = 0;
            sp++;
            while (sp[i] >= '0' && sp[i] <= '9' && i < 3) { sc[i] = sp[i]; i++; }
            sc[i] = 0;
            status = atoi(sc);
        }
    }

    // host override for redirects (absolute-form location)
    (void)hdrHost; (void)hdrMax;

    // chunked?
    int chunked = (headerEnd >= 7) &&
        ((strstr(buf, "Transfer-Encoding: chunked") != NULL ||
          strstr(buf, "transfer-encoding: chunked") != NULL));

    char* out;
    int outLen;
    if (chunked) {
        out = (char*)malloc(len);
        outLen = 0;
        char* p = buf + headerEnd;
        while (p < buf + len) {
            char* eol = strstr(p, "\r\n");
            if (!eol) break;
            int sz = (int)strtol(p, NULL, 16);
            if (sz <= 0) break;
            p = eol + 2;
            if (p + sz > buf + len) sz = (int)(buf + len - p);
            memcpy(out + outLen, p, sz);
            outLen += sz;
            p += sz + 2;
        }
        free(buf);
    } else {
        out = buf;
        outLen = len - headerEnd;
        memmove(out, out + headerEnd, outLen);
    }

    *body = out;
    *bodyLen = outLen;
    return status;
}

// case-insensitive substring limited to hdrLen bytes (headers only)
static const char* strncasestr_local(const char* hay, const char* needle, int maxlen) {
    int nl = strlen(needle);
    for (int i = 0; i + nl <= maxlen; i++) {
        int j = 0;
        while (j < nl) {
            char a = hay[i + j], b = needle[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            j++;
        }
        if (j == nl) return hay + i;
    }
    return NULL;
}

// follow one redirect: returns Location value, -1 if none
static int fetchRedirect(const struct Url* u, char* loc, int locmax,
                         char* errbuf, int errlen);

int httpGet(const char* url, char** out, int* outlen, int maxlen,
            char* errbuf, int errlen) {
    struct Url u;
    if (parseUrl(url, &u) < 0) {
        snprintf(errbuf, errlen, "URL non supportee (https impossible sur DS)");
        return -1;
    }
    for (int hop = 0; hop < 4; hop++) {
        char* body = NULL;
        int blen = 0;
        int st = fetchOnce(&u, &body, &blen, u.host, sizeof(u.host), errbuf, errlen);
        if (st < 0) return -1;
        if ((st == 301 || st == 302 || st == 303 || st == 307 || st == 308)) {
            free(body);
            char loc[512];
            if (fetchRedirect(&u, loc, sizeof(loc), errbuf, errlen) < 0) return -1;
            if (parseUrl(loc, &u) < 0) {
                snprintf(errbuf, errlen, "redirect https");
                return -1;
            }
            continue;
        }
        if (st != 200) {
            free(body);
            snprintf(errbuf, errlen, "http %d", st);
            return -1;
        }
        if (blen > maxlen) blen = maxlen;
        *out = body;
        *outlen = blen;
        return 0;
    }
    snprintf(errbuf, errlen, "trop de redirections");
    return -1;
}

// follow one redirect: returns Location value, -1 if none
static int fetchRedirect(const struct Url* u, char* loc, int locmax,
                         char* errbuf, int errlen) {
    struct hostent* he = gethostbyname(u->host);
    if (!he) { snprintf(errbuf, errlen, "DNS"); return -1; }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(u->port);
    sa.sin_addr.s_addr = *(unsigned long*)he->h_addr_list[0];
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        closesocket(fd); snprintf(errbuf, errlen, "connect"); return -1;
    }
    char req[768];
    snprintf(req, sizeof(req),
             "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0 (GoogleForDS)\r\nConnection: close\r\n\r\n",
             u->path, u->host);
    send(fd, req, strlen(req), 0);
    char hdr[4096];
    int got = 0;
    while (got < (int)sizeof(hdr) - 1) {
        int n = readSome(fd, hdr + got, sizeof(hdr) - 1 - got, 5000);
        if (n <= 0) break;
        got += n;
        if (strstr(hdr, "\r\n\r\n")) break;
    }
    closesocket(fd);
    hdr[got] = 0;
    const char* p = strncasestr_local(hdr, "\r\nlocation:", got);
    if (!p) { snprintf(errbuf, errlen, "pas de location"); return -1; }
    p += 11;
    while (*p == ' ') p++;
    int i = 0;
    while (p[i] && p[i] != '\r' && i < locmax - 1) { loc[i] = p[i]; i++; }
    loc[i] = 0;
    return 0;
}
