/* Gopher menus and requests. See gopher.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gopher.h"
#include "ftp.h"

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode %XX (and '+' as a space when plus is set) from s[0..n) onto out;
   returns -1 if it doesn't fit. CR and LF are dropped: they would end
   the request early. */
static int decode(const char *s, long n, int plus, char *out, int *at, int outlen)
{
    long i;
    for (i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c == '%' && i + 2 < n && hexval(s[i + 1]) >= 0 && hexval(s[i + 2]) >= 0) {
            c = hexval(s[i + 1]) * 16 + hexval(s[i + 2]);
            i += 2;
        } else if (c == '+' && plus) {
            c = ' ';
        }
        if (c == '\r' || c == '\n' || c == 0)
            continue;
        if (*at >= outlen - 1)
            return -1;
        out[(*at)++] = (char)c;
    }
    out[*at] = '\0';
    return 0;
}

int gopher_request(const char *path, char *selector, int sellen)
{
    const char *p = path, *q;
    int type = '1', at = 0;
    long n;

    if (sellen < 1)
        return 0;
    selector[0] = '\0';
    if (*p == '/')
        p++;
    q = strchr(p, '?');
    n = q ? (long)(q - p) : (long)strlen(p);
    if (n > 0) {
        type = (unsigned char)*p;
        p++;
        n--;
    }
    if (decode(p, n, 0, selector, &at, sellen) != 0)
        return 0;
    if (q && type == '7') {
        q++;
        if (strncmp(q, "search=", 7) == 0)
            q += 7;
        if (at >= sellen - 1)
            return 0;
        selector[at++] = '\t';
        selector[at] = '\0';
        if (decode(q, (long)strlen(q), 1, selector, &at, sellen) != 0)
            return 0;
    }
    return type;
}

const char *gopher_type(int type, const char *selector)
{
    const char *t;
    switch (type) {
    case '1': case '7':
        return "text/html";
    case '0':
        return "text/plain";
    case 'h':
        return "text/html";
    case 'g':
        return "image/gif";
    case 'I': case 'p':
        t = ftp_guess_type(selector);
        return strncmp(t, "image/", 6) == 0 ? t : "image/jpeg";
    }
    t = ftp_guess_type(selector);
    /* binaries: a name that looks like text can still be shown */
    return t;
}

long gopher_text_end(char *text, long len)
{
    long r = 0, w = 0;
    while (r < len) {
        long e = r, next;
        while (e < len && text[e] != '\n')
            e++;
        next = e < len ? e + 1 : e;
        /* the "." line that ends it */
        if ((e - r == 1 && text[r] == '.') || (e - r == 2 && text[r] == '.' && text[r + 1] == '\r'))
            break;
        if (text[r] == '.' && r + 1 < e && text[r + 1] == '.')
            r++;                        /* ".." stands for "." */
        memmove(text + w, text + r, (size_t)(next - r));
        w += next - r;
        r = next;
    }
    if (w < len)
        text[w] = '\0';
    return w;
}

/* ---- menus ---- */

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
        else if ((unsigned char)c >= 32 || c == '\t') put(o, &c, 1);
    }
}

/* A selector in an address: anything but plain characters %-escaped. */
static void put_sel(Out *o, const char *s, long n)
{
    long i;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            strchr("-._~!$'()*+,=:@/;&", c)) {
            put(o, (const char *)&c, 1);
        } else {
            char e[4];
            snprintf(e, sizeof(e), "%%%02X", c);
            put(o, e, 3);
        }
    }
}

/* gopher://host[:port]/<type><selector> */
static void put_addr(Out *o, int type, const char *sel, long seln, const char *host, long hostn, int port)
{
    char t[2] = { (char)type, 0 }, pt[12];
    puts_(o, "gopher://");
    put_html(o, host, hostn);
    if (port != 70) {
        snprintf(pt, sizeof(pt), ":%d", port);
        puts_(o, pt);
    }
    puts_(o, "/");
    put_sel(o, t, 1);
    put_sel(o, sel, seln);
}

/* The marker shown before each kind of item, all the same width. */
static const char *marker(int type)
{
    switch (type) {
    case '1': return "[DIR]";
    case '0': return "[TXT]";
    case '7': return "[ ? ]";
    case 'h': return "[WWW]";
    case 'g': case 'I': case 'p': return "[IMG]";
    case '3': return "[ERR]";
    case '8': case 'T': return "[TEL]";
    case 's': case '<': return "[SND]";
    case ';': return "[MOV]";
    default:  return "[BIN]";
    }
}

static int is_ws_line(const char *s, long n)
{
    long i;
    for (i = 0; i < n; i++)
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r')
            return 0;
    return 1;
}

char *gopher_search_html(const char *address, long *outlen)
{
    Out o;
    long n = (long)strcspn(address, "?");
    memset(&o, 0, sizeof(o));
    puts_(&o, "<html><head><title>Gopher search</title></head><body>\n"
              "<h2>Gopher search</h2>\n<form action=\"");
    put_html(&o, address, n);
    puts_(&o, "\" method=\"get\"><p>Look for: <input name=\"search\" size=\"40\"> "
              "<input type=\"submit\" value=\"Search\"></p></form>\n<p>");
    put_html(&o, address, n);
    puts_(&o, "</p>\n</body></html>\n");
    if (o.failed) {
        free(o.s);
        return NULL;
    }
    *outlen = o.len;
    return o.s;
}

char *gopher_menu_html(const char *menu, long len, const char *host, int port,
                       const char *selector, long *outlen)
{
    Out o;
    long r = 0;
    int searches = 0, items = 0;
    char pt[12];

    memset(&o, 0, sizeof(o));
    puts_(&o, "<html><head><title>Gopher: ");
    put_html(&o, host, (long)strlen(host));
    if (port != 70) {
        snprintf(pt, sizeof(pt), ":%d", port);
        puts_(&o, pt);
    }
    if (selector[0]) {
        puts_(&o, " ");
        put_html(&o, selector, (long)strcspn(selector, "\t"));
    }
    puts_(&o, "</title></head><body>\n<pre>\n");

    while (r < len) {
        const char *f[4];
        long fl[4], e = r, i, start;
        int nf = 0, type, iport = 70;

        while (e < len && menu[e] != '\n')
            e++;
        start = r;
        r = e < len ? e + 1 : e;
        if (e > start && menu[e - 1] == '\r')
            e--;
        if (e - start == 1 && menu[start] == '.')
            break;                       /* end of the menu */
        if (e == start)
            continue;
        type = (unsigned char)menu[start];

        /* display string, selector, host, port: TAB-separated */
        f[0] = menu + start + 1;
        for (i = start + 1, nf = 0; nf < 4; nf++) {
            long b = i;
            f[nf] = menu + b;
            while (i < e && menu[i] != '\t')
                i++;
            fl[nf] = i - b;
            if (i >= e) {
                nf++;
                break;
            }
            i++;
        }
        items++;

        if (type == 'i' || nf < 3) {
            /* information: just text (lines with no fields too) */
            if (is_ws_line(f[0], fl[0]) && type == 'i') {
                puts_(&o, "\n");
                continue;
            }
            puts_(&o, "      ");
            put_html(&o, type == 'i' ? f[0] : menu + start, type == 'i' ? fl[0] : e - start);
            puts_(&o, "\n");
            continue;
        }
        if (nf >= 4) {
            char num[8];
            long k = fl[3] < 7 ? fl[3] : 7;
            memcpy(num, f[3], (size_t)k);
            num[k] = '\0';
            iport = atoi(num);
            if (iport <= 0 || iport > 65535)
                iport = 70;
        }

        puts_(&o, marker(type));
        puts_(&o, " ");
        if (type == '3' || type == '8' || type == 'T' || type == '2' || type == '+') {
            /* errors, telnet and CSO can't be opened here */
            put_html(&o, f[0], fl[0]);
            if (type == '8' || type == 'T') {
                puts_(&o, " (telnet ");
                put_html(&o, f[2], fl[2]);
                puts_(&o, ")");
            }
            puts_(&o, "\n");
            continue;
        }
        if (type == '7')
            searches++;
        puts_(&o, "<a href=\"");
        if (type == 'h' && fl[1] > 4 && strncmp(f[1], "URL:", 4) == 0) {
            put_html(&o, f[1] + 4, fl[1] - 4);       /* a link to the web */
        } else if (type == 'h' && fl[1] > 5 && strncmp(f[1], "/URL:", 5) == 0) {
            put_html(&o, f[1] + 5, fl[1] - 5);
        } else {
            put_addr(&o, type, f[1], fl[1], f[2], fl[2], iport);
        }
        puts_(&o, "\">");
        put_html(&o, f[0], fl[0]);
        puts_(&o, "</a>\n");
    }
    puts_(&o, "</pre>\n");
    if (!items)
        puts_(&o, "<p>This menu is empty.</p>\n");
    if (searches)
        puts_(&o, "<p>Items marked [ ? ] are searches: follow one to type what to look for.</p>\n");
    puts_(&o, "</body></html>\n");
    if (o.failed) {
        free(o.s);
        return NULL;
    }
    *outlen = o.len;
    return o.s;
}
