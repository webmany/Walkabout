#ifndef BB_URL_H
#define BB_URL_H

#define URL_HOST_MAX 256
#define URL_PATH_MAX 2048

typedef struct {
    char scheme[8];              /* "http", "https", ... (lower case) */
    char host[URL_HOST_MAX];
    unsigned short port;
    char path[URL_PATH_MAX];     /* always starts with '/', includes ?query, no #fragment */
    char user[64], pass[64];     /* from user:password@ (ftp), else "" */
} Url;

/* Parse an address as typed by the user. "example.com" becomes http://example.com/,
   "ftp.example.com" ftp://ftp.example.com/.
   Returns 0 on success. */
int url_parse(const char *in, Url *out);

/* Resolve a (possibly relative) reference such as a Location header or a link
   against base. Returns 0 on success. */
int url_resolve(const Url *base, const char *ref, Url *out);

/* Write the URL back out as text. */
void url_format(const Url *u, char *buf, int buflen);

#endif
