#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bookmarks.h"

void bm_init(Bookmarks *b)
{
    b->items = NULL;
    b->n = b->cap = 0;
}

void bm_free(Bookmarks *b)
{
    free(b->items);
    bm_init(b);
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int starts_ci(const char *s, const char *end, const char *w)
{
    while (*w) {
        if (s >= end || lower((unsigned char)*s) != *w)
            return 0;
        s++;
        w++;
    }
    return 1;
}

/* Decode &amp; &lt; &gt; &quot; &#39; and &#NNN; into out. */
static void decode(char *out, int outlen, const char *s, const char *e)
{
    int n = 0;
    while (s < e && n < outlen - 1) {
        char c = *s;
        if (c == '&') {
            const char *semi = s;
            while (semi < e && *semi != ';' && semi - s < 8)
                semi++;
            if (semi < e && *semi == ';') {
                int len = (int)(semi - s - 1);
                if (len == 3 && starts_ci(s + 1, semi, "amp")) c = '&';
                else if (len == 2 && starts_ci(s + 1, semi, "lt")) c = '<';
                else if (len == 2 && starts_ci(s + 1, semi, "gt")) c = '>';
                else if (len == 4 && starts_ci(s + 1, semi, "quot")) c = '"';
                else if (s[1] == '#') c = (char)atoi(s + 2);
                else
                    goto plain;
                if (c == '\n' || c == '\r' || c == '\t')
                    c = ' ';
                out[n++] = c;
                s = semi + 1;
                continue;
            }
        }
    plain:
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
        if (!(c == ' ' && (n == 0 || out[n - 1] == ' ')))
            out[n++] = c;
        s++;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = '\0';
}

static int grow(Bookmarks *b)
{
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 32;
        Bookmark *ni = realloc(b->items, (size_t)cap * sizeof(Bookmark));
        if (!ni)
            return -1;
        b->items = ni;
        b->cap = cap;
    }
    return 0;
}

void bm_parse(Bookmarks *b, const char *text, long len)
{
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *href, *q, *gt, *close;
        char url[BM_URL_MAX], title[BM_TITLE_MAX];
        if (*p != '<' || !starts_ci(p, end, "<a ")) {
            p++;
            continue;
        }
        gt = memchr(p, '>', (size_t)(end - p));
        if (!gt)
            break;
        /* HREF="..." or HREF='...' or HREF=bare */
        href = NULL;
        for (q = p; q + 5 < gt; q++)
            if (starts_ci(q, gt, "href=")) {
                href = q + 5;
                break;
            }
        url[0] = '\0';
        if (href) {
            const char *ue;
            if (*href == '"' || *href == '\'') {
                char quote = *href++;
                ue = href;
                while (ue < gt && *ue != quote)
                    ue++;
            } else {
                ue = href;
                while (ue < gt && *ue != ' ')
                    ue++;
            }
            decode(url, sizeof(url), href, ue);
        }
        /* title up to </A> */
        close = gt + 1;
        while (close < end && !(*close == '<' && starts_ci(close, end, "</a")))
            close++;
        {
            /* drop tags inside the title (<b> etc), then decode entities */
            char raw[BM_TITLE_MAX * 2];
            const char *r;
            int rn = 0, intag = 0;
            for (r = gt + 1; r < close && rn < (int)sizeof(raw) - 1; r++) {
                if (*r == '<') intag = 1;
                else if (*r == '>') intag = 0;
                else if (!intag) raw[rn++] = *r;
            }
            decode(title, sizeof(title), raw, raw + rn);
        }
        if (url[0] && grow(b) == 0) {
            snprintf(b->items[b->n].url, BM_URL_MAX, "%s", url);
            snprintf(b->items[b->n].title, BM_TITLE_MAX, "%.*s", BM_TITLE_MAX - 1, title[0] ? title : url);
            b->n++;
        }
        p = close;
    }
}

/* Append s with & < > " escaped. */
static void put_escaped(char **out, long *n, long *cap, const char *s)
{
    for (; *s; s++) {
        const char *rep = NULL;
        char one[2];
        long rl;
        switch (*s) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        default:  one[0] = *s; one[1] = '\0'; rep = one; break;
        }
        rl = (long)strlen(rep);
        if (*n + rl + 1 > *cap) {
            long nc = *cap * 2 + rl + 256;
            char *no = realloc(*out, (size_t)nc);
            if (!no)
                return;
            *out = no;
            *cap = nc;
        }
        memcpy(*out + *n, rep, (size_t)rl);
        *n += rl;
        (*out)[*n] = '\0';
    }
}

static void put(char **out, long *n, long *cap, const char *s)
{
    long l = (long)strlen(s);
    if (*n + l + 1 > *cap) {
        long nc = *cap * 2 + l + 256;
        char *no = realloc(*out, (size_t)nc);
        if (!no)
            return;
        *out = no;
        *cap = nc;
    }
    memcpy(*out + *n, s, (size_t)l + 1);
    *n += l;
}

char *bm_format(const Bookmarks *b)
{
    long n = 0, cap = 1024;
    char *out = malloc((size_t)cap);
    int i;
    if (!out)
        return NULL;
    out[0] = '\0';
    put(&out, &n, &cap,
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
        "<!-- This is an automatically generated file.\n"
        "It will be read and overwritten.\n"
        "Do Not Edit! -->\n"
        "<TITLE>Bookmarks</TITLE>\n"
        "<H1>Bookmarks</H1>\n"
        "<DL><p>\n");
    for (i = 0; i < b->n; i++) {
        put(&out, &n, &cap, "    <DT><A HREF=\"");
        put_escaped(&out, &n, &cap, b->items[i].url);
        put(&out, &n, &cap, "\">");
        put_escaped(&out, &n, &cap, b->items[i].title);
        put(&out, &n, &cap, "</A>\n");
    }
    put(&out, &n, &cap, "</DL><p>\n");
    return out;
}

int bm_add(Bookmarks *b, const char *title, const char *url)
{
    int i;
    char t[BM_TITLE_MAX];
    for (i = 0; i < b->n; i++)
        if (strcmp(b->items[i].url, url) == 0)
            return 1;
    if (grow(b) != 0)
        return -1;
    decode(t, sizeof(t), title, title + strlen(title));   /* tidy spaces */
    snprintf(b->items[b->n].url, BM_URL_MAX, "%s", url);
    snprintf(b->items[b->n].title, BM_TITLE_MAX, "%.*s", BM_TITLE_MAX - 1, t[0] ? t : url);
    b->n++;
    return 0;
}

void bm_remove(Bookmarks *b, int i)
{
    if (i < 0 || i >= b->n)
        return;
    memmove(&b->items[i], &b->items[i + 1], (size_t)(b->n - i - 1) * sizeof(Bookmark));
    b->n--;
}

void bm_move(Bookmarks *b, int i, int delta)
{
    int j = i + delta;
    Bookmark tmp;
    if (i < 0 || i >= b->n || j < 0 || j >= b->n)
        return;
    tmp = b->items[i];
    b->items[i] = b->items[j];
    b->items[j] = tmp;
}

char *bm_page(const Bookmarks *b)
{
    long n = 0, cap = 2048;
    char *out = malloc((size_t)cap), num[64];
    int i;
    if (!out)
        return NULL;
    out[0] = '\0';
    put(&out, &n, &cap, "<title>Bookmarks</title><h1>Bookmarks</h1>");
    if (!b->n)
        put(&out, &n, &cap, "<p>No bookmarks yet. Choose <b>Bookmarks &gt; Add Bookmark</b> "
                            "(Right Amiga-D) on a page you like.</p>");
    else
        put(&out, &n, &cap, "<table>");
    for (i = 0; i < b->n; i++) {
        put(&out, &n, &cap, "<tr><td><a href=\"");
        put_escaped(&out, &n, &cap, b->items[i].url);
        put(&out, &n, &cap, "\">");
        put_escaped(&out, &n, &cap, b->items[i].title);
        put(&out, &n, &cap, "</a></td><td><small>");
        if (i > 0) {
            snprintf(num, sizeof(num), "<a href=\"about:bookmarks?up=%d\">Up</a> ", i);
            put(&out, &n, &cap, num);
        }
        if (i < b->n - 1) {
            snprintf(num, sizeof(num), "<a href=\"about:bookmarks?down=%d\">Down</a> ", i);
            put(&out, &n, &cap, num);
        }
        snprintf(num, sizeof(num), "<a href=\"about:bookmarks?remove=%d\">Remove</a>", i);
        put(&out, &n, &cap, num);
        put(&out, &n, &cap, "</small></td></tr>");
    }
    if (b->n)
        put(&out, &n, &cap, "</table>");
    put(&out, &n, &cap, "<hr><p><small>Kept in PROGDIR:Bookmarks.html, in Netscape's bookmark "
                        "file format.</small></p>");
    return out;
}
