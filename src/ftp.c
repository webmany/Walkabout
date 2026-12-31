/* FTP replies, PASV, listings and file types (see ftp.h). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ftp.h"

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int code_at(const char *s, long n)
{
    if (n < 4 || !is_digit(s[0]) || !is_digit(s[1]) || !is_digit(s[2]))
        return -1;
    return (s[0] - '0') * 100 + (s[1] - '0') * 10 + (s[2] - '0');
}

static void copy_text(const char *s, long n, char *text, int textlen)
{
    if (!text || textlen <= 0)
        return;
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n'))
        n--;
    if (n > textlen - 1)
        n = textlen - 1;
    memcpy(text, s, (size_t)n);
    text[n] = '\0';
}

long ftp_reply_end(const char *buf, long len, int *code, char *text, int textlen)
{
    long pos = 0;
    int first = -1;
    while (pos < len) {
        const char *nl = memchr(buf + pos, '\n', (size_t)(len - pos));
        long line_len, end;
        int c;
        if (!nl)
            return 0;
        end = nl - buf + 1;
        line_len = end - pos;
        c = code_at(buf + pos, line_len);
        if (first < 0) {
            if (c < 0) {                 /* junk before a reply: skip the line */
                pos = end;
                continue;
            }
            first = c;
        }
        if (c == first && buf[pos + 3] == ' ') {
            *code = c;
            copy_text(buf + pos + 4, line_len - 4, text, textlen);
            return end;
        }
        if (c == first && buf[pos + 3] != '-' && pos == 0) {
            /* "123\r\n" with no text */
            *code = c;
            copy_text("", 0, text, textlen);
            return end;
        }
        pos = end;
    }
    return 0;
}

int ftp_parse_pasv(const char *reply, unsigned char ip[4], int *port)
{
    const char *p = reply;
    int v[6], i;
    while (*p && !is_digit(*p))
        p++;
    /* skip the reply code if it is there */
    if (code_at(p, (long)strlen(p)) == 227)
        p += 3;
    for (;;) {
        while (*p && !is_digit(*p))
            p++;
        if (!*p)
            return -1;
        if (sscanf(p, "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6)
            break;
        while (is_digit(*p))
            p++;
    }
    for (i = 0; i < 6; i++)
        if (v[i] < 0 || v[i] > 255)
            return -1;
    for (i = 0; i < 4; i++)
        ip[i] = (unsigned char)v[i];
    *port = v[4] * 256 + v[5];
    return *port > 0 ? 0 : -1;
}

void ftp_unescape(const char *in, char *out, int outlen)
{
    int n = 0;
    while (*in && *in != '?' && *in != ';') {
        int c = (unsigned char)*in++;
        if (c == '%' && in[0] && in[1]) {
            int h, l;
            h = in[0] <= '9' ? in[0] - '0' : (in[0] | 32) - 'a' + 10;
            l = in[1] <= '9' ? in[1] - '0' : (in[1] | 32) - 'a' + 10;
            if (h >= 0 && h < 16 && l >= 0 && l < 16) {
                c = h * 16 + l;
                in += 2;
            }
        }
        if (c == '\r' || c == '\n' || c == 0)
            continue;                    /* never let a name end a command */
        if (n >= outlen - 1) {
            out[0] = '\0';
            return;
        }
        out[n++] = (char)c;
    }
    out[n] = '\0';
}

static int ends_with(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail), i;
    if (b > a)
        return 0;
    for (i = 0; i < b; i++) {
        char c = s[a - b + i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != tail[i])
            return 0;
    }
    return 1;
}

const char *ftp_guess_type(const char *path)
{
    static const struct { const char *ext, *type; } types[] = {
        { ".html", "text/html" }, { ".htm", "text/html" },
        { ".txt", "text/plain" }, { ".readme", "text/plain" }, { ".doc", "text/plain" },
        { ".guide", "text/plain" }, { ".c", "text/plain" }, { ".h", "text/plain" },
        { "/readme", "text/plain" }, { ".md", "text/plain" }, { ".diz", "text/plain" },
        { ".gif", "image/gif" }, { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" },
        { ".png", "image/png" },
    };
    size_t i;
    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        if (ends_with(path, types[i].ext))
            return types[i].type;
    return "application/octet-stream";
}

/* ---- listings ---- */

typedef struct {
    char *s;
    long len, cap;
    int failed;
} Out;

static void put(Out *o, const char *s, long n)
{
    if (o->failed)
        return;
    if (o->len + n + 1 > o->cap) {
        long nc = o->cap ? o->cap * 2 : 4096;
        char *ns;
        while (nc < o->len + n + 1)
            nc *= 2;
        ns = realloc(o->s, (size_t)nc);
        if (!ns) {
            o->failed = 1;
            return;
        }
        o->s = ns;
        o->cap = nc;
    }
    memcpy(o->s + o->len, s, (size_t)n);
    o->len += n;
    o->s[o->len] = '\0';
}

static void puts_(Out *o, const char *s) { put(o, s, (long)strlen(s)); }

static void put_html(Out *o, const char *s, long n)
{
    long i;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c == '<') puts_(o, "&lt;");
        else if (c == '>') puts_(o, "&gt;");
        else if (c == '&') puts_(o, "&amp;");
        else if (c == '"') puts_(o, "&quot;");
        else put(o, &c, 1);
    }
}

static void put_href(Out *o, const char *s, long n)
{
    long i;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit((char)c) ||
            strchr("-._~!$'()*+,=:@", c)) {
            put(o, (const char *)&c, 1);
        } else {
            char e[4];
            snprintf(e, sizeof(e), "%%%02X", c);
            put(o, e, 3);
        }
    }
}

/* Split a line into up to 'max' words; starts[] and lens[] give each. */
static int words(const char *s, long n, long *starts, long *lens, int max)
{
    long i = 0;
    int k = 0;
    while (i < n && k < max) {
        while (i < n && (s[i] == ' ' || s[i] == '\t'))
            i++;
        if (i >= n)
            break;
        starts[k] = i;
        while (i < n && s[i] != ' ' && s[i] != '\t')
            i++;
        lens[k] = i - starts[k];
        k++;
    }
    return k;
}

static void size_text(const char *s, long n, char *out, int outlen)
{
    long v = 0, i;
    for (i = 0; i < n; i++) {
        if (!is_digit(s[i])) {
            snprintf(out, (size_t)outlen, "%.*s", (int)n, s);
            return;
        }
        v = v * 10 + (s[i] - '0');
    }
    if (v < 1024)
        snprintf(out, (size_t)outlen, "%ld bytes", v);
    else if (v < 1024L * 1024)
        snprintf(out, (size_t)outlen, "%ld KB", (v + 512) / 1024);
    else
        snprintf(out, (size_t)outlen, "%ld.%ld MB", v / (1024L * 1024), (v % (1024L * 1024)) * 10 / (1024L * 1024));
}

/* One listing line into a table row; returns 0 if it isn't understood. */
static int list_line(Out *o, const char *s, long n)
{
    long st[10], ln[10];
    int k = words(s, n, st, ln, 10), dir = 0, link = 0;
    const char *name = NULL, *date = "", *size = NULL;
    long name_len = 0, date_len = 0, size_len = 0;
    char sz[32];

    if (k >= 9 && ln[0] == 10 && strchr("-dlbcps", s[0])) {
        /* Unix: perms links owner group size month day time-or-year name */
        dir = s[0] == 'd';
        link = s[0] == 'l';
        size = s + st[4];
        size_len = ln[4];
        date = s + st[5];
        date_len = st[7] + ln[7] - st[5];
        name = s + st[8];
        name_len = n - st[8];
    } else if (k >= 8 && ln[0] == 10 && strchr("-dl", s[0])) {
        /* no group column */
        dir = s[0] == 'd';
        link = s[0] == 'l';
        size = s + st[3];
        size_len = ln[3];
        date = s + st[4];
        date_len = st[6] + ln[6] - st[4];
        name = s + st[7];
        name_len = n - st[7];
    } else if (k >= 4 && ln[0] >= 8 && s[2] == '-' && is_digit(s[0])) {
        /* DOS: 01-31-24  03:15PM  <DIR>  name   (or a size) */
        dir = strncmp(s + st[2], "<DIR>", 5) == 0;
        if (!dir) {
            size = s + st[2];
            size_len = ln[2];
        }
        date = s;
        date_len = st[1] + ln[1];
        name = s + st[3];
        name_len = n - st[3];
    } else {
        return 0;
    }
    while (name_len > 0 && (name[name_len - 1] == '\r' || name[name_len - 1] == ' '))
        name_len--;
    if (link) {
        long i;
        for (i = 0; i + 3 < name_len; i++)
            if (memcmp(name + i, " -> ", 4) == 0) {
                name_len = i;
                break;
            }
    }
    if (name_len <= 0 || (name_len == 1 && name[0] == '.') || (name_len == 2 && name[0] == '.' && name[1] == '.'))
        return 1;                        /* understood, but not shown */
    puts_(o, "<tr><td><tt>");
    puts_(o, dir ? "[DIR]" : link ? "[LNK]" : "&nbsp;");
    puts_(o, "</tt></td><td><a href=\"");
    put_href(o, name, name_len);
    if (dir)
        puts_(o, "/");
    puts_(o, "\">");
    put_html(o, name, name_len);
    if (dir)
        puts_(o, "/");
    puts_(o, "</a></td><td align=right>");
    if (size && !dir) {
        size_text(size, size_len, sz, sizeof(sz));
        put_html(o, sz, (long)strlen(sz));
    }
    puts_(o, "</td><td>");
    put_html(o, date, date_len);
    puts_(o, "</td></tr>\n");
    return 1;
}

char *ftp_listing_html(const char *list, long len, const char *host, const char *path, long *outlen)
{
    Out o, raw;
    long pos = 0;
    int rows = 0;

    memset(&o, 0, sizeof(o));
    memset(&raw, 0, sizeof(raw));
    puts_(&o, "<html><head><title>Directory ");
    put_html(&o, path, (long)strlen(path));
    puts_(&o, "</title></head><body><h2>Directory ");
    put_html(&o, path, (long)strlen(path));
    puts_(&o, " on ");
    put_html(&o, host, (long)strlen(host));
    puts_(&o, "</h2>\n");
    if (strcmp(path, "/") != 0)
        puts_(&o, "<p><a href=\"../\">Up to higher level directory</a></p>\n");
    puts_(&o, "<table cellpadding=2 cellspacing=0>\n");
    while (pos < len) {
        const char *nl = memchr(list + pos, '\n', (size_t)(len - pos));
        long end = nl ? nl - list : len, n = end - pos;
        const char *s = list + pos;
        while (n > 0 && s[n - 1] == '\r')
            n--;
        if (n > 0 && !(n > 6 && memcmp(s, "total ", 6) == 0)) {
            if (list_line(&o, s, n))
                rows++;
            else {
                put_html(&raw, s, n);
                puts_(&raw, "\n");
            }
        }
        pos = end + 1;
    }
    puts_(&o, "</table>\n");
    if (raw.len) {
        puts_(&o, "<pre>");
        put(&o, raw.s, raw.len);
        puts_(&o, "</pre>\n");
    } else if (!rows) {
        puts_(&o, "<p>This directory is empty.</p>\n");
    }
    puts_(&o, "</body></html>\n");
    free(raw.s);
    if (o.failed) {
        free(o.s);
        return NULL;
    }
    *outlen = o.len;
    return o.s;
}
