#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prefs.h"

void prefs_defaults(Prefs *p)
{
    memset(p, 0, sizeof(*p));
    p->toolbar = TB_PICTURES;
    p->start = START_HOME;
    strcpy(p->home, "about:home");
    p->underline_links = 1;
    strcpy(p->font, "helvetica");
    p->font_size = 13;
    strcpy(p->fixed_font, "courier");
    p->fixed_size = 13;
    p->text_color = 0x000000;
    p->bg_color = 0xFFFFFF;
    p->link_color = 0x0000EE;
    p->followed_color = 0x551A8B;
    p->always_my_colors = 0;
    p->auto_images = 1;
    p->animate = 1;
    p->use_css = 1;
    p->http_proxy_port = 8080;
    p->secure_proxy_port = 8080;
    strcpy(p->no_proxy, "localhost, 127.0.0.1");
    p->connections = 4;
    p->nhelpers = helpers_defaults(p->helpers);
    p->mem_cache_kb = 1024;
    p->disk_cache_kb = 5000;
    strcpy(p->cache_dir, "PROGDIR:Cache");
    strcpy(p->download_dir, "RAM:");
    p->verify = VERIFY_ONCE;
    p->cookies = COOKIES_ACCEPT;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int hexval(int c)
{
    c = lower(c);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int prefs_parse_color(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    int i;
    while (*s == ' ')
        s++;
    if (*s == '#')
        s++;
    for (i = 0; i < 6; i++) {
        int h = hexval((unsigned char)s[i]);
        if (h < 0)
            return 0;
        v = v * 16 + (unsigned long)h;
    }
    if (s[6] && s[6] != ' ')
        return 0;
    *out = v;
    return 1;
}

void prefs_format_color(unsigned long c, char out[8])
{
    snprintf(out, 8, "#%06lX", c & 0xFFFFFFUL);
}

/* Table of settings: key, type, where. */
enum { T_INT, T_BOOL, T_STR, T_COLOR, T_ENUM, T_SIZE };   /* T_SIZE: like T_INT, 0 allowed */

typedef struct {
    const char *key;
    int type;
    size_t offset;
    int size;                       /* T_STR: buffer size; T_INT: max value */
    const char *const *names;       /* T_ENUM */
} Field;

static const char *const toolbar_names[] = { "pictures", "text", "both", NULL };
static const char *const start_names[] = { "home", "blank", NULL };
static const char *const verify_names[] = { "once", "every", "never", NULL };
static const char *const cookie_names[] = { "accept", "samesite", "never", NULL };

#define F(key, type, member, size, names) { key, type, offsetof(Prefs, member), size, names }
static const Field fields[] = {
    F("toolbar",           T_ENUM,  toolbar,           0, toolbar_names),
    F("start",             T_ENUM,  start,             0, start_names),
    F("home",              T_STR,   home,              PREFS_URL_MAX, NULL),
    F("underline_links",   T_BOOL,  underline_links,   0, NULL),
    F("font",              T_STR,   font,              PREFS_NAME_MAX, NULL),
    F("font_size",         T_INT,   font_size,         72, NULL),
    F("fixed_font",        T_STR,   fixed_font,        PREFS_NAME_MAX, NULL),
    F("bold_font",         T_STR,   bold_font,         PREFS_NAME_MAX, NULL),
    F("fixed_size",        T_INT,   fixed_size,        72, NULL),
    F("text_color",        T_COLOR, text_color,        0, NULL),
    F("bg_color",          T_COLOR, bg_color,          0, NULL),
    F("link_color",        T_COLOR, link_color,        0, NULL),
    F("followed_color",    T_COLOR, followed_color,    0, NULL),
    F("always_my_colors",  T_BOOL,  always_my_colors,  0, NULL),
    F("auto_images",       T_BOOL,  auto_images,       0, NULL),
    F("animate",           T_BOOL,  animate,           0, NULL),
    F("style_sheets",      T_BOOL,  use_css,           0, NULL),
    F("http_proxy",        T_STR,   http_proxy,        PREFS_HOST_MAX, NULL),
    F("http_proxy_port",   T_INT,   http_proxy_port,   65535, NULL),
    F("secure_proxy",      T_STR,   secure_proxy,      PREFS_HOST_MAX, NULL),
    F("secure_proxy_port", T_INT,   secure_proxy_port, 65535, NULL),
    F("no_proxy",          T_STR,   no_proxy,          PREFS_URL_MAX, NULL),
    F("connections",       T_INT,   connections,       4, NULL),
    F("mem_cache_kb",      T_SIZE,  mem_cache_kb,      65536, NULL),
    F("disk_cache_kb",     T_SIZE,  disk_cache_kb,     1000000, NULL),
    F("cache_dir",         T_STR,   cache_dir,         PREFS_URL_MAX, NULL),
    F("verify",            T_ENUM,  verify,            0, verify_names),
    F("cookies",           T_ENUM,  cookies,           0, cookie_names),
    F("download_dir",      T_STR,   download_dir,      PREFS_URL_MAX, NULL),
    F("mail_program",      T_STR,   mail_program,      PREFS_URL_MAX, NULL),
};
#define NFIELDS (sizeof(fields) / sizeof(fields[0]))

static void set_field(Prefs *p, const Field *f, const char *v)
{
    char *base = (char *)p + f->offset;
    switch (f->type) {
    case T_STR:
        snprintf(base, (size_t)f->size, "%s", v);
        break;
    case T_INT:
    case T_SIZE: {
        char *end;
        long n = strtol(v, &end, 10);
        if (end != v && *end == '\0' && n >= (f->type == T_SIZE ? 0 : 1) && n <= f->size)
            *(int *)base = (int)n;
        break;
    }
    case T_BOOL:
        if (strcmp(v, "1") == 0 || lower(v[0]) == 'y' || lower(v[0]) == 't' || strcmp(v, "on") == 0)
            *(int *)base = 1;
        else if (strcmp(v, "0") == 0 || lower(v[0]) == 'n' || lower(v[0]) == 'f' || strcmp(v, "off") == 0)
            *(int *)base = 0;
        break;
    case T_COLOR: {
        unsigned long c;
        if (prefs_parse_color(v, &c))
            *(unsigned long *)base = c;
        break;
    }
    case T_ENUM: {
        int i;
        for (i = 0; f->names[i]; i++)
            if (strcmp(v, f->names[i]) == 0)
                *(int *)base = i;
        break;
    }
    }
}

void prefs_parse(Prefs *p, const char *text, long len)
{
    long i = 0;
    while (i < len) {
        char line[PREFS_URL_MAX + 64], *eq, *k, *v, *e;
        int n = 0;
        unsigned j;

        while (i < len && text[i] != '\n') {
            if (n < (int)sizeof(line) - 1 && text[i] != '\r')
                line[n++] = text[i];
            i++;
        }
        i++;
        line[n] = '\0';

        k = line;
        while (*k == ' ' || *k == '\t')
            k++;
        if (*k == '#' || *k == ';' || !(eq = strchr(k, '=')))
            continue;
        *eq = '\0';
        v = eq + 1;
        for (e = eq - 1; e >= k && (*e == ' ' || *e == '\t'); e--)
            *e = '\0';
        while (*v == ' ' || *v == '\t')
            v++;
        for (e = v + strlen(v) - 1; e >= v && (*e == ' ' || *e == '\t'); e--)
            *e = '\0';

        if (strcmp(k, "helpers") == 0) {
            p->nhelpers = 0;            /* the list that follows replaces ours */
            continue;
        }
        if (strcmp(k, "helper") == 0) {
            if (p->nhelpers < HELPERS_MAX && helper_parse(v, &p->helpers[p->nhelpers]) == 0)
                p->nhelpers++;
            continue;
        }
        for (j = 0; j < NFIELDS; j++)
            if (strcmp(k, fields[j].key) == 0)
                set_field(p, &fields[j], v);
    }
}

int prefs_format(const Prefs *p, char *out, int outlen)
{
    int n = 0;
    unsigned j;

    if (outlen <= 0)
        return 0;
    out[0] = '\0';
#define ADD(...) do { if (n < outlen) { int w = snprintf(out + n, (size_t)(outlen - n), __VA_ARGS__); \
                      n += w; if (n >= outlen) n = outlen - 1; } } while (0)
    ADD("# Walkabout settings\n");
    for (j = 0; j < NFIELDS; j++) {
        const Field *f = &fields[j];
        const char *base = (const char *)p + f->offset;
        switch (f->type) {
        case T_STR:   ADD("%s=%s\n", f->key, base); break;
        case T_INT:
        case T_SIZE:  ADD("%s=%d\n", f->key, *(const int *)base); break;
        case T_BOOL:  ADD("%s=%s\n", f->key, *(const int *)base ? "yes" : "no"); break;
        case T_ENUM:  ADD("%s=%s\n", f->key, f->names[*(const int *)base]); break;
        case T_COLOR: {
            char c[8];
            prefs_format_color(*(const unsigned long *)base, c);
            ADD("%s=%s\n", f->key, c);
            break;
        }
        }
    }
    ADD("helpers=custom\n");
    for (j = 0; j < (unsigned)p->nhelpers; j++) {
        char h[HELPER_TYPE_MAX + HELPER_EXTS_MAX + HELPER_PROG_MAX + 16];
        helper_format(&p->helpers[j], h, sizeof(h));
        ADD("helper=%s\n", h);
    }
#undef ADD
    return n;
}

int prefs_bypass_proxy(const Prefs *p, const char *host)
{
    const char *s = p->no_proxy;
    size_t hl = strlen(host);

    while (*s) {
        char item[PREFS_HOST_MAX];
        size_t n = 0, il;
        while (*s == ' ' || *s == ',')
            s++;
        while (*s && *s != ',' && *s != ' ' && n < sizeof(item) - 1)
            item[n++] = (char)lower((unsigned char)*s++);
        item[n] = '\0';
        il = n;
        if (!il)
            continue;
        /* "example.com" or ".example.com" matches example.com and www.example.com */
        {
            const char *dom = item[0] == '.' ? item + 1 : item;
            size_t dl = strlen(dom), k;
            int match = 0;
            if (hl == dl || (hl > dl && host[hl - dl - 1] == '.')) {
                match = 1;
                for (k = 0; k < dl; k++)
                    if (lower((unsigned char)host[hl - dl + k]) != dom[k]) {
                        match = 0;
                        break;
                    }
            }
            if (match)
                return 1;
        }
    }
    return 0;
}

int prefs_size_step(int size, int steps)
{
    static const int sizes[] = { 9, 11, 13, 15, 18, 24, 30, 36 };
    const int n = sizeof(sizes) / sizeof(sizes[0]);
    int i, best = 0;
    for (i = 1; i < n; i++)
        if (abs(sizes[i] - size) < abs(sizes[best] - size))
            best = i;
    /* An unusual size: keep it for normal text, step relative to it. */
    if (steps == 0)
        return size;
    i = best + steps;
    if (i < 0)
        i = 0;
    if (i >= n)
        i = n - 1;
    return sizes[i];
}
