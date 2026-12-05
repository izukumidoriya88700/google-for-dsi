#include "app.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <time.h>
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

// ---------------------------------------------------------------------------
// progression + annulation (branche depuis main.c : affichage et touche B)
// ---------------------------------------------------------------------------
static void (*g_progress)(const char* msg) = NULL;
static int (*g_cancel)(void) = NULL;

void httpSetUi(void (*progress)(const char*), int (*cancelled)(void)) {
    g_progress = progress;
    g_cancel = cancelled;
}

static int netCancelled(void) { return g_cancel && g_cancel(); }

static void netMsg1(const char* fmt, const char* a) {
    if (!g_progress) return;
    char buf[128];
    snprintf(buf, sizeof(buf), fmt, a);
    g_progress(buf);
}

static void netMsg2(const char* fmt, const char* a, int b) {
    if (!g_progress) return;
    char buf[128];
    snprintf(buf, sizeof(buf), fmt, a, b);
    g_progress(buf);
}

// ---------------------------------------------------------------------------
// resolution DNS rapide : requete UDP directe vers les serveurs DNS de la
// connexion (Wifi_GetIPInfo), avec delai court. gethostbyname de dswifi
// n'essaie que le premier serveur et peut rester bloque ; on l'utilise en
// dernier recours seulement.
// ---------------------------------------------------------------------------
static unsigned short g_dnsId = 0x2A71;

static int parseDnsA(const unsigned char* r, int n, unsigned long* out) {
    if (r[3] & 0x0F) return -1;                 // RCODE != 0
    int qd = (r[4] << 8) | r[5];
    int an = (r[6] << 8) | r[7];
    int p = 12;
    while (qd-- > 0 && p < n) {                 // sauter la question
        while (p < n) {
            int l = r[p];
            if (l == 0) { p++; break; }
            if ((l & 0xC0) == 0xC0) { p += 2; break; }
            p += l + 1;
        }
        p += 4;
    }
    for (int i = 0; i < an && p + 12 <= n; i++) {
        if ((r[p] & 0xC0) == 0xC0) p += 2;
        else { while (p < n && r[p]) p += r[p] + 1; p++; }
        if (p + 10 > n) break;
        int type = (r[p] << 8) | r[p + 1];
        int rdlen = (r[p + 8] << 8) | r[p + 9];
        p += 10;
        if (type == 1 && rdlen == 4 && p + 4 <= n) {
            memcpy(out, r + p, 4);
            return 0;
        }
        p += rdlen;
    }
    return -1;
}

static int dnsQueryServer(unsigned long servip, const char* host,
                          unsigned long* out) {
    if (!servip) return -1;
    unsigned char pkt[280];
    unsigned short id = ++g_dnsId;
    pkt[0] = (unsigned char)(id >> 8);
    pkt[1] = (unsigned char)(id & 0xFF);
    pkt[2] = 0x01; pkt[3] = 0x00;               // recursif
    pkt[4] = 0; pkt[5] = 1;                     // 1 question
    memset(pkt + 6, 0, 6);
    int p = 12;
    const char* s = host;
    while (*s && p < (int)sizeof(pkt) - 6) {
        const char* dot = strchr(s, '.');
        int l = dot ? (int)(dot - s) : (int)strlen(s);
        if (l <= 0 || l > 63) return -1;
        pkt[p++] = (unsigned char)l;
        memcpy(pkt + p, s, (size_t)l);
        p += l;
        if (!dot) break;
        s = dot + 1;
    }
    pkt[p++] = 0;
    pkt[p++] = 0; pkt[p++] = 1;                 // type A
    pkt[p++] = 0; pkt[p++] = 1;                 // classe IN

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    sa.sin_addr.s_addr = servip;

    for (int tries = 0; tries < 2; tries++) {
        sendto(fd, (char*)pkt, p, 0, (struct sockaddr*)&sa, sizeof(sa));
        for (int wait = 0; wait < 25; wait++) {  // 2,5 s par essai
            fd_set r;
            struct timeval tv = { 0, 100000 };
            FD_ZERO(&r);
            FD_SET(fd, &r);
            if (select(fd + 1, &r, NULL, NULL, &tv) <= 0) continue;
            unsigned char resp[512];
            int n = recv(fd, (char*)resp, sizeof(resp), 0);
            if (n < 12) continue;
            if (resp[0] != pkt[0] || resp[1] != pkt[1]) continue;
            if (parseDnsA(resp, n, out) == 0) { closesocket(fd); return 0; }
            continue;
        }
    }
    closesocket(fd);
    return -1;
}

#define DNS_CACHE_N 8
static struct { char host[64]; unsigned long ip; } g_dnsCache[DNS_CACHE_N];
static int g_dnsCacheN = 0;

static unsigned long dnsCacheGet(const char* host) {
    for (int i = 0; i < g_dnsCacheN; i++)
        if (!strcmp(g_dnsCache[i].host, host)) return g_dnsCache[i].ip;
    return 0;
}

static void dnsCacheAdd(const char* host, unsigned long ip) {
    if (g_dnsCacheN < DNS_CACHE_N) {
        strncpy(g_dnsCache[g_dnsCacheN].host, host, 63);
        g_dnsCache[g_dnsCacheN].host[63] = 0;
        g_dnsCache[g_dnsCacheN].ip = ip;
        g_dnsCacheN++;
    }
}

static int dnsResolve(const char* host, unsigned long* out,
                      char* errbuf, int errlen) {
    unsigned long c = dnsCacheGet(host);
    if (c) { *out = c; return 0; }
    netMsg1("DNS : %s", host);
    struct in_addr gw, nm, d1, d2;
    Wifi_GetIPInfo(&gw, &nm, &d1, &d2);
    if (d1.s_addr && dnsQueryServer(d1.s_addr, host, out) == 0) {
        dnsCacheAdd(host, *out);
        return 0;
    }
    if (d2.s_addr && d2.s_addr != d1.s_addr &&
        dnsQueryServer(d2.s_addr, host, out) == 0) {
        dnsCacheAdd(host, *out);
        return 0;
    }
    struct hostent* he = gethostbyname(host);
    if (he && he->h_addr_list[0]) {
        *out = *(unsigned long*)he->h_addr_list[0];
        dnsCacheAdd(host, *out);
        return 0;
    }
    snprintf(errbuf, errlen, "DNS: %s", host);
    return -1;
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
    (void)hdrHost; (void)hdrMax;
    *body = NULL;
    *bodyLen = 0;

    unsigned long ip = 0;
    if (dnsResolve(u->host, &ip, errbuf, errlen) < 0) return -1;

    netMsg1("Connexion : %s", u->host);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { snprintf(errbuf, errlen, "socket()"); return -1; }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(u->port);
    sa.sin_addr.s_addr = ip;

    // connect bloquant : dswifi reessaie le SYN ~7 fois (max ~25 s) avant
    // d'echouer ; select() en ecriture est fiable dans dswifi, donc pas de
    // connect non bloquant ici.
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        snprintf(errbuf, errlen, "connexion %s impossible", u->host);
        closesocket(fd);
        return -1;
    }
    if (netCancelled()) {
        closesocket(fd);
        snprintf(errbuf, errlen, "Annule");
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

    int cap = 65536;
    char* buf = (char*)malloc(cap);
    if (!buf) { closesocket(fd); snprintf(errbuf, errlen, "oom"); return -1; }
    int len = 0, total = 0;
    int headerEnd = -1;
    int timeout = 8000;
    time_t t0 = time(NULL);
    int shownKo = 0;

    while (total < 512 * 1024) {
        if (netCancelled()) {
            free(buf);
            closesocket(fd);
            snprintf(errbuf, errlen, "Annule");
            return -1;
        }
        if (time(NULL) - t0 > 60) break;    // garde-fou global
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
        if (total / 32768 > shownKo) {
            shownKo = total / 32768;
            netMsg2("Reception %s : %d Ko", u->host, shownKo * 32);
        }
        if (headerEnd < 0) {
            char* p = strstr(buf, "\r\n\r\n");
            if (p) headerEnd = (int)(p - buf) + 4;
        }
        timeout = 6000;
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
    unsigned long ip = 0;
    if (dnsResolve(u->host, &ip, errbuf, errlen) < 0) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(u->port);
    sa.sin_addr.s_addr = ip;
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        closesocket(fd); snprintf(errbuf, errlen, "connexion impossible"); return -1;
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
