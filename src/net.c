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
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>

#include "net.h"
#include "url.h"
#include "prefs.h"
#include "cookies.h"

#define USER_AGENT     "Walkabout/0.6 (AmigaOS 3.2; 68k)"
#define MAX_REDIRECTS  5
#define MAX_RESPONSE   (16L * 1024 * 1024)
#define RECV_CHUNK     8192

extern struct Library *SocketBase;     /* opened in main.c */


/* If-Modified-Since / If-None-Match for the next http_get. */
static char valid_lm[64], valid_etag[128];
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

void http_use_prefs(const struct Prefs *prefs)
{
    net_prefs = prefs;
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
    if (strcmp(u->scheme, "http") == 0 && p->http_proxy[0]) {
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

static const char *post_headers(long len)
{
    static char h[96];
    snprintf(h, sizeof(h), "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %ld\r\n", len);
    return h;
}

static int send_all(long s, const char *buf, long len)
{
    while (len > 0) {
        long n = send(s, (APTR)buf, len, 0);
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

static int fetch_once(const Url *u, HttpResponse *resp, char *err, int errlen,
                      HttpProgressFn progress, void *userdata)
{
    struct hostent *he;
    struct sockaddr_in sa;
    static char req[2 * URL_PATH_MAX + 2 * URL_HOST_MAX + 512 + COOKIE_SIZE_MAX + 16];
    static char cookie[COOKIE_SIZE_MAX];
    static char host[URL_HOST_MAX + 8];
    static char target[URL_PATH_MAX + URL_HOST_MAX + 32];
    const char *conn_host = u->host, *proxy_host = NULL;
    int conn_port = u->port, proxy_port = 0;
    int via_proxy = proxy_for(u, &proxy_host, &proxy_port);
    char *buf;
    long s, len = 0, cap = 64 * 1024, body_at = -1, total = -1;
    int reqlen;

    memset(resp, 0, sizeof(*resp));

    if (!SocketBase) {
        snprintf(err, (size_t)errlen, "No TCP/IP stack is running (bsdsocket.library not found). Start Roadshow or another stack first.");
        return -1;
    }

    if (via_proxy) {
        conn_host = proxy_host;
        conn_port = proxy_port;
        url_format(u, target, sizeof(target));      /* proxies take the full address */
    } else {
        snprintf(target, sizeof(target), "%s", u->path);
    }

    he = gethostbyname((STRPTR)conn_host);
    if (!he) {
        snprintf(err, (size_t)errlen, via_proxy ? "Can't find the proxy server \"%s\"."
                                                : "Can't find the server \"%s\".", conn_host);
        return -1;
    }

    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        snprintf(err, (size_t)errlen, "Can't create a network socket.");
        return -1;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(conn_port);
    memcpy(&sa.sin_addr, he->h_addr, (size_t)he->h_length);

    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        CloseSocket(s);
        snprintf(err, (size_t)errlen, via_proxy ? "Can't connect to the proxy %s port %u."
                                                : "Can't connect to %s port %u.", conn_host, (unsigned)conn_port);
        return -1;
    }

    if (u->port == (strcmp(u->scheme, "https") == 0 ? 443 : 80))
        snprintf(host, sizeof(host), "%s", u->host);
    else
        snprintf(host, sizeof(host), "%s:%u", u->host, (unsigned)u->port);

    cookie[0] = '\0';
    if (cookies_allowed(u))
        cookies_header(jar, u->host, u->path, strcmp(u->scheme, "https") == 0, http_now(),
                       cookie, sizeof(cookie));

    reqlen = snprintf(req, sizeof(req),
                      "%s %s HTTP/1.0\r\n"
                      "Host: %s\r\n"
                      "User-Agent: " USER_AGENT "\r\n"
                      "Accept: text/html, text/plain;q=0.9, */*;q=0.5\r\n"
                      "Accept-Charset: utf-8, iso-8859-1;q=0.8\r\n"
                      "%s%s%s%s%s%s"
                      "%s%s%s"
                      "%s"
                      "Connection: close\r\n"
                      "\r\n",
                      post_body ? "POST" : "GET", target, host,
                      valid_lm[0] ? "If-Modified-Since: " : "", valid_lm, valid_lm[0] ? "\r\n" : "",
                      valid_etag[0] ? "If-None-Match: " : "", valid_etag, valid_etag[0] ? "\r\n" : "",
                      cookie[0] ? "Cookie: " : "", cookie, cookie[0] ? "\r\n" : "",
                      post_body ? post_headers(post_len) : "");
    if (reqlen >= (int)sizeof(req)) {
        CloseSocket(s);
        snprintf(err, (size_t)errlen, "The address is too long.");
        return -1;
    }

    if (send_all(s, req, reqlen) < 0 || (post_body && post_len && send_all(s, post_body, post_len) < 0)) {
        CloseSocket(s);
        snprintf(err, (size_t)errlen, "The connection to %s was closed while sending.", u->host);
        return -1;
    }

    buf = malloc((size_t)cap + 1);
    if (!buf) {
        CloseSocket(s);
        snprintf(err, (size_t)errlen, "Out of memory.");
        return -1;
    }

    for (;;) {
        long n;
        if (cap - len < RECV_CHUNK) {
            char *nb;
            if (cap >= MAX_RESPONSE) {
                free(buf);
                CloseSocket(s);
                snprintf(err, (size_t)errlen, "The page is too large (over %ld MB).", MAX_RESPONSE / (1024 * 1024));
                return -1;
            }
            cap *= 2;
            nb = realloc(buf, (size_t)cap + 1);
            if (!nb) {
                free(buf);
                CloseSocket(s);
                snprintf(err, (size_t)errlen, "Out of memory.");
                return -1;
            }
            buf = nb;
        }
        n = recv(s, buf + len, RECV_CHUNK, 0);
        if (n < 0) {
            free(buf);
            CloseSocket(s);
            snprintf(err, (size_t)errlen, "The connection to %s failed while loading.", u->host);
            return -1;
        }
        if (n == 0)
            break;
        len += n;

        if (body_at < 0) {
            body_at = find_body(buf, len);
            if (body_at >= 0) {
                char cl[24];
                buf[body_at - 1] = '\0';          /* temporarily end the headers */
                resp->headers = buf;
                if (http_header(resp, "Content-Length", cl, sizeof(cl)) == 0)
                    total = atol(cl);
                buf[body_at - 1] = '\n';
                resp->headers = NULL;
            }
        }

        if (progress && progress(userdata, body_at >= 0 ? len - body_at : 0, total)) {
            free(buf);
            CloseSocket(s);
            snprintf(err, (size_t)errlen, "Stopped.");
            return 1;
        }
        if (total >= 0 && body_at >= 0 && len - body_at >= total)
            break;
    }
    CloseSocket(s);

    if (body_at < 0) {
        free(buf);
        snprintf(err, (size_t)errlen, "%s sent an incomplete reply.", u->host);
        return -1;
    }

    buf[len] = '\0';
    buf[body_at - 1] = '\0';
    resp->data = buf;
    resp->headers = buf;
    resp->body = buf + body_at;
    resp->body_len = len - body_at;
    if (total >= 0 && resp->body_len > total) {
        resp->body_len = total;
        resp->body[total] = '\0';
    }

    if (sscanf(buf, "HTTP/%*d.%*d %d", &resp->status) != 1) {
        http_free(resp);
        snprintf(err, (size_t)errlen, "%s did not send a valid HTTP reply.", u->host);
        return -1;
    }
    if (cookies_allowed(u))
        take_cookies(u, resp->headers);
    return 0;
}

void http_set_post(const char *body, long len)
{
    post_body = body;
    post_len = body ? len : 0;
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

int http_get(const char *url, HttpResponse *resp,
             char *final_url, int final_len,
             char *err, int errlen,
             HttpProgressFn progress, void *userdata)
{
    int rc = http_get_inner(url, resp, final_url, final_len, err, errlen, progress, userdata);
    valid_lm[0] = valid_etag[0] = '\0';     /* for one fetch only */
    post_body = NULL;
    post_len = 0;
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

    for (redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
        const char *ph;
        int pp;
        if (strcmp(u.scheme, "http") != 0 && !(strcmp(u.scheme, "https") == 0 && proxy_for(&u, &ph, &pp))) {
            url_format(&u, final_url, final_len);
            if (strcmp(u.scheme, "https") == 0)
                snprintf(err, (size_t)errlen, "Secure (https://) pages need AmiSSL, which is coming in a later version. "
                         "Until then, a secure proxy (Options > Preferences > Network) can fetch them.");
            else
                snprintf(err, (size_t)errlen, "Walkabout can't open %s:// addresses.", u.scheme);
            return -1;
        }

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
