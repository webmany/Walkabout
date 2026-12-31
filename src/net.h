#ifndef BB_NET_H
#define BB_NET_H

typedef struct {
    int   status;        /* HTTP status code, e.g. 200 */
    char *headers;       /* NUL-terminated header block (points into data) */
    char *body;          /* points into data; body_len bytes, NUL-terminated */
    long  body_len;
    char *data;          /* the whole allocation; free with http_free() */
} HttpResponse;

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

/* Proxy settings to use from now on (NULL: none). The pointer is kept. */
struct Prefs;
void http_use_prefs(const struct Prefs *prefs);

/* Find a header value (case-insensitive name). Copies it into out. */
int  http_header(const HttpResponse *resp, const char *name, char *out, int outlen);

#endif
