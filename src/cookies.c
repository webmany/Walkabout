/* Cookie jar: storing, matching and saving cookies. See cookies.h. */

#include "cookies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_n(const char *s, int n)
{
    char *d = malloc((size_t)n + 1);
    if (d) {
        memcpy(d, s, (size_t)n);
        d[n] = '\0';
    }
    return d;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int ci_eq_n(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (lower((unsigned char)a[i]) != lower((unsigned char)b[i]))
            return 0;
    return 1;
}

static void free_one(Cookie *c)
{
    free(c->name);
    free(c->value);
    free(c->domain);
    free(c->path);
}

void cookies_init(CookieJar *jar)
{
    memset(jar, 0, sizeof(*jar));
}

void cookies_clear(CookieJar *jar)
{
    int i;
    for (i = 0; i < jar->n; i++)
        free_one(&jar->c[i]);
    if (jar->n)
        jar->changed = 1;
    jar->n = 0;
}

void cookies_free(CookieJar *jar)
{
    cookies_clear(jar);
    free(jar->c);
    cookies_init(jar);
}

static void remove_at(CookieJar *jar, int i)
{
    free_one(&jar->c[i]);
    memmove(&jar->c[i], &jar->c[i + 1], (size_t)(jar->n - i - 1) * sizeof(Cookie));
    jar->n--;
    jar->changed = 1;
}

/* ---- Dates ---- */

static long days_from_civil(long y, int m, int d)
{
    long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

long cookies_parse_date(const char *s)
{
    static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    int day = -1, mon = -1, hh = -1, mm = 0, ss = 0;
    long year = -1, days;
    while (*s) {
        const char *t;
        int n;
        while (*s && !((*s >= '0' && *s <= '9') || (lower((unsigned char)*s) >= 'a' && lower((unsigned char)*s) <= 'z')))
            s++;
        t = s;
        while ((*s >= '0' && *s <= '9') || (lower((unsigned char)*s) >= 'a' && lower((unsigned char)*s) <= 'z') ||
               (*s == ':' && hh < 0))
            s++;
        n = (int)(s - t);
        if (!n)
            break;
        if (memchr(t, ':', (size_t)n)) {
            if (hh < 0 && sscanf(t, "%d:%d:%d", &hh, &mm, &ss) < 2)
                hh = -1;
        } else if (t[0] >= '0' && t[0] <= '9') {
            long v = atol(t);
            if (n <= 2 && day < 0)
                day = (int)v;
            else if (year < 0)
                year = n <= 2 ? (v < 70 ? 2000 + v : 1900 + v) : v;
        } else if (n >= 3 && mon < 0) {
            int k;
            for (k = 0; k < 12; k++)
                if (ci_eq_n(t, months + k * 3, 3))
                    mon = k + 1;
        }
    }
    if (day < 1 || day > 31 || mon < 1 || year < 1601 || hh < 0 || hh > 23 || mm > 59 || ss > 60)
        return -1;
    days = days_from_civil(year, mon, day);
    if (days < 0)
        return 0;                              /* before 1970: long gone */
    if (days > 24000L)
        days = 24000L;                         /* keep it in a 32-bit long */
    return days * 86400L + hh * 3600L + mm * 60L + ss;
}

/* ---- Matching ---- */

static int domain_match(const char *host, const char *domain)
{
    size_t hl = strlen(host), dl = strlen(domain);
    if (hl == dl)
        return strcmp(host, domain) == 0;
    return hl > dl && host[hl - dl - 1] == '.' && strcmp(host + hl - dl, domain) == 0 &&
           !(host[0] >= '0' && host[0] <= '9' && strspn(host, "0123456789.") == hl);   /* not an IP */
}

static int path_match(const char *req, const char *cpath)
{
    size_t cl = strlen(cpath);
    if (strncmp(req, cpath, cl) != 0)
        return 0;
    return cpath[cl - 1] == '/' || req[cl] == '/' || req[cl] == '\0' || req[cl] == '?';
}

static void default_path(const char *path, char *out, int outlen)
{
    const char *q = strchr(path, '?'), *slash = NULL, *p;
    if (path[0] != '/') {
        snprintf(out, (size_t)outlen, "/");
        return;
    }
    for (p = path; *p && (!q || p < q); p++)
        if (*p == '/')
            slash = p;
    if (!slash || slash == path)
        snprintf(out, (size_t)outlen, "/");
    else
        snprintf(out, (size_t)outlen, "%.*s", (int)(slash - path), path);
}

/* The part of a host name that names the site: the last two labels, or
   three where the last is a country code and the one before is short, as
   in example.co.uk. An IP address is its own site. */
static const char *site_of(const char *h)
{
    const char *e = h + strlen(h), *p = e, *labels[4];
    int n = 0;
    if (strspn(h, "0123456789.") == strlen(h))
        return h;
    while (p > h && n < 4) {
        p--;
        if (*p == '.')
            labels[n++] = p + 1;
    }
    if (n < 2)
        return h;                       /* two labels or fewer: all of it */
    if (e - labels[0] == 2 && labels[0] - labels[1] - 1 <= 3)
        return n >= 3 ? labels[2] : h;
    return labels[1];
}

int cookies_same_site(const char *a, const char *b)
{
    const char *sa = site_of(a), *sb = site_of(b);
    size_t la = strlen(sa);
    return la == strlen(sb) && ci_eq_n(sa, sb, (int)la);
}

/* ---- Storing ---- */

static void trim(const char **s, const char **e)
{
    while (*s < *e && (**s == ' ' || **s == '\t'))
        (*s)++;
    while (*e > *s && ((*e)[-1] == ' ' || (*e)[-1] == '\t'))
        (*e)--;
}

int cookies_set(CookieJar *jar, const char *host, const char *path, int secure,
                const char *header, long now)
{
    const char *s = header, *semi, *eq, *ns, *ne, *vs, *ve;
    char lhost[256], domain[256], cpath[512];
    long expires = 0;
    int has_maxage = 0, is_secure = 0, host_only = 1, i, k, same_host = 0;
    Cookie c;

    if (strlen(header) > COOKIE_SIZE_MAX)
        return 0;
    for (k = 0; host[k] && k < (int)sizeof(lhost) - 1; k++)
        lhost[k] = (char)lower((unsigned char)host[k]);
    lhost[k] = '\0';
    snprintf(domain, sizeof(domain), "%s", lhost);
    default_path(path, cpath, sizeof(cpath));

    /* name=value */
    semi = strchr(s, ';');
    if (!semi)
        semi = s + strlen(s);
    eq = memchr(s, '=', (size_t)(semi - s));
    if (!eq)
        return 0;
    ns = s;
    ne = eq;
    vs = eq + 1;
    ve = semi;
    trim(&ns, &ne);
    trim(&vs, &ve);
    if (ne == ns)
        return 0;

    /* attributes */
    while (*semi) {
        const char *as = semi + 1, *ae, *av = NULL, *avs, *ave;
        int an;
        semi = strchr(as, ';');
        if (!semi)
            semi = as + strlen(as);
        ae = memchr(as, '=', (size_t)(semi - as));
        if (ae) {
            av = ae + 1;
        } else {
            ae = semi;
        }
        trim(&as, &ae);
        an = (int)(ae - as);
        avs = av ? av : semi;
        ave = semi;
        trim(&avs, &ave);
        if (an == 7 && ci_eq_n(as, "expires", 7) && !has_maxage) {
            char d[64];
            long t;
            snprintf(d, sizeof(d), "%.*s", (int)(ave - avs), avs);
            t = cookies_parse_date(d);
            if (t >= 0)
                expires = t > 0 ? t : 1;
        } else if (an == 7 && ci_eq_n(as, "max-age", 7) && ave > avs) {
            long v = atol(avs);
            has_maxage = 1;
            expires = v <= 0 ? 1 : (v > 0x7fffffffL - now ? 0x7fffffffL : now + v);
        } else if (an == 6 && ci_eq_n(as, "domain", 6) && ave > avs) {
            if (*avs == '.')
                avs++;
            snprintf(domain, sizeof(domain), "%.*s", (int)(ave - avs), avs);
            for (k = 0; domain[k]; k++)
                domain[k] = (char)lower((unsigned char)domain[k]);
            if (strcmp(domain, lhost) != 0) {
                if (!domain_match(lhost, domain) || !strchr(domain, '.'))
                    return 0;              /* not ours to set, or a whole top-level domain */
            }
            host_only = 0;
        } else if (an == 4 && ci_eq_n(as, "path", 4) && ave > avs && *avs == '/') {
            snprintf(cpath, sizeof(cpath), "%.*s", (int)(ave - avs), avs);
        } else if (an == 6 && ci_eq_n(as, "secure", 6)) {
            is_secure = 1;
        }
    }
    if (is_secure && !secure)
        return 0;

    /* replace one with the same name, domain and path */
    for (i = 0; i < jar->n; i++) {
        Cookie *o = &jar->c[i];
        if (strcmp(o->domain, domain) == 0 && strcmp(o->path, cpath) == 0 &&
            (int)strlen(o->name) == (int)(ne - ns) && memcmp(o->name, ns, (size_t)(ne - ns)) == 0) {
            remove_at(jar, i);
            break;
        }
    }
    if (expires != 0 && expires <= now)
        return 1;                          /* a deletion */

    /* room: drop the oldest of this host, or of all */
    for (i = 0; i < jar->n; i++)
        if (strcmp(jar->c[i].domain, domain) == 0)
            same_host++;
    if (same_host >= COOKIES_PER_HOST) {
        for (i = 0; i < jar->n; i++)
            if (strcmp(jar->c[i].domain, domain) == 0) {
                remove_at(jar, i);
                break;
            }
    } else if (jar->n >= COOKIES_MAX) {
        remove_at(jar, 0);
    }
    if (jar->n == jar->cap) {
        int cap = jar->cap ? jar->cap * 2 : 32;
        Cookie *nc = realloc(jar->c, (size_t)cap * sizeof(Cookie));
        if (!nc)
            return 0;
        jar->c = nc;
        jar->cap = cap;
    }
    c.name = dup_n(ns, (int)(ne - ns));
    c.value = dup_n(vs, (int)(ve - vs));
    c.domain = dup_n(domain, (int)strlen(domain));
    c.path = dup_n(cpath, (int)strlen(cpath));
    c.expires = expires;
    c.host_only = (unsigned char)host_only;
    c.secure = (unsigned char)is_secure;
    if (!c.name || !c.value || !c.domain || !c.path) {
        free_one(&c);
        return 0;
    }
    jar->c[jar->n++] = c;
    if (expires)
        jar->changed = 1;
    return 1;
}

int cookies_header(CookieJar *jar, const char *host, const char *path, int secure,
                   long now, char *out, int outlen)
{
    char lhost[256];
    int i, k, len = 0, done;
    size_t best_len;
    unsigned char *used;

    out[0] = '\0';
    if (!jar->n || outlen < 2)
        return 0;
    for (k = 0; host[k] && k < (int)sizeof(lhost) - 1; k++)
        lhost[k] = (char)lower((unsigned char)host[k]);
    lhost[k] = '\0';

    for (i = 0; i < jar->n; i++)
        if (jar->c[i].expires && jar->c[i].expires <= now)
            remove_at(jar, i--);

    used = calloc((size_t)jar->n, 1);
    if (!used)
        return 0;
    /* longest path first, then oldest first */
    for (done = 0; !done;) {
        int best = -1;
        best_len = 0;
        for (i = 0; i < jar->n; i++) {
            Cookie *c = &jar->c[i];
            size_t pl;
            if (used[i])
                continue;
            if (c->host_only ? strcmp(c->domain, lhost) != 0 : !domain_match(lhost, c->domain)) {
                used[i] = 1;
                continue;
            }
            if (!path_match(path, c->path) || (c->secure && !secure)) {
                used[i] = 1;
                continue;
            }
            pl = strlen(c->path);
            if (best < 0 || pl > best_len) {
                best = i;
                best_len = pl;
            }
        }
        if (best < 0) {
            done = 1;
        } else {
            Cookie *c = &jar->c[best];
            int need = (int)(strlen(c->name) + strlen(c->value) + 1 + (len ? 2 : 0));
            used[best] = 1;
            if (len + need < outlen)
                len += snprintf(out + len, (size_t)(outlen - len), "%s%s=%s", len ? "; " : "", c->name, c->value);
        }
    }
    free(used);
    return len;
}

/* ---- cookies.txt ---- */

char *cookies_format(const CookieJar *jar, long now, long *len)
{
    static const char head[] = "# Netscape HTTP Cookie File\n# Written by Walkabout. Edit at your own risk.\n\n";
    size_t cap = sizeof(head) + 1;
    char *out, *p;
    int i;
    for (i = 0; i < jar->n; i++)
        cap += strlen(jar->c[i].domain) + strlen(jar->c[i].path) + strlen(jar->c[i].name) +
               strlen(jar->c[i].value) + 40;
    out = malloc(cap);
    if (!out)
        return NULL;
    p = out + snprintf(out, cap, "%s", head);
    for (i = 0; i < jar->n; i++) {
        const Cookie *c = &jar->c[i];
        if (!c->expires || c->expires <= now)
            continue;
        p += snprintf(p, cap - (size_t)(p - out), "%s%s\t%s\t%s\t%s\t%ld\t%s\t%s\n",
                      c->host_only ? "" : ".", c->domain, c->host_only ? "FALSE" : "TRUE", c->path,
                      c->secure ? "TRUE" : "FALSE", c->expires, c->name, c->value);
    }
    *len = (long)(p - out);
    return out;
}

void cookies_parse(CookieJar *jar, const char *text, long len, long now)
{
    const char *end = text + len, *line = text;
    while (line < end) {
        const char *eol = memchr(line, '\n', (size_t)(end - line)), *f[7], *p;
        int nf = 0;
        if (!eol)
            eol = end;
        if (line < eol && *line != '#') {
            f[nf++] = line;
            for (p = line; p < eol && nf < 7; p++)
                if (*p == '\t')
                    f[nf++] = p + 1;
            if (nf == 7 && jar->n < COOKIES_MAX) {
                const char *ve = eol;
                long exp = atol(f[4]);
                if (ve > f[6] && ve[-1] == '\r')
                    ve--;
                if (exp > now && f[1] - f[0] > 1) {
                    Cookie c;
                    const char *ds = f[0];
                    int host_only = *ds != '.';
                    if (!host_only)
                        ds++;
                    if (jar->n == jar->cap) {
                        int cap = jar->cap ? jar->cap * 2 : 32;
                        Cookie *nc = realloc(jar->c, (size_t)cap * sizeof(Cookie));
                        if (!nc)
                            return;
                        jar->c = nc;
                        jar->cap = cap;
                    }
                    c.domain = dup_n(ds, (int)(f[1] - 1 - ds));
                    c.path = dup_n(f[2], (int)(f[3] - 1 - f[2]));
                    c.name = dup_n(f[5], (int)(f[6] - 1 - f[5]));
                    c.value = dup_n(f[6], (int)(ve - f[6]));
                    c.secure = (unsigned char)(f[3][0] == 'T');
                    c.host_only = (unsigned char)host_only;
                    c.expires = exp;
                    if (c.domain && c.path && c.name && c.value && c.path[0] == '/') {
                        int k;
                        for (k = 0; c.domain[k]; k++)
                            c.domain[k] = (char)lower((unsigned char)c.domain[k]);
                        jar->c[jar->n++] = c;
                    } else {
                        free_one(&c);
                    }
                }
            }
        }
        line = eol + 1;
    }
}
