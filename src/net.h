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

/* Ask the next http_get only for a newer copy than the one cached (from
   its Last-Modified and ETag headers; either may be NULL). The server then
   replies 304 Not Modified if the cached copy is still good. */
void http_set_validators(const char *last_modified, const char *etag);

/* Make the next http_get a POST of 'body' (application/x-www-form-
   urlencoded). The body is not copied: keep it until http_get returns.
   A 301/302/303 redirect after it is followed with a GET, as browsers do. */
void http_set_post(const char *body, long len);

/* Proxy settings to use from now on (NULL: none). The pointer is kept. */
struct Prefs;
void http_use_prefs(const struct Prefs *prefs);

/* Find a header value (case-insensitive name). Copies it into out. */
int  http_header(const HttpResponse *resp, const char *name, char *out, int outlen);

#endif
