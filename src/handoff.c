/* File names for downloads and mail program commands (see handoff.h). */

#include <stdio.h>
#include <string.h>

#include "handoff.h"
#include "ftp.h"

#define NAME_MAX_LEN 100        /* FFS long names go to 107 */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int ci_starts(const char *s, const char *w)
{
    while (*w)
        if (lower((unsigned char)*s++) != *w++)
            return 0;
    return 1;
}

int disposition_is_attachment(const char *d)
{
    if (!d)
        return 0;
    while (*d == ' ')
        d++;
    return ci_starts(d, "attachment");
}

/* filename="x" or filename=x from a Content-Disposition. */
static int disposition_name(const char *d, char *out, int outlen)
{
    const char *p;
    int n = 0;
    if (!d)
        return 0;
    for (p = d; *p; p++)
        if (lower((unsigned char)*p) == 'f' && ci_starts(p, "filename=") &&
            (p == d || p[-1] == ';' || p[-1] == ' '))
            break;
    if (!*p)
        return 0;
    p += 9;
    if (*p == '"') {
        p++;
        while (*p && *p != '"' && n < outlen - 1)
            out[n++] = *p++;
    } else {
        while (*p && *p != ';' && *p != ' ' && n < outlen - 1)
            out[n++] = *p++;
    }
    out[n] = '\0';
    return n > 0;
}

void suggest_filename(const char *url, const char *disposition, char *out, int outlen)
{
    char name[512];
    int i, n;

    if (!disposition_name(disposition, name, sizeof(name))) {
        const char *p = strstr(url, "://"), *last, *end;
        char part[512];
        p = p ? strchr(p + 3, '/') : NULL;
        name[0] = '\0';
        if (p) {
            end = p + strcspn(p, "?#");
            last = end;
            while (last > p && last[-1] != '/')
                last--;
            n = (int)(end - last);
            if (n > (int)sizeof(part) - 1)
                n = (int)sizeof(part) - 1;
            memcpy(part, last, (size_t)n);
            part[n] = '\0';
            ftp_unescape(part, name, sizeof(name));
        }
    }
    /* only the last part of a path a server sent */
    {
        char *s = strrchr(name, '/');
        if (s)
            memmove(name, s + 1, strlen(s));
        s = strrchr(name, '\\');
        if (s)
            memmove(name, s + 1, strlen(s));
    }
    for (i = 0; name[i]; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c == ':' || c == '/' || c == '"' || c == '*' || c == '?' || c == '#' ||
            c == '(' || c == ')' || c == '|' || c == '~' || c == '[' || c == ']' || c == '%' || c == 127)
            name[i] = '_';
    }
    while (name[0] == '.' || name[0] == ' ')
        memmove(name, name + 1, strlen(name));
    if (!name[0])
        snprintf(name, sizeof(name), "index.html");
    n = (int)strlen(name);
    if (n > NAME_MAX_LEN) {
        const char *dot = strrchr(name, '.');
        int ext = dot ? (int)strlen(dot) : 0;
        if (ext > 12)
            ext = 0;
        memmove(name + NAME_MAX_LEN - ext, name + n - ext, (size_t)ext + 1);
        name[NAME_MAX_LEN] = '\0';
    }
    snprintf(out, (size_t)outlen, "%s", name);
}

int mailto_address(const char *url, char *out, int outlen)
{
    char addr[512];
    const char *p = url;
    int i, ok = 0;
    if (ci_starts(p, "mailto:"))
        p += 7;
    out[0] = '\0';
    {
        char part[512];
        int n = (int)strcspn(p, "?#");
        if (n > (int)sizeof(part) - 1)
            n = (int)sizeof(part) - 1;
        memcpy(part, p, (size_t)n);
        part[n] = '\0';
        if (strchr(part, ';'))
            return -1;
        ftp_unescape(part, addr, sizeof(addr));
    }
    snprintf(out, (size_t)outlen, "%s", addr);
    if (!addr[0] || strlen(addr) >= (size_t)outlen)
        return -1;
    for (i = 0; addr[i]; i++) {
        unsigned char c = (unsigned char)addr[i];
        if (c == '@')
            ok = 1;
        else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '.' || c == '_' || c == '+' || c == '-' || c == ','))
            return -1;
    }
    return ok ? 0 : -1;
}

void mail_command_plain(const char *fmt, char *out, int outlen)
{
    int n = 0;
    const char *f;
    for (f = fmt; *f && n < outlen - 1; f++) {
        if (ci_starts(f, "mailto %s") && (f == fmt || f[-1] == ' ')) {
            f += 8;
            continue;
        }
        if (f[0] == '%' && (f[1] == 's' || f[1] == 'u')) {
            f++;
            continue;
        }
        out[n++] = *f;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = '\0';
}

void mail_command_for(const char *path, char *out, int outlen)
{
    const char *name = path, *p, *args = " %s";
    for (p = path; *p; p++)
        if (*p == '/' || *p == ':')
            name = p + 1;
    if (ci_starts(name, "yam") && (!name[3] || name[3] == '.'))
        args = " MAILTO %s";
    else if (ci_starts(name, "simplemail") && (!name[10] || name[10] == '.'))
        args = " MAILTO %s";
    if (strchr(path, ' '))
        snprintf(out, (size_t)outlen, "\"%s\"%s", path, args);
    else
        snprintf(out, (size_t)outlen, "%s%s", path, args);
}

int mail_command(const char *fmt, const char *url, const char *address, char *out, int outlen)
{
    int n = 0, used = 0;
    const char *f;
#define PUTC(ch) do { if (n >= outlen - 1) return -1; out[n++] = (char)(ch); } while (0)
    for (f = fmt; *f; f++) {
        if (f[0] == '%' && f[1] == 's') {
            const char *a;
            for (a = address; *a; a++)
                PUTC(*a);
            f++;
            used = 1;
        } else if (f[0] == '%' && f[1] == 'u') {
            const char *u;
            PUTC('"');
            for (u = url; *u; u++) {
                unsigned char c = (unsigned char)*u;
                if (c < 33 || c == '"' || c == '*' || c == ';' || c == '`' || c == '\'' || c > 126) {
                    char e[4];
                    snprintf(e, sizeof(e), "%%%02X", c);
                    PUTC(e[0]); PUTC(e[1]); PUTC(e[2]);
                } else {
                    PUTC(c);
                }
            }
            PUTC('"');
            f++;
            used = 1;
        } else {
            PUTC(*f);
        }
    }
    if (!used) {
        const char *a;
        PUTC(' ');
        for (a = address; *a; a++)
            PUTC(*a);
    }
    out[n] = '\0';
    return 0;
#undef PUTC
}
