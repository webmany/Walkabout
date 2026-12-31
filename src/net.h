#ifndef BB_NET_H
#define BB_NET_H

typedef struct {
    int   status;        /* HTTP status code, e.g. 200 */
    char *headers;       /* NUL-terminated header block (points into data) */
    char *body;          /* points into data; body_len bytes, NUL-terminated */
    long  body_len;
    char *data;          /* the whole allocation; free with http_free() */
    int   streamed;      /* the body went to a sink (body_len is 0) */
} HttpResponse;

/* Somewhere to send a reply's body instead of memory (downloads). */
typedef struct HttpSink HttpSink;
struct HttpSink {
    /* A 2xx reply's headers have arrived from 'url'. Return 1 to send its
       body to write(), 0 to keep it in memory, -1 to stop the transfer
       (http_get then returns 1, as for Stop). */
    int  (*want)(HttpSink *sink, const char *url, const char *headers);
    int  (*write)(HttpSink *sink, const char *data, long len);   /* non-zero: failed */
    long written;
};

/* Called while a page downloads. got = body bytes so far, total = expected
   body size or -1 if unknown. Return non-zero to cancel the download. */
typedef int (*HttpProgressFn)(void *userdata, long got, long total);

/* Fetch url (following up to 5 redirects). On success returns 0, fills resp
   and writes the final address to final_url. On failure returns non-zero and
   writes a readable message to err. */
int  http_get(const char *url, HttpResponse *resp,
              char *final_url, int final_len,
              char *err, int errlen,
              HttpProgressFn progress, void *userdata);

void http_free(HttpResponse *resp);

/* The last page's secure connection, e.g. "TLSv1.3, AES(256)", or "" if it
   wasn't fetched over https:// directly. */
const char *http_security(void);

/* Close the connections kept open for reuse (at exit, before the TCP/IP
   stack and AmiSSL are closed). */
void http_close_idle(void);

/* Log in to host (Basic authentication): from now on until quit, requests
   there send this name and password. NULL user forgets them. */
void http_set_login(const char *host, const char *user, const char *pass);

/* Is a login kept for host? */
int  http_has_login(const char *host);

/* Ask the next http_get only for a newer copy than the one cached (from
   its Last-Modified and ETag headers; either may be NULL). The server then
   replies 304 Not Modified if the cached copy is still good. */
void http_set_validators(const char *last_modified, const char *etag);

/* Make the next http_get a POST of 'body' (application/x-www-form-
   urlencoded). The body is not copied: keep it until http_get returns.
   A 301/302/303 redirect after it is followed with a GET, as browsers do. */
void http_set_post(const char *body, long len);

/* For the next http_get only: ask for just the first n bytes (a Range
   request, without compression). The reply is 206 with those bytes, or
   200 with the whole thing from a server that ignores ranges. */
void http_set_range(long n);

/* The Content-Type of the next POST body (NULL: form-urlencoded). */
void http_set_post_type(const char *type);

/* Offer the next http_get's reply to 'sink' (see HttpSink). */
void http_set_sink(HttpSink *sink);

/* ftp:// addresses are fetched by http_get too: anonymously unless the
   address has user:password@, through the HTTP proxy if one is set.
   Directories come back as an HTML listing (Content-Type text/html), and
   files with a Content-Type guessed from their name. */

/* Proxy settings to use from now on (NULL: none). The pointer is kept. */
struct Prefs;
void http_use_prefs(const struct Prefs *prefs);

/* Cookies: the jar to read and fill (NULL: none) and the policy, one of
   COOKIES_ACCEPT, COOKIES_SAME_SITE (only from the site of the page being
   shown), COOKIES_NEVER (prefs.h). The jar pointer is kept. */
void http_use_cookies(void *jar, int policy);

/* The host of the page the next fetches are for (pictures on it), or NULL
   when fetching a page itself. Used for COOKIES_SAME_SITE. */
void http_set_page_host(const char *host);

/* The time now in seconds since 1970, UTC (the Amiga clock keeps local
   time; main.c gives the offset from the Locale prefs). */
void http_set_gmt_offset(long minutes_east);   /* loc_GMTOffset: -300 for EST */
long http_now(void);

/* Find a header value (case-insensitive name). Copies it into out. */
int  http_header(const HttpResponse *resp, const char *name, char *out, int outlen);

#endif
