#ifndef BB_COOKIES_H
#define BB_COOKIES_H

/* Cookies, following RFC 6265 closely enough for real sites: Domain,
   Path, Expires, Max-Age and Secure are honoured. Kept in Netscape's
   cookies.txt format, so the file can be read by other tools. Portable
   and tested on the host. Times are seconds since 1 Jan 1970 (UTC). */

typedef struct {
    char *name, *value;
    char *domain;           /* lower case, no leading dot */
    char *path;
    long  expires;          /* 0: for this session only */
    unsigned char host_only;    /* no Domain attribute: this host exactly */
    unsigned char secure;       /* only over https */
} Cookie;

typedef struct {
    Cookie *c;
    int n, cap;
    int changed;            /* something to save */
} CookieJar;

#define COOKIES_MAX       400
#define COOKIES_PER_HOST  50
#define COOKIE_SIZE_MAX   4096

void cookies_init(CookieJar *jar);
void cookies_free(CookieJar *jar);
void cookies_clear(CookieJar *jar);

/* Take one Set-Cookie header value from a reply for host/path. Returns 1
   if a cookie was stored or removed, 0 if it was refused. */
int  cookies_set(CookieJar *jar, const char *host, const char *path, int secure,
                 const char *header, long now);

/* The Cookie header value to send to host/path ("a=1; b=2"), longest
   paths first. Returns its length (0: send none); truncated to outlen-1. */
int  cookies_header(CookieJar *jar, const char *host, const char *path, int secure,
                    long now, char *out, int outlen);

/* Netscape cookies.txt: one cookie a line, tab-separated. Session
   cookies are not written. Parse adds to the jar, skipping expired ones. */
char *cookies_format(const CookieJar *jar, long now, long *len);   /* malloc'd */
void  cookies_parse(CookieJar *jar, const char *text, long len, long now);

/* An HTTP date ("Sun, 06 Nov 1994 08:49:37 GMT", and the older forms) as
   seconds since 1970, or -1. */
long  cookies_parse_date(const char *s);

/* Do two hosts belong to the same site (same last two labels, or three
   when the second-last is short, as in example.co.uk)? */
int   cookies_same_site(const char *a, const char *b);

#endif
