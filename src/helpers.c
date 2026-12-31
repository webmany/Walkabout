/* Helpers. See helpers.h. */

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "helpers.h"

static const char *const action_names[] = { "builtin", "save", "open" };

int helpers_defaults(Helper *h)
{
    static const char *const defs[] = {
        "audio/x-mod;mod med;save;",   /* tracker modules: set your player here */
        "audio/*;8svx wav aiff;open;SYS:Utilities/MultiView %s",
        "text/x-amigaguide;guide;open;SYS:Utilities/MultiView %s",
        "application/x-lha;lha lzh lzx;save;",
        "application/pdf;pdf;save;",
    };
    int i, n = 0;
    for (i = 0; i < (int)(sizeof(defs) / sizeof(defs[0])); i++)
        if (helper_parse(defs[i], &h[n]) == 0)
            n++;
    return n;
}

/* Copy s[0..n) trimmed into out; -1 if it doesn't fit. */
static int field(const char *s, long n, char *out, int outlen)
{
    while (n > 0 && (*s == ' ' || *s == '\t')) {
        s++;
        n--;
    }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
        n--;
    if (n >= outlen)
        return -1;
    memcpy(out, s, (size_t)n);
    out[n] = '\0';
    return 0;
}

int helper_parse(const char *s, Helper *h)
{
    const char *f[4];
    long fl[4];
    char act[16];
    int i;

    memset(h, 0, sizeof(*h));
    for (i = 0; i < 3; i++) {
        const char *e = strchr(s, ';');
        if (!e)
            return -1;
        f[i] = s;
        fl[i] = (long)(e - s);
        s = e + 1;
    }
    f[3] = s;                           /* the program may hold ';' */
    fl[3] = (long)strlen(s);
    if (field(f[0], fl[0], h->type, sizeof(h->type)) || field(f[1], fl[1], h->exts, sizeof(h->exts)) ||
        field(f[2], fl[2], act, sizeof(act)) || field(f[3], fl[3], h->program, sizeof(h->program)))
        return -1;
    for (i = 0; h->type[i]; i++)
        h->type[i] = (char)tolower((unsigned char)h->type[i]);
    for (i = 0; h->exts[i]; i++) {
        h->exts[i] = (char)tolower((unsigned char)h->exts[i]);
        if (h->exts[i] == ',' || h->exts[i] == '.')
            h->exts[i] = ' ';
    }
    if (!h->type[0] && !h->exts[0])
        return -1;
    for (i = 0; i < 3; i++)
        if (strcmp(act, action_names[i]) == 0)
            break;
    if (i == 3)
        return -1;
    h->action = i;
    if (h->action == HELP_OPEN && !h->program[0])
        return -1;
    return 0;
}

void helper_format(const Helper *h, char *out, int outlen)
{
    int a = h->action >= 0 && h->action <= 2 ? h->action : 0;
    snprintf(out, (size_t)outlen, "%s;%s;%s;%s", h->type, h->exts, action_names[a], h->program);
}

/* Is ext (lower case) one of the words of list? */
static int has_ext(const char *list, const char *ext)
{
    size_t n = strlen(ext);
    const char *p = list;
    while (*p) {
        size_t w;
        while (*p == ' ')
            p++;
        w = strcspn(p, " ");
        if (w && w == n && strncmp(p, ext, n) == 0)
            return 1;
        p += w;
    }
    return 0;
}

int helper_match(const Helper *h, int n, const char *type, const char *name)
{
    char t[HELPER_TYPE_MAX], ext[16];
    const char *dot = name ? strrchr(name, '.') : NULL;
    int i, k;

    ext[0] = '\0';
    if (dot && dot[1] && strlen(dot + 1) < sizeof(ext) && !strpbrk(dot + 1, "/:")) {
        for (k = 0; dot[1 + k]; k++)
            ext[k] = (char)tolower((unsigned char)dot[1 + k]);
        ext[k] = '\0';
    }
    for (k = 0; type && type[k] && type[k] != ';' && type[k] != ' ' && k < (int)sizeof(t) - 1; k++)
        t[k] = (char)tolower((unsigned char)type[k]);
    t[k] = '\0';

    if (ext[0])
        for (i = 0; i < n; i++)
            if (has_ext(h[i].exts, ext))
                return i;
    if (t[0]) {
        for (i = 0; i < n; i++)
            if (h[i].type[0] && strcmp(h[i].type, t) == 0)
                return i;
        for (i = 0; i < n; i++) {
            size_t L = strlen(h[i].type);
            if (L >= 2 && strcmp(h[i].type + L - 2, "/*") == 0 && strncmp(h[i].type, t, L - 1) == 0)
                return i;
        }
    }
    return -1;
}

int helper_command(const char *program, const char *path, char *out, int outlen)
{
    int n = 0, used = 0;
    const char *p;
    char q[HELPER_PROG_MAX + 520];

    if (strchr(path, '"'))
        return -1;
    snprintf(q, sizeof(q), "\"%s\"", path);
    for (p = program; *p; p++) {
        if (p[0] == '%' && p[1] == 's') {
            int k = (int)strlen(q);
            if (n + k >= outlen)
                return -1;
            memcpy(out + n, q, (size_t)k);
            n += k;
            p++;
            used = 1;
            continue;
        }
        if (n + 1 >= outlen)
            return -1;
        out[n++] = *p;
    }
    if (!used) {
        int k = (int)strlen(q);
        if (n + 1 + k >= outlen)
            return -1;
        out[n++] = ' ';
        memcpy(out + n, q, (size_t)k);
        n += k;
    }
    out[n] = '\0';
    return 0;
}
