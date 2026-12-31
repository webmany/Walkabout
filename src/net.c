/* Plain HTTP/1.0 over bsdsocket.library, directly or through a proxy.
   HTTPS works only through a "secure proxy" that fetches it for us;
   AmiSSL comes later. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

#include <exec/types.h>
#include <proto/exec.h>
#include <proto/socket.h>
#include <proto/dos.h>
#include <dos/dos.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>

#include "net.h"
#include "url.h"
#include "prefs.h"
#include "cookies.h"
#include "ftp.h"
#include "gopher.h"
#include "tls.h"
#include "inflate.h"

#define USER_AGENT     "Walkabout/0.10 (AmigaOS 3.2; 68k)"
#define MAX_REDIRECTS  5
#define MAX_RESPONSE   (16L * 1024 * 1024)
#define RECV_CHUNK     8192

extern struct Library *SocketBase;     /* opened in main.c */


/* If-Modified-Since / If-None-Match for the next http_get. */
static char valid_lm[64], valid_etag[128];
static long range_len;                 /* >0: ask for only the first range_len bytes */
static char range_hdr[48];
static const Prefs *net_prefs;

static int ci_prefix(const char *s, const char *prefix);

static long gmt_offset_secs;

void http_set_gmt_offset(long minutes_east)
{
    gmt_offset_secs = -minutes_east * 60;      /* local = UTC + offset */
}

long http_now(void)
{
    return (long)time(NULL) + gmt_offset_secs;
}

static CookieJar *jar;
static int cookie_policy = COOKIES_ACCEPT;
static char page_host[URL_HOST_MAX];

void http_use_cookies(void *j, int policy)
{
    jar = j;
    cookie_policy = policy;
}

void http_set_page_host(const char *host)
{
    snprintf(page_host, sizeof(page_host), "%s", host ? host : "");
}

/* May cookies go to and come from this host now? */
static int cookies_allowed(const Url *u)
{
    if (!jar || cookie_policy == COOKIES_NEVER)
        return 0;
    if (cookie_policy == COOKIES_SAME_SITE && page_host[0] && !cookies_same_site(u->host, page_host))
        return 0;
    return 1;
}

/* Store every Set-Cookie in a reply. */
static void take_cookies(const Url *u, const char *headers)
{
    const char *line = strchr(headers, '\n');
    long now = http_now();
    static char value[COOKIE_SIZE_MAX + 1];
    while (line) {
        const char *eol;
        line++;
        eol = strchr(line, '\n');
        if (!eol)
            eol = line + strlen(line);
        if (eol - line > 11 && ci_prefix(line, "set-cookie:")) {
            const char *v = line + 11, *e = eol;
            while (*v == ' ' || *v == '\t')
                v++;
            if (e > v && e[-1] == '\r')
                e--;
            if (e - v <= COOKIE_SIZE_MAX) {
                memcpy(value, v, (size_t)(e - v));
                value[e - v] = '\0';
                cookies_set(jar, u->host, u->path, strcmp(u->scheme, "https") == 0, value, now);
            }
        }
        line = *eol ? eol : NULL;
    }
}

static int pool_limit = 4;               /* the Connections setting, 1-4 */

void http_use_prefs(const struct Prefs *prefs)
{
    net_prefs = prefs;
    pool_limit = prefs && prefs->connections >= 1 && prefs->connections <= 4
                 ? prefs->connections : 4;
}

/* The proxy for this address, if any. */
static int proxy_for(const Url *u, const char **host, int *port)
{
    const Prefs *p = net_prefs;
    if (!p || prefs_bypass_proxy(p, u->host))
        return 0;
    if (strcmp(u->scheme, "https") == 0 && p->secure_proxy[0]) {
        *host = p->secure_proxy;
        *port = p->secure_proxy_port;
        return 1;
    }
    if ((strcmp(u->scheme, "http") == 0 || strcmp(u->scheme, "ftp") == 0) && p->http_proxy[0]) {
        *host = p->http_proxy;
        *port = p->http_proxy_port;
        return 1;
    }
    return 0;
}

static int ci_prefix(const char *s, const char *prefix)
{
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix))
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

int http_header(const HttpResponse *resp, const char *name, char *out, int outlen)
{
    const char *line = resp->headers;
    size_t nlen = strlen(name);

    if (!line || outlen <= 0)
        return -1;
    /* Skip the status line. */
    line = strchr(line, '\n');
    while (line && *line) {
        line++;
        if (ci_prefix(line, name) && line[nlen] == ':') {
            const char *v = line + nlen + 1;
            int n = 0;
            while (*v == ' ' || *v == '\t')
                v++;
            while (*v && *v != '\r' && *v != '\n' && n < outlen - 1)
                out[n++] = *v++;
            out[n] = '\0';
            return 0;
        }
        line = strchr(line, '\n');
    }
    return -1;
}

void http_free(HttpResponse *resp)
{
    free(resp->data);
    memset(resp, 0, sizeof(*resp));
}

static const char *post_body;
static long post_len;
static char post_type[120];

void http_set_post_type(const char *type)
{
    snprintf(post_type, sizeof(post_type), "%s", type ? type : "");
}

static const char *post_headers(long len)
{
    static char h[200];
    snprintf(h, sizeof(h), "Content-Type: %s\r\nContent-Length: %ld\r\n",
             post_type[0] ? post_type : "application/x-www-form-urlencoded", len);
    return h;
}

/* The secure connection on cur_tls_sock, if any: sending and receiving
   on that socket go through TLS. Only one https fetch runs at a time. */
static Tls *cur_tls;
static long cur_tls_sock = -1;

static long net_recv(long s, char *buf, long len)
{
    if (cur_tls && s == cur_tls_sock)
        return tls_recv(cur_tls, buf, len);
    return recv(s, buf, len, 0);
}

static int send_all(long s, const char *buf, long len)
{
    while (len > 0) {
        long n = cur_tls && s == cur_tls_sock ? tls_send(cur_tls, buf, len) : send(s, (APTR)buf, len, 0);
        if (n <= 0)
            return -1;
        buf += n;
        len -= n;
    }
    return 0;
}

/* Locate the blank line ending the headers. Returns the offset of the body
   or -1 if not seen yet. */
static long find_body(const char *buf, long len)
{
    long i;
    for (i = 0; i + 1 < len; i++) {
        if (buf[i] == '\n' && buf[i + 1] == '\n')
            return i + 2;
        if (i + 3 < len && buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n')
            return i + 4;
    }
    return -1;
}

/* ---- Receiving: into memory, or to a sink once the headers are in ---- */

static HttpSink *sink;

typedef struct {
    char *buf;
    long len, cap;               /* bytes in buf, its size */
    long body_at;                /* where the body starts, -1 until the headers are in */
    long total;                  /* Content-Length, or -1 */
    long got;                    /* body bytes so far */
    int streaming;               /* the body goes to the sink */
    int sink_later;              /* compressed: unpack first, then give it to the sink */
    int chunked;                 /* Transfer-Encoding: chunked, decoded as it comes */
    int ch_state;                /* CH_ below */
    long ch_left;                /* bytes left in this chunk (or its size so far) */
    int ch_line;                 /* length of the trailer line so far */
    int closed;                  /* ended by the server closing */
} Recv;

enum { CH_SIZE, CH_EXT, CH_DATA, CH_DATA_END, CH_TRAILER, CH_DONE };

/* Decode n bytes of chunked body at p in place. Returns the bytes left. */
static long dechunk(Recv *r, char *p, long n)
{
    long in = 0, out = 0;
    while (in < n && r->ch_state != CH_DONE) {
        char c = p[in];
        switch (r->ch_state) {
        case CH_SIZE:
            in++;
            if (c >= '0' && c <= '9')
                r->ch_left = r->ch_left * 16 + (c - '0');
            else if ((c | 32) >= 'a' && (c | 32) <= 'f')
                r->ch_left = r->ch_left * 16 + ((c | 32) - 'a' + 10);
            else if (c == '\n')
                r->ch_state = r->ch_left ? CH_DATA : CH_TRAILER;
            else if (c != '\r')
                r->ch_state = CH_EXT;              /* ;extension, or spaces */
            if (r->ch_state == CH_TRAILER)
                r->ch_line = 0;
            break;
        case CH_EXT:
            in++;
            if (c == '\n') {
                r->ch_state = r->ch_left ? CH_DATA : CH_TRAILER;
                r->ch_line = 0;
            }
            break;
        case CH_DATA: {
            long k = n - in < r->ch_left ? n - in : r->ch_left;
            memmove(p + out, p + in, (size_t)k);
            out += k;
            in += k;
            r->ch_left -= k;
            if (!r->ch_left)
                r->ch_state = CH_DATA_END;
            break;
        }
        case CH_DATA_END:
            in++;
            if (c == '\n') {
                r->ch_state = CH_SIZE;
                r->ch_left = 0;
            }
            break;
        case CH_TRAILER:
            in++;
            if (c == '\n') {
                if (r->ch_line == 0)
                    r->ch_state = CH_DONE;
                r->ch_line = 0;
            } else if (c != '\r') {
                r->ch_line++;
            }
            break;
        }
    }
    return out;
}

/* The headers in r->buf are complete: note the length and offer the body
   to the sink. Returns 0, 1 if the sink stopped it, -1 if writing failed. */
/* A .gz or .tgz file: its gzip is the file, not just how it was sent. */
static int packed_file(const char *path)
{
    size_t n = strcspn(path, "?#");
    return (n > 3 && strncmp(path + n - 3, ".gz", 3) == 0) || (n > 4 && strncmp(path + n - 4, ".tgz", 4) == 0);
}

static int headers_ready(Recv *r, const Url *u)
{
    HttpResponse tmp;
    char cl[24];
    int status = 0, rc = 0;

    r->buf[r->body_at - 1] = '\0';
    memset(&tmp, 0, sizeof(tmp));
    tmp.headers = r->buf;
    if (http_header(&tmp, "Content-Length", cl, sizeof(cl)) == 0)
        r->total = atol(cl);
    if (http_header(&tmp, "Transfer-Encoding", cl, sizeof(cl)) == 0 && strstr(cl, "hunked")) {
        r->chunked = 1;
        r->total = -1;                   /* the chunks say how long it is */
    }
    if (sscanf(r->buf, "HTTP/%*d.%*d %d", &status) == 1 && (status == 204 || status == 304 || status < 200)) {
        r->total = 0;                    /* never a body */
        r->chunked = 0;
    }
    status = 0;
    if (sink && sscanf(r->buf, "HTTP/%*d.%*d %d", &status) == 1 && status >= 200 && status < 300) {
        static char where[URL_PATH_MAX + URL_HOST_MAX + 200];
        int w;
        url_format(u, where, sizeof(where));
        w = sink->want(sink, where, r->buf);
        if (w < 0) {
            rc = 1;
        } else if (w > 0) {
            char ce[40];
            if (http_header(&tmp, "Content-Encoding", ce, sizeof(ce)) == 0 && inflate_encoding(ce) &&
                !packed_file(u->path))
                r->sink_later = 1;       /* a packed body can't be unpacked as it streams */
            else
                r->streaming = 1;
        }
    }
    r->buf[r->body_at - 1] = '\n';
    if (rc)
        return rc;
    if (r->chunked)
        r->len = r->body_at + dechunk(r, r->buf + r->body_at, r->len - r->body_at);
    r->got = r->len - r->body_at;
    if (r->streaming) {
        if (r->total >= 0 && r->got > r->total)
            r->got = r->total;
        if (r->got > 0 && sink->write(sink, r->buf + r->body_at, r->got))
            return -1;
        sink->written = r->got;
        r->len = r->body_at;
    }
    return 0;
}

static int recv_start(Recv *r)
{
    memset(r, 0, sizeof(*r));
    r->cap = 64 * 1024;
    r->body_at = -1;
    r->total = -1;
    r->buf = malloc((size_t)r->cap + 1);
    return r->buf ? 0 : -1;
}

/* Read from s until it closes or the whole body has come. Returns 0,
   1 if stopped, -1 on an error (err says what). */
static int receive(long s, Recv *r, const Url *u, char *err, int errlen,
                   HttpProgressFn progress, void *userdata)
{
    for (;;) {
        long n;
        if (r->cap - r->len < RECV_CHUNK) {
            char *nb;
            if (r->cap >= MAX_RESPONSE) {
                snprintf(err, (size_t)errlen, "The page is too large (over %ld MB).", MAX_RESPONSE / (1024 * 1024));
                return -1;
            }
            nb = realloc(r->buf, (size_t)r->cap * 2 + 1);
            if (!nb) {
                snprintf(err, (size_t)errlen, "Out of memory.");
                return -1;
            }
            r->buf = nb;
            r->cap *= 2;
        }
        n = net_recv(s, r->buf + r->len, RECV_CHUNK);
        if (n < 0) {
            snprintf(err, (size_t)errlen, "The connection to %s failed while loading.", u->host);
            return -1;
        }
        if (n == 0) {
            r->closed = 1;
            break;
        }
        if (r->chunked && r->body_at >= 0)
            n = dechunk(r, r->buf + r->len, n);
        if (r->streaming) {
            if (r->total >= 0 && r->got + n > r->total)
                n = r->total - r->got;
            if (n > 0 && sink->write(sink, r->buf + r->len, n)) {
                snprintf(err, (size_t)errlen, "The file couldn't be written. Is the disk full?");
                return -1;
            }
            r->got += n;
            sink->written = r->got;
        } else {
            r->len += n;
            if (r->body_at < 0) {
                r->body_at = find_body(r->buf, r->len);
                if (r->body_at >= 0) {
                    int h = headers_ready(r, u);
                    if (h > 0) {
                        snprintf(err, (size_t)errlen, "Stopped.");
                        return 1;
                    }
                    if (h < 0) {
                        snprintf(err, (size_t)errlen, "The file couldn't be written. Is the disk full?");
                        return -1;
                    }
                }
            } else {
                r->got = r->len - r->body_at;
            }
        }
        if (progress && progress(userdata, r->body_at >= 0 ? r->got : 0, r->total)) {
            snprintf(err, (size_t)errlen, "Stopped.");
            return 1;
        }
        if (r->body_at >= 0 && (r->chunked ? r->ch_state == CH_DONE : r->total >= 0 && r->got >= r->total))
            break;
    }
    return 0;
}

/* Hand what arrived to resp. */
static void recv_finish(Recv *r, HttpResponse *resp)
{
    r->buf[r->len] = '\0';
    r->buf[r->body_at - 1] = '\0';
    resp->data = resp->headers = r->buf;
    resp->body = r->buf + r->body_at;
    resp->body_len = r->len - r->body_at;
    resp->streamed = r->streaming;
    if (r->total >= 0 && resp->body_len > r->total) {
        resp->body_len = r->total;
        resp->body[r->total] = '\0';
    }
    r->buf = NULL;
}

/* Hide header 'name' (at a line start) by changing its first letter to X,
   so "Content-Encoding" becomes "Xontent-Encoding". */
static void hide_header(char *headers, const char *name)
{
    size_t n = strlen(name);
    char *p = headers;
    while ((p = strchr(p, '\n')) != NULL) {
        size_t i;
        p++;
        for (i = 0; i < n; i++) {
            char c = p[i];
            if (c >= 'A' && c <= 'Z')
                c += 32;
            if (c != name[i])
                break;
        }
        if (i == n && p[n] == ':')
            p[0] = 'X';
    }
}

/* A body sent gzip- or deflate-compressed, unpacked. The headers that
   describe the packed form are hidden, so the cache and the rest of
   Walkabout see an ordinary page. */
static int unpack_body(HttpResponse *resp, const char *host, char *err, int errlen)
{
    char ce[40], *out, *data;
    long outlen, hl;
    int fmt, rc;

    if (resp->streamed || resp->body_len == 0 || http_header(resp, "Content-Encoding", ce, sizeof(ce)) != 0 ||
        !(fmt = inflate_encoding(ce)))
        return 0;
    rc = inflate_data((const unsigned char *)resp->body, resp->body_len, fmt, 32L << 20, &out, &outlen);
    if (rc == INFLATE_NOMEM) {
        snprintf(err, (size_t)errlen, "There isn't enough memory to unpack this page from %s.", host);
        return -1;
    }
    if (rc == INFLATE_BAD) {
        snprintf(err, (size_t)errlen, "%s sent a compressed page that Walkabout couldn't unpack.", host);
        return -1;
    }
    hl = (long)strlen(resp->headers);
    if (!(data = malloc((size_t)hl + 1 + (size_t)outlen + 1))) {
        free(out);
        snprintf(err, (size_t)errlen, "There isn't enough memory to unpack this page from %s.", host);
        return -1;
    }
    memcpy(data, resp->headers, (size_t)hl + 1);
    memcpy(data + hl + 1, out, (size_t)outlen + 1);
    free(out);
    hide_header(data, "content-encoding");
    hide_header(data, "content-length");
    free(resp->data);
    resp->data = resp->headers = data;
    resp->body = data + hl + 1;
    resp->body_len = outlen;
    return 0;
}

/* Connect to host:port. Returns the socket or -1 (err says why); *addr
   gets the address. */
static long tcp_connect(const char *host, int port, struct in_addr *addr, int proxy, char *err, int errlen)
{
    struct hostent *he;
    struct sockaddr_in sa;
    long s;

    if (!SocketBase) {
        snprintf(err, (size_t)errlen, "No TCP/IP stack is running (bsdsocket.library not found). Start Roadshow or another stack first.");
        return -1;
    }
    he = gethostbyname((STRPTR)host);
    if (!he) {
        snprintf(err, (size_t)errlen, proxy ? "Can't find the proxy server \"%s\"." : "Can't find the server \"%s\".", host);
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    memcpy(&sa.sin_addr, he->h_addr, (size_t)he->h_length);
    if (addr)
        *addr = sa.sin_addr;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        snprintf(err, (size_t)errlen, "Can't create a network socket.");
        return -1;
    }
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        CloseSocket(s);
        snprintf(err, (size_t)errlen, proxy ? "Can't connect to the proxy %s port %u." : "Can't connect to %s port %u.",
                 host, (unsigned)port);
        return -1;
    }
    return s;
}

static char last_security[80];

/* ---- Connections kept open between requests (HTTP/1.1 keep-alive) ---- */

#define POOL_MAX   4
#define POOL_IDLE 30                     /* seconds before an idle one is closed */
typedef struct {
    int open;
    long sock;
    Tls *tls;
    char host[URL_HOST_MAX];
    int port, secure;
    unsigned long since;
    char security[80];
} PoolConn;
static PoolConn pool[POOL_MAX];

static void pool_drop(PoolConn *c)
{
    if (c->tls)
        tls_end(c->tls);
    CloseSocket(c->sock);
    c->open = 0;
    c->tls = NULL;
}

/* An open connection to host:port, or -1. A TLS one becomes cur_tls. */
static long pool_take(const char *host, int port, int secure)
{
    unsigned long now = http_now();
    int i;
    for (i = 0; i < POOL_MAX; i++) {
        PoolConn *c = &pool[i];
        if (!c->open)
            continue;
        if (now - c->since > POOL_IDLE) {
            pool_drop(c);
            continue;
        }
        if (c->port == port && c->secure == secure && strcmp(c->host, host) == 0) {
            long s = c->sock;
            if (c->tls) {
                cur_tls = c->tls;
                cur_tls_sock = s;
            }
            snprintf(last_security, sizeof(last_security), "%s", c->security);
            c->open = 0;
            c->tls = NULL;
            return s;
        }
    }
    return -1;
}

/* Keep socket s (the current connection) for the next request there. */
static void pool_put(long s, const char *host, int port, int secure)
{
    int i, slot = 0, open = 0;
    for (i = 0; i < POOL_MAX; i++)
        open += pool[i].open;
    if (open >= pool_limit) {
        /* at the limit: the oldest goes to make room */
        for (i = 0; i < POOL_MAX; i++)
            if (pool[i].open && (!pool[slot].open || pool[i].since < pool[slot].since))
                slot = i;
        pool_drop(&pool[slot]);
    }
    for (i = 0; i < POOL_MAX; i++) {
        if (!pool[i].open) {
            slot = i;
            break;
        }
        if (pool[i].since < pool[slot].since)
            slot = i;                    /* full: replace the oldest */
    }
    if (pool[slot].open)
        pool_drop(&pool[slot]);
    pool[slot].open = 1;
    pool[slot].sock = s;
    pool[slot].tls = (cur_tls && cur_tls_sock == s) ? cur_tls : NULL;
    if (pool[slot].tls) {
        cur_tls = NULL;
        cur_tls_sock = -1;
    }
    snprintf(pool[slot].host, sizeof(pool[slot].host), "%s", host);
    pool[slot].port = port;
    pool[slot].secure = secure;
    pool[slot].since = http_now();
    snprintf(pool[slot].security, sizeof(pool[slot].security), "%s", last_security);
}

void http_close_idle(void)
{
    int i;
    for (i = 0; i < POOL_MAX; i++)
        if (pool[i].open)
            pool_drop(&pool[i]);
}

/* ---- Logins (Basic authentication), kept until quit ---- */

#define LOGINS 8
static struct { char host[URL_HOST_MAX]; char token[200]; } logins[LOGINS];
static int nlogins;

static void base64(const unsigned char *in, int n, char *out, int outlen)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int i, o = 0;
    for (i = 0; i < n && o + 5 < outlen; i += 3) {
        unsigned long v = (unsigned long)in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = a[(v >> 18) & 63];
        out[o++] = a[(v >> 12) & 63];
        out[o++] = i + 1 < n ? a[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? a[v & 63] : '=';
    }
    out[o] = '\0';
}

static int login_index(const char *host)
{
    int i;
    for (i = 0; i < nlogins; i++)
        if (strcmp(logins[i].host, host) == 0)
            return i;
    return -1;
}

void http_set_login(const char *host, const char *user, const char *pass)
{
    char both[150];
    int i = login_index(host);
    if (!user) {
        if (i >= 0)
            logins[i] = logins[--nlogins];
        return;
    }
    if (i < 0)
        i = nlogins < LOGINS ? nlogins++ : LOGINS - 1;
    snprintf(logins[i].host, sizeof(logins[i].host), "%s", host);
    snprintf(both, sizeof(both), "%s:%s", user, pass ? pass : "");
    base64((const unsigned char *)both, (int)strlen(both), logins[i].token, sizeof(logins[i].token));
    memset(both, 0, sizeof(both));
}

int http_has_login(const char *host)
{
    return login_index(host) >= 0;
}

/* May the connection stay open after this reply? */
static int keep_alive(const Recv *r)
{
    HttpResponse tmp;
    char conn[40];
    int minor = 0;
    if (r->closed || r->streaming || r->body_at < 0 || (!r->chunked && r->total < 0))
        return 0;
    memset(&tmp, 0, sizeof(tmp));
    tmp.headers = r->buf;
    sscanf(r->buf, "HTTP/1.%d", &minor);
    if (http_header(&tmp, "Connection", conn, sizeof(conn)) == 0) {
        char *q;
        for (q = conn; *q; q++)
            if (*q >= 'A' && *q <= 'Z')
                *q += 32;
        if (strstr(conn, "close"))
            return 0;
        if (strstr(conn, "keep-alive"))
            return 1;
    }
    return minor >= 1;
}

const char *http_security(void)
{
    return last_security;
}

static void close_conn(long s)
{
    if (cur_tls && s == cur_tls_sock) {
        tls_end(cur_tls);
        cur_tls = NULL;
        cur_tls_sock = -1;
    }
    CloseSocket(s);
}

static int fetch_once(const Url *u, HttpResponse *resp, char *err, int errlen,
                      HttpProgressFn progress, void *userdata)
{
    static char req[2 * URL_PATH_MAX + 2 * URL_HOST_MAX + 512 + COOKIE_SIZE_MAX + 16];
    static char cookie[COOKIE_SIZE_MAX];
    static char host[URL_HOST_MAX + 8];
    static char auth[230];
    static char target[URL_PATH_MAX + URL_HOST_MAX + 200];
    const char *conn_host = u->host, *proxy_host = NULL;
    int conn_port = u->port, proxy_port = 0;
    int via_proxy = proxy_for(u, &proxy_host, &proxy_port);
    int default_port = strcmp(u->scheme, "https") == 0 ? 443 : strcmp(u->scheme, "ftp") == 0 ? 21 : 80;
    Recv r;
    long s;
    int reqlen, rc, reused = 0, attempt;
    int secure = strcmp(u->scheme, "https") == 0 && !via_proxy;

    memset(resp, 0, sizeof(*resp));

    if (via_proxy) {
        conn_host = proxy_host;
        conn_port = proxy_port;
        url_format(u, target, sizeof(target));      /* proxies take the full address */
    } else {
        snprintf(target, sizeof(target), "%s", u->path);
    }

  for (attempt = 0; attempt < 2; attempt++) {
    /* a connection left open by the last request there, unless posting
       (a POST mustn't be sent twice if the server had closed it) */
    s = post_body || attempt ? -1 : pool_take(conn_host, conn_port, secure);
    reused = s >= 0;
    if (!reused) {
        s = tcp_connect(conn_host, conn_port, NULL, via_proxy, err, errlen);
        if (s < 0)
            return -1;
        if (secure) {
            if (!(cur_tls = tls_start(s, u->host, err, errlen))) {
                close_conn(s);
                return -1;
            }
            cur_tls_sock = s;
            snprintf(last_security, sizeof(last_security), "%s", tls_cipher(cur_tls));
        } else {
            last_security[0] = '\0';
        }
    }

    if (u->port == default_port)
        snprintf(host, sizeof(host), "%s", u->host);
    else
        snprintf(host, sizeof(host), "%s:%u", u->host, (unsigned)u->port);

    cookie[0] = '\0';
    if (cookies_allowed(u))
        cookies_header(jar, u->host, u->path, strcmp(u->scheme, "https") == 0, http_now(),
                       cookie, sizeof(cookie));

    auth[0] = '\0';
    if (login_index(u->host) >= 0)
        snprintf(auth, sizeof(auth), "Authorization: Basic %s\r\n", logins[login_index(u->host)].token);
    range_hdr[0] = '\0';
    if (range_len > 0 && !post_body)
        snprintf(range_hdr, sizeof(range_hdr), "Range: bytes=0-%ld\r\n", range_len - 1);
    reqlen = snprintf(req, sizeof(req),
                      "%s %s HTTP/1.1\r\n"
                      "Host: %s\r\n"
                      "User-Agent: " USER_AGENT "\r\n"
                      "Accept: text/html, text/plain;q=0.9, */*;q=0.5\r\n"
                      "Accept-Charset: utf-8, iso-8859-1;q=0.8\r\n"
                      "%s"
                      "%s"
                      "%s%s%s%s%s%s"
                      "%s%s%s"
                      "%s"
                      "%s"
                      "Connection: keep-alive\r\n"
                      "\r\n",
                      post_body ? "POST" : "GET", target, host,
                      range_len > 0 ? "" : "Accept-Encoding: gzip, deflate\r\n",
                      auth,
                      valid_lm[0] ? "If-Modified-Since: " : "", valid_lm, valid_lm[0] ? "\r\n" : "",
                      valid_etag[0] ? "If-None-Match: " : "", valid_etag, valid_etag[0] ? "\r\n" : "",
                      cookie[0] ? "Cookie: " : "", cookie, cookie[0] ? "\r\n" : "",
                      post_body ? post_headers(post_len) : "",
                      range_hdr);
    if (reqlen >= (int)sizeof(req)) {
        close_conn(s);
        snprintf(err, (size_t)errlen, "The address is too long.");
        return -1;
    }

    if (send_all(s, req, reqlen) < 0 || (post_body && post_len && send_all(s, post_body, post_len) < 0)) {
        close_conn(s);
        if (reused)
            continue;                    /* it had closed while idle: a new one */
        snprintf(err, (size_t)errlen, "The connection to %s was closed while sending.", u->host);
        return -1;
    }

    if (recv_start(&r) != 0) {
        close_conn(s);
        snprintf(err, (size_t)errlen, "Out of memory.");
        return -1;
    }
    rc = receive(s, &r, u, err, errlen, progress, userdata);
    if (reused && r.len == 0 && rc <= 0) {
        /* the server had closed it while idle: nothing came, try a new one */
        close_conn(s);
        free(r.buf);
        continue;
    }
    if (rc == 0 && keep_alive(&r))
        pool_put(s, conn_host, conn_port, secure);
    else
        close_conn(s);
    if (rc != 0) {
        free(r.buf);
        return rc;
    }
    break;
  }
    if (r.body_at < 0) {
        free(r.buf);
        snprintf(err, (size_t)errlen, "%s sent an incomplete reply.", u->host);
        return -1;
    }
    recv_finish(&r, resp);

    if (sscanf(resp->data, "HTTP/%*d.%*d %d", &resp->status) != 1) {
        http_free(resp);
        snprintf(err, (size_t)errlen, "%s did not send a valid HTTP reply.", u->host);
        return -1;
    }
    if (!packed_file(u->path) && unpack_body(resp, u->host, err, errlen) != 0) {
        http_free(resp);
        return -1;
    }
    if (r.sink_later) {
        /* a download that came packed: to the sink now it's unpacked */
        if (resp->body_len > 0 && sink->write(sink, resp->body, resp->body_len)) {
            http_free(resp);
            snprintf(err, (size_t)errlen, "The file couldn't be written. Is the disk full?");
            return -1;
        }
        sink->written = resp->body_len;
        resp->body_len = 0;
        resp->body[0] = '\0';
        resp->streamed = 1;
    }
    if (cookies_allowed(u))
        take_cookies(u, resp->headers);
    return 0;
}

/* ---- FTP ---- */

typedef struct {
    long s;
    char buf[4096];
    long len;
    char text[300];              /* the last reply's text */
} FtpCtl;

/* The next reply's code, or -1 if the connection failed. */
static int ftp_reply(FtpCtl *c)
{
    for (;;) {
        int code;
        long used = ftp_reply_end(c->buf, c->len, &code, c->text, sizeof(c->text));
        long n;
        if (used > 0) {
            memmove(c->buf, c->buf + used, (size_t)(c->len - used));
            c->len -= used;
            return code;
        }
        if (c->len >= (long)sizeof(c->buf) - 1) {
            /* an enormous banner: keep only the end */
            memmove(c->buf, c->buf + c->len / 2, (size_t)(c->len - c->len / 2));
            c->len -= c->len / 2;
        }
        n = recv(c->s, c->buf + c->len, sizeof(c->buf) - 1 - c->len, 0);
        if (n <= 0)
            return -1;
        c->len += n;
    }
}

/* Send a command; returns the reply's code. */
static int ftp_cmd(FtpCtl *c, const char *cmd, const char *arg)
{
    static char line[URL_PATH_MAX + 16];
    int n = snprintf(line, sizeof(line), "%s%s%s\r\n", cmd, arg ? " " : "", arg ? arg : "");
    if (n >= (int)sizeof(line) || send_all(c->s, line, n) < 0)
        return -1;
    return ftp_reply(c);
}

/* PASV and connect the data connection, to the server's own address (a
   server behind a router often gives its inside address). */
static long ftp_data(FtpCtl *c, struct in_addr addr, char *err, int errlen)
{
    unsigned char ip[4];
    int port;
    struct sockaddr_in sa;
    long s;
    if (ftp_cmd(c, "PASV", NULL) != 227 || ftp_parse_pasv(c->text, ip, &port) != 0) {
        snprintf(err, (size_t)errlen, "The FTP server wouldn't open a passive connection.");
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = addr;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        if (s >= 0)
            CloseSocket(s);
        snprintf(err, (size_t)errlen, "Can't open the FTP data connection.");
        return -1;
    }
    return s;
}

static int ftp_fetch(const Url *u, HttpResponse *resp, char *err, int errlen,
                     HttpProgressFn progress, void *userdata)
{
    static FtpCtl c;
    static char path[URL_PATH_MAX], hdr[600], where[URL_PATH_MAX + URL_HOST_MAX + 200];
    struct in_addr addr;
    Recv r;
    long d = -1, size = -1;
    int code, dir, rc = -1, n;

    memset(resp, 0, sizeof(*resp));
    memset(&r, 0, sizeof(r));
    c.len = 0;
    c.s = tcp_connect(u->host, u->port, &addr, 0, err, errlen);
    if (c.s < 0)
        return -1;
    ftp_unescape(u->path, path, sizeof(path));
    if (!path[0])
        snprintf(path, sizeof(path), "/");
    dir = path[strlen(path) - 1] == '/';

    while ((code = ftp_reply(&c)) >= 100 && code < 200)
        ;                                /* 120: ready in a moment */
    if (code != 220) {
        snprintf(err, (size_t)errlen, "%s isn't answering as an FTP server.", u->host);
        goto out;
    }
    {
        char user[64], pass[64];
        ftp_unescape(u->user[0] ? u->user : "anonymous", user, sizeof(user));
        ftp_unescape(u->user[0] ? u->pass : "walkabout@", pass, sizeof(pass));
        code = ftp_cmd(&c, "USER", user);
        if (code == 331 || code == 332)
            code = ftp_cmd(&c, "PASS", pass);
        if (code != 230 && code != 202) {
            snprintf(err, (size_t)errlen, "The FTP server refused the login: %s", c.text);
            goto out;
        }
    }
    ftp_cmd(&c, "TYPE", "I");

    if (!dir) {
        if (ftp_cmd(&c, "SIZE", path) == 213)
            size = atol(c.text);
        if ((d = ftp_data(&c, addr, err, errlen)) < 0)
            goto out;
        code = ftp_cmd(&c, "RETR", path);
        if (code == 150 || code == 125) {
            n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: %s\r\n", ftp_guess_type(path));
            if (size >= 0)
                n += snprintf(hdr + n, sizeof(hdr) - (size_t)n, "Content-Length: %ld\r\n", size);
            n += snprintf(hdr + n, sizeof(hdr) - (size_t)n, "\r\n");
            if (recv_start(&r) != 0) {
                snprintf(err, (size_t)errlen, "Out of memory.");
                goto out;
            }
            memcpy(r.buf, hdr, (size_t)n + 1);
            r.len = r.body_at = n;
            if ((rc = headers_ready(&r, u)) != 0) {
                if (rc > 0)
                    snprintf(err, (size_t)errlen, "Stopped.");
                else
                    snprintf(err, (size_t)errlen, "The file couldn't be written. Is the disk full?");
                goto out;
            }
            rc = receive(d, &r, u, err, errlen, progress, userdata);
            CloseSocket(d);
            d = -1;
            if (rc != 0)
                goto out;
            ftp_reply(&c);               /* 226 Transfer complete */
            recv_finish(&r, resp);
            resp->status = 200;
            rc = 0;
            goto out;
        }
        CloseSocket(d);
        d = -1;
        /* not a file: perhaps a directory, which is shown with a slash */
        if (ftp_cmd(&c, "CWD", path) == 250) {
            Url v = *u;
            if (strlen(v.path) + 2 < sizeof(v.path))
                strcat(v.path, "/");
            url_format(&v, where, sizeof(where));
            n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 301 Moved\r\nLocation: %s\r\n\r\n", where);
            if (recv_start(&r) == 0 && n < (int)sizeof(hdr)) {
                memcpy(r.buf, hdr, (size_t)n + 1);
                r.len = r.body_at = n;
                recv_finish(&r, resp);
                resp->status = 301;
                rc = 0;
            }
            goto out;
        }
        snprintf(err, (size_t)errlen, "There is no file %s on %s.", path, u->host);
        goto out;
    }

    /* a directory: its listing as a page */
    if (ftp_cmd(&c, "CWD", path) != 250) {
        snprintf(err, (size_t)errlen, "There is no directory %s on %s.", path, u->host);
        goto out;
    }
    if ((d = ftp_data(&c, addr, err, errlen)) < 0)
        goto out;
    code = ftp_cmd(&c, "LIST", NULL);
    if (code != 150 && code != 125) {
        snprintf(err, (size_t)errlen, "The FTP server wouldn't list %s: %s", path, c.text);
        goto out;
    }
    if (recv_start(&r) != 0) {
        snprintf(err, (size_t)errlen, "Out of memory.");
        goto out;
    }
    r.body_at = 1;                       /* the listing alone: no headers */
    r.buf[0] = '\n';
    r.len = 1;
    rc = receive(d, &r, u, err, errlen, progress, userdata);
    CloseSocket(d);
    d = -1;
    if (rc != 0)
        goto out;
    ftp_reply(&c);
    {
        long hl;
        char *page = ftp_listing_html(r.buf + 1, r.len - 1, u->host, path, &hl);
        free(r.buf);
        r.buf = NULL;
        if (!page) {
            snprintf(err, (size_t)errlen, "Out of memory.");
            rc = -1;
            goto out;
        }
        n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n");
        if (recv_start(&r) != 0 || !(r.buf = realloc(r.buf, (size_t)(n + hl + 1)))) {
            free(page);
            snprintf(err, (size_t)errlen, "Out of memory.");
            rc = -1;
            goto out;
        }
        memcpy(r.buf, hdr, (size_t)n);
        memcpy(r.buf + n, page, (size_t)hl + 1);
        free(page);
        r.body_at = n;
        r.len = n + hl;
        recv_finish(&r, resp);
        resp->status = 200;
        rc = 0;
    }

out:
    if (d >= 0)
        CloseSocket(d);
    if (c.s >= 0) {
        if (rc == 0)
            send_all(c.s, "QUIT\r\n", 6);
        CloseSocket(c.s);
    }
    free(r.buf);
    return rc;
}

/* Hand 'page' (an HTML page) back as a 200 reply. Frees it. */
static int html_reply(char *page, long hl, HttpResponse *resp, char *err, int errlen)
{
    static const char hdr[] = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n";
    long n = (long)sizeof(hdr) - 1;
    Recv r;
    if (!page || recv_start(&r) != 0) {
        free(page);
        snprintf(err, (size_t)errlen, "Out of memory.");
        return -1;
    }
    if (n + hl + 1 > r.cap) {
        char *nb = realloc(r.buf, (size_t)(n + hl + 1));
        if (!nb) {
            free(page);
            free(r.buf);
            snprintf(err, (size_t)errlen, "Out of memory.");
            return -1;
        }
        r.buf = nb;
    }
    memcpy(r.buf, hdr, (size_t)n);
    memcpy(r.buf + n, page, (size_t)hl + 1);
    free(page);
    r.body_at = n;
    r.len = n + hl;
    recv_finish(&r, resp);
    resp->status = 200;
    return 0;
}

/* gopher://: send the selector, read until the server closes. Menus and
   searches become pages; other items come back with a made-up header so
   they are shown or saved like anything else. */
static int gopher_fetch(const Url *u, HttpResponse *resp, char *err, int errlen,
                        HttpProgressFn progress, void *userdata)
{
    static char sel[URL_PATH_MAX], hdr[300], where[URL_PATH_MAX + URL_HOST_MAX + 40];
    struct in_addr addr;
    Recv r;
    long s, hl = 0;
    int type, rc = -1, n;

    memset(resp, 0, sizeof(*resp));
    memset(&r, 0, sizeof(r));
    type = gopher_request(u->path, sel, sizeof(sel) - 2);
    if (!type) {
        snprintf(err, (size_t)errlen, "That gopher address is too long.");
        return -1;
    }
    if (type == '7' && !strchr(sel, '\t')) {
        /* a search: first ask what to look for */
        char *page;
        url_format(u, where, sizeof(where));
        hl = 0;
        page = gopher_search_html(where, &hl);
        return html_reply(page, hl, resp, err, errlen);
    }
    if (type == '8' || type == 'T' || type == '2' || type == '3') {
        snprintf(err, (size_t)errlen, "Walkabout can't open that kind of gopher item.");
        return -1;
    }
    s = tcp_connect(u->host, u->port, &addr, 0, err, errlen);
    if (s < 0)
        return -1;
    strcat(sel, "\r\n");
    if (send_all(s, sel, (long)strlen(sel)) != 0) {
        snprintf(err, (size_t)errlen, "The connection to %s was lost.", u->host);
        goto out;
    }
    sel[strlen(sel) - 2] = '\0';
    if (recv_start(&r) != 0) {
        snprintf(err, (size_t)errlen, "Out of memory.");
        goto out;
    }

    if (type == '1' || type == '7') {
        r.body_at = 1;                   /* the menu alone: no headers */
        r.buf[0] = '\n';
        r.len = 1;
        rc = receive(s, &r, u, err, errlen, progress, userdata);
        if (rc != 0)
            goto out;
        {
            char *page = gopher_menu_html(r.buf + 1, r.len - 1, u->host, u->port, sel, &hl);
            rc = html_reply(page, hl, resp, err, errlen);
        }
        goto out;
    }

    n = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: %s\r\n\r\n", gopher_type(type, sel));
    memcpy(r.buf, hdr, (size_t)n + 1);
    r.len = r.body_at = n;
    if ((rc = headers_ready(&r, u)) != 0) {
        if (rc > 0)
            snprintf(err, (size_t)errlen, "Stopped.");
        else
            snprintf(err, (size_t)errlen, "The file couldn't be written. Is the disk full?");
        goto out;
    }
    rc = receive(s, &r, u, err, errlen, progress, userdata);
    if (rc != 0)
        goto out;
    recv_finish(&r, resp);
    resp->status = 200;
    if (type == '0' && !resp->streamed)
        resp->body_len = gopher_text_end(resp->body, resp->body_len);

out:
    CloseSocket(s);
    free(r.buf);
    return rc;
}

void http_set_sink(HttpSink *s)
{
    sink = s;
    if (s)
        s->written = 0;
}

void http_set_post(const char *body, long len)
{
    post_body = body;
    post_len = body ? len : 0;
}

void http_set_range(long first_bytes)
{
    range_len = first_bytes > 0 ? first_bytes : 0;
}

void http_set_validators(const char *last_modified, const char *etag)
{
    snprintf(valid_lm, sizeof(valid_lm), "%s", last_modified ? last_modified : "");
    snprintf(valid_etag, sizeof(valid_etag), "%s", etag ? etag : "");
}

static int http_get_inner(const char *url, HttpResponse *resp,
             char *final_url, int final_len,
             char *err, int errlen,
             HttpProgressFn progress, void *userdata);

/* A file: address's path as an AmigaDOS one: "/Work:Docs/../a" becomes
   "Work:Docs//a" (a slash after a name means its parent), %xx decoded. */
static void amiga_path(const char *path, char *out, int outlen)
{
    int o = 0;
    if (*path == '/')
        path++;
    while (*path && o < outlen - 1) {
        if (strncmp(path, "../", 3) == 0) {
            out[o++] = '/';
            path += 3;
        } else if (strncmp(path, "./", 2) == 0) {
            path += 2;
        } else if (*path == '%' && isxdigit((unsigned char)path[1]) && isxdigit((unsigned char)path[2])) {
            char h[3] = { path[1], path[2], 0 };
            out[o++] = (char)strtol(h, NULL, 16);
            path += 3;
        } else if (*path == '?') {
            break;
        } else {
            out[o++] = *path++;
        }
    }
    out[o] = '\0';
}

/* A file on this Amiga, as a reply: the file with a type guessed from its
   name, or a drawer as a page of links. */
static int file_fetch(const Url *u, HttpResponse *resp, char *err, int errlen)
{
    static char path[URL_PATH_MAX];
    struct FileInfoBlock *fib;
    BPTR lock;
    Recv r;
    char hdr[200];
    long hl;

    amiga_path(u->path, path, sizeof(path));
    if (!(lock = Lock((CONST_STRPTR)path, ACCESS_READ))) {
        snprintf(err, (size_t)errlen, "There is no file or drawer called %s.", path);
        return -1;
    }
    if (!(fib = AllocDosObject(DOS_FIB, NULL)) || !Examine(lock, fib)) {
        if (fib)
            FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
        snprintf(err, (size_t)errlen, "%s couldn't be read.", path);
        return -1;
    }
    if (fib->fib_DirEntryType > 0) {
        /* a drawer: its contents as links */
        long cap = 4096, n = 0;
        char *page = malloc((size_t)cap);
        int slash = path[0] && path[strlen(path) - 1] != ':' && path[strlen(path) - 1] != '/';
        if (page)
            n = snprintf(page, (size_t)cap, "<html><head><title>%s</title></head><body><h2>%s</h2>"
                         "<p><a href=\"%s\">Parent drawer</a></p><pre>", path, path, slash ? "../" : "/");
        while (page && ExNext(lock, fib)) {
            const char *nm = (const char *)fib->fib_FileName;
            int dir = fib->fib_DirEntryType > 0;
            if (n + 600 > cap) {
                char *np = realloc(page, (size_t)cap * 2);
                if (!np) {
                    free(page);
                    page = NULL;
                    break;
                }
                page = np;
                cap *= 2;
            }
            n += snprintf(page + n, (size_t)(cap - n), "%s <a href=\"%s%s%s\">%s%s</a>\n",
                          dir ? "[DIR]" : "     ", slash ? "" : "", nm, dir ? "/" : "", nm, dir ? "/" : "");
        }
        FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
        if (page)
            n += snprintf(page + n, (size_t)(cap - n), "</pre></body></html>");
        return html_reply(page, n, resp, err, errlen);
    }
    FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    {
        BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
        long size, got;
        if (!fh) {
            snprintf(err, (size_t)errlen, "%s couldn't be opened.", path);
            return -1;
        }
        Seek(fh, 0, OFFSET_END);
        size = Seek(fh, 0, OFFSET_BEGINNING);
        hl = snprintf(hdr, sizeof(hdr), "HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\n\r\n",
                      ftp_guess_type(path), size);
        if (size < 0 || size > MAX_RESPONSE || recv_start(&r) != 0) {
            Close(fh);
            snprintf(err, (size_t)errlen, "%s is too big to open.", path);
            return -1;
        }
        if (hl + size + 1 > r.cap) {
            char *nb = realloc(r.buf, (size_t)(hl + size + 1));
            if (!nb) {
                Close(fh);
                free(r.buf);
                snprintf(err, (size_t)errlen, "Out of memory.");
                return -1;
            }
            r.buf = nb;
            r.cap = hl + size;
        }
        memcpy(r.buf, hdr, (size_t)hl);
        got = size > 0 ? Read(fh, r.buf + hl, size) : 0;
        Close(fh);
        if (got < 0)
            got = 0;
        r.body_at = hl;
        r.len = hl + got;
        recv_finish(&r, resp);
        resp->status = 200;
        return 0;
    }
}

int http_get(const char *url, HttpResponse *resp,
             char *final_url, int final_len,
             char *err, int errlen,
             HttpProgressFn progress, void *userdata)
{
    int rc = http_get_inner(url, resp, final_url, final_len, err, errlen, progress, userdata);
    valid_lm[0] = valid_etag[0] = '\0';     /* for one fetch only */
    range_len = 0;
    post_body = NULL;
    post_len = 0;
    sink = NULL;
    return rc;
}

static int http_get_inner(const char *url, HttpResponse *resp,
             char *final_url, int final_len,
             char *err, int errlen,
             HttpProgressFn progress, void *userdata)
{
    static Url u, next;
    static char loc[URL_PATH_MAX];
    int redirects, rc;

    if (url_parse(url, &u) != 0) {
        snprintf(err, (size_t)errlen, "\"%s\" is not a valid address.", url);
        return -1;
    }

    if (strcmp(u.scheme, "file") == 0) {
        url_format(&u, final_url, final_len);
        return file_fetch(&u, resp, err, errlen);
    }

    for (redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
        const char *ph;
        int pp;
        if (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "ftp") != 0 && strcmp(u.scheme, "gopher") != 0 &&
            strcmp(u.scheme, "https") != 0) {
            url_format(&u, final_url, final_len);
            snprintf(err, (size_t)errlen, "Walkabout can't open %s:// addresses.", u.scheme);
            return -1;
        }

        if (strcmp(u.scheme, "ftp") == 0 && !proxy_for(&u, &ph, &pp))
            rc = ftp_fetch(&u, resp, err, errlen, progress, userdata);
        else if (strcmp(u.scheme, "gopher") == 0)
            rc = gopher_fetch(&u, resp, err, errlen, progress, userdata);
        else
            rc = fetch_once(&u, resp, err, errlen, progress, userdata);
        if (rc != 0)
            return rc;

        switch (resp->status) {
        case 301: case 302: case 303: case 307: case 308:
            if (http_header(resp, "Location", loc, sizeof(loc)) == 0 && url_resolve(&u, loc, &next) == 0) {
                if (resp->status <= 303) {
                    post_body = NULL;       /* the form's reply page: fetch it */
                    post_len = 0;
                }
                http_free(resp);
                u = next;
                continue;
            }
            break;
        }
        url_format(&u, final_url, final_len);
        return 0;
    }

    http_free(resp);
    snprintf(err, (size_t)errlen, "Too many redirects.");
    return -1;
}
