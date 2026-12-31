#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "url.h"

static unsigned short default_port(const char *scheme)
{
    if (strcmp(scheme, "https") == 0) return 443;
    if (strcmp(scheme, "gopher") == 0) return 70;
    if (strcmp(scheme, "ftp") == 0) return 21;
    return 80;
}

/* Copy src into the path field, dropping any #fragment and making sure it
   starts with '/'. */
static void set_path(Url *u, const char *src)
{
    int n = 0;
    if (*src != '/')
        u->path[n++] = '/';
    while (*src && *src != '#' && n < URL_PATH_MAX - 1)
        u->path[n++] = *src++;
    u->path[n] = '\0';
}

static int starts_ci(const char *s, const char *prefix)
{
    for (; *prefix; s++, prefix++)
        if (tolower((unsigned char)*s) != *prefix)
            return 0;
    return 1;
}

int url_parse(const char *in, Url *out)
{
    const char *p, *sep;
    int n;

    memset(out, 0, sizeof(*out));

    while (*in && isspace((unsigned char)*in))
        in++;
    if (!*in)
        return -1;

    sep = strstr(in, "://");
    if (sep) {
        if (sep - in >= (int)sizeof(out->scheme) || sep == in)
            return -1;
        for (n = 0; in + n < sep; n++)
            out->scheme[n] = (char)tolower((unsigned char)in[n]);
        p = sep + 3;
    } else {
        strcpy(out->scheme, (tolower((unsigned char)in[0]) == 'f' && tolower((unsigned char)in[1]) == 't' &&
                             tolower((unsigned char)in[2]) == 'p' && in[3] == '.') ? "ftp" :
                            (starts_ci(in, "gopher.") ? "gopher" : "http"));
        p = in;
    }

    /* file:///Volume:Drawer/page.html: a file on this Amiga, no host */
    if (strcmp(out->scheme, "file") == 0) {
        if (starts_ci(p, "localhost/"))
            p += 9;
        out->port = default_port(out->scheme);
        set_path(out, *p ? p : "/");
        return 0;
    }

    /* user:password@ before the host */
    {
        const char *at = p, *end = p + strcspn(p, "/?#");
        while (at < end && *at != '@')
            at++;
        if (at < end) {
            const char *colon = memchr(p, ':', (size_t)(at - p));
            const char *ue = colon ? colon : at;
            if (ue - p >= (int)sizeof(out->user) || (colon && at - colon - 1 >= (int)sizeof(out->pass)))
                return -1;
            memcpy(out->user, p, (size_t)(ue - p));
            if (colon)
                memcpy(out->pass, colon + 1, (size_t)(at - colon - 1));
            p = at + 1;
        }
    }

    n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && !isspace((unsigned char)*p)) {
        if (n >= URL_HOST_MAX - 1)
            return -1;
        out->host[n++] = (char)tolower((unsigned char)*p++);
    }
    out->host[n] = '\0';
    if (n == 0)
        return -1;

    out->port = default_port(out->scheme);
    if (*p == ':') {
        unsigned long port = 0;
        p++;
        if (!isdigit((unsigned char)*p))
            return -1;
        while (isdigit((unsigned char)*p)) {
            port = port * 10 + (unsigned long)(*p++ - '0');
            if (port > 65535)
                return -1;
        }
        if (port == 0)
            return -1;
        out->port = (unsigned short)port;
    }

    set_path(out, *p ? p : "/");
    /* Trim trailing whitespace pasted along with the address. */
    n = (int)strlen(out->path);
    while (n > 1 && isspace((unsigned char)out->path[n - 1]))
        out->path[--n] = '\0';
    return 0;
}

int url_resolve(const Url *base, const char *ref, Url *out)
{
    const char *slash;
    char tmp[URL_PATH_MAX];
    int dirlen;

    while (*ref && isspace((unsigned char)*ref))
        ref++;

    /* Absolute reference: starts with "scheme://" (letters, digits, + - .). */
    {
        const char *p = ref;
        while (isalnum((unsigned char)*p) || *p == '+' || *p == '-' || *p == '.')
            p++;
        if (p > ref && isalpha((unsigned char)*ref) && strncmp(p, "://", 3) == 0)
            return url_parse(ref, out);
    }

    if (ref[0] == '/' && ref[1] == '/') {           /* scheme-relative */
        snprintf(tmp, sizeof(tmp), "%s:%s", base->scheme, ref);
        return url_parse(tmp, out);
    }

    *out = *base;
    if (*ref == '\0' || *ref == '#')
        return 0;

    if (*ref == '/') {
        set_path(out, ref);
        return 0;
    }

    if (*ref == '?') {
        /* Keep the base path, replace the query. */
        const char *q = strchr(base->path, '?');
        dirlen = q ? (int)(q - base->path) : (int)strlen(base->path);
        snprintf(tmp, sizeof(tmp), "%.*s%s", dirlen, base->path, ref);
        set_path(out, tmp);
        return 0;
    }

    /* Relative path: replace everything after the last '/' of the base path
       (ignoring any query part). */
    {
        const char *q = strchr(base->path, '?');
        int len = q ? (int)(q - base->path) : (int)strlen(base->path);
        slash = base->path;
        for (dirlen = 0; dirlen < len; dirlen++)
            if (base->path[dirlen] == '/')
                slash = base->path + dirlen;
        dirlen = (int)(slash - base->path) + 1;
    }
    snprintf(tmp, sizeof(tmp), "%.*s%s", dirlen, base->path, ref);
    set_path(out, tmp);
    return 0;
}

void url_format(const Url *u, char *buf, int buflen)
{
    char who[132];
    who[0] = '\0';
    if (u->user[0])
        snprintf(who, sizeof(who), "%s%s%s@", u->user, u->pass[0] ? ":" : "", u->pass);
    if (u->port == default_port(u->scheme))
        snprintf(buf, (size_t)buflen, "%s://%s%s%s", u->scheme, who, u->host, u->path);
    else
        snprintf(buf, (size_t)buflen, "%s://%s%s:%u%s", u->scheme, who, u->host, (unsigned)u->port, u->path);
}
