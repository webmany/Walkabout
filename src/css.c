/* Basic CSS: parsing style sheets, matching selectors, the cascade.
   See css.h. */

#include "css.h"

#include <stdlib.h>
#include <string.h>

#define MAX_COMPOUNDS 8
#define MAX_CLASSES   4
#define MAX_ATTRS     3
#define HASH_SIZE     1024
#define MAX_MATCHES   512
#define IMPORTANT     100000000L

typedef struct {
    long tag, id;               /* pool offsets, -1 if not given */
    long cls[MAX_CLASSES];
    unsigned char ncls;
    unsigned char comb;         /* how the compound to its left relates: 1 ancestor, 2 parent */
    unsigned char root;         /* :root */
    unsigned char nattr;
    struct {
        long name, value;       /* pool offsets; value -1 for [name] */
        char op;                /* 0 (present), '=', '~', '^', '$', '*', '|' */
    } attr[MAX_ATTRS];
} Compound;

typedef struct {
    int  first;                 /* its compounds in sheet->comps, rightmost first */
    unsigned char n;
    long spec;                  /* specificity (+ IMPORTANT) */
    int  order;
    int  decl;                  /* index into sheet->decls */
    int  next;                  /* next rule in the same hash bucket, -1 */
} Rule;

struct CssSheet {
    char *pool;
    long pool_len, pool_cap;
    Compound *comps;
    int ncomps, comps_cap;
    Rule *rules;
    int nrules, rules_cap;
    CssStyle *decls;
    int ndecls, decls_cap;
    int head[HASH_SIZE];
    int view_width;
    int failed;
};

/* ---- small helpers ---- */

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int is_ident(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || (unsigned char)c >= 0x80 || c == '\\';
}

static int ci_eq_n(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (lower((unsigned char)a[i]) != lower((unsigned char)b[i]))
            return 0;
    return 1;
}

/* Does [s, e) equal the lower-case word w, ignoring case? */
static int word_is(const char *s, const char *e, const char *w)
{
    int n = (int)strlen(w);
    return e - s == n && ci_eq_n(s, w, n);
}

static void *grow(CssSheet *sh, void *arr, int *cap, int n, size_t size)
{
    void *na;
    int ncap;
    if (n < *cap)
        return arr;
    ncap = *cap ? *cap * 2 : 64;
    na = realloc(arr, (size_t)ncap * size);
    if (!na) {
        sh->failed = 1;
        return NULL;
    }
    *cap = ncap;
    return na;
}

static long pool_add(CssSheet *sh, const char *s, int n, int fold)
{
    long at;
    int i;
    if (sh->pool_len + n + 1 > sh->pool_cap) {
        long ncap = sh->pool_cap ? sh->pool_cap : 4096;
        char *np;
        while (sh->pool_len + n + 1 > ncap)
            ncap *= 2;
        np = realloc(sh->pool, (size_t)ncap);
        if (!np) {
            sh->failed = 1;
            return -1;
        }
        sh->pool = np;
        sh->pool_cap = ncap;
    }
    at = sh->pool_len;
    for (i = 0; i < n; i++)
        sh->pool[at + i] = fold ? (char)lower((unsigned char)s[i]) : s[i];
    sh->pool[at + n] = '\0';
    sh->pool_len += n + 1;
    return at;
}

static unsigned hash_key(char kind, const char *s, int n)
{
    unsigned h = (unsigned char)kind * 31u;
    int i;
    for (i = 0; i < n; i++)
        h = h * 31u + (unsigned char)(kind == 't' ? lower((unsigned char)s[i]) : s[i]);
    return h % HASH_SIZE;
}

/* Skip white space and comments (and the <!-- --> some pages wrap sheets in). */
static const char *skip_ws(const char *s, const char *e)
{
    for (;;) {
        while (s < e && is_space((unsigned char)*s))
            s++;
        if (s + 1 < e && s[0] == '/' && s[1] == '*') {
            s += 2;
            while (s + 1 < e && !(s[0] == '*' && s[1] == '/'))
                s++;
            s = s + 1 < e ? s + 2 : e;
        } else if (e - s >= 4 && memcmp(s, "<!--", 4) == 0) {
            s += 4;
        } else if (e - s >= 3 && memcmp(s, "-->", 3) == 0) {
            s += 3;
        } else {
            return s;
        }
    }
}

/* Past a string starting at s (on its quote). */
static const char *skip_string(const char *s, const char *e)
{
    char q = *s++;
    while (s < e && *s != q) {
        if (*s == '\\' && s + 1 < e)
            s++;
        s++;
    }
    return s < e ? s + 1 : e;
}

/* The first of 'stops' at the top level (outside strings, comments,
   brackets) from s, or e. */
static const char *find_top(const char *s, const char *e, const char *stops)
{
    int depth = 0;
    while (s < e) {
        char c = *s;
        if (c == '"' || c == '\'') {
            s = skip_string(s, e);
            continue;
        }
        if (c == '/' && s + 1 < e && s[1] == '*') {
            s = skip_ws(s, e);
            continue;
        }
        if (depth == 0 && strchr(stops, c))
            return s;
        if (c == '(' || c == '[')
            depth++;
        else if ((c == ')' || c == ']') && depth > 0)
            depth--;
        s++;
    }
    return e;
}

/* The '}' closing the block whose body starts at s, or e. */
static const char *find_close(const char *s, const char *e)
{
    int depth = 1;
    while (s < e) {
        char c = *s;
        if (c == '"' || c == '\'') {
            s = skip_string(s, e);
            continue;
        }
        if (c == '/' && s + 1 < e && s[1] == '*') {
            s = skip_ws(s, e);
            continue;
        }
        if (c == '{')
            depth++;
        else if (c == '}' && --depth == 0)
            return s;
        s++;
    }
    return e;
}

static void trim(const char **s, const char **e)
{
    *s = skip_ws(*s, *e);
    while (*e > *s && is_space((unsigned char)(*e)[-1]))
        (*e)--;
}

/* ---- values ---- */

void css_style_init(CssStyle *s)
{
    s->display = s->hidden = s->bold = s->italic = s->fixed = s->underline = CSS_UNSET;
    s->size = s->align = s->nowrap = CSS_UNSET;
    s->color = s->background = CSS_NO_COLOR;
    s->width = CSS_UNSET;
    s->width_pct = 0;
    s->floating = s->clear = s->flex_column = s->list_none = CSS_UNSET;
    for (int i = 0; i < 8; i++)
        s->box[i] = CSS_UNSET;
    s->max_width = CSS_UNSET;
    s->max_width_pct = 0;
    s->bg_url = CSS_URL_UNSET;
    s->position = s->clipped = s->grid_cols = CSS_UNSET;
    for (int i = 0; i < 4; i++)
        s->off[i] = CSS_OFF_UNSET;
}

static int number(const char **sp, const char *e, long *hundredths);

/* top / right / bottom / left: px, em, rem or 0, negative allowed; else unset */
static short off_length(const char *v, const char *ve)
{
    const char *t = v;
    long x;
    if (!number(&t, ve, &x))
        return CSS_OFF_UNSET;
    if (x > 3000000L) x = 3000000L;
    if (x < -3000000L) x = -3000000L;
    if (t == ve)
        return x == 0 ? 0 : CSS_OFF_UNSET;
    if (word_is(t, ve, "px"))
        return (short)(x / 100);
    if (word_is(t, ve, "em") || word_is(t, ve, "rem")) {
        long p = x * CSS_EM_PX / 100;
        return (short)(p > 30000 ? 30000 : p < -30000 ? -30000 : p);
    }
    return CSS_OFF_UNSET;
}

static long pool_add(CssSheet *sh, const char *s, int n, int fold);
static CssSheet *url_sheet;         /* the sheet being parsed: URLs go in its pool */
static char inline_url[512];        /* the last style attribute's URL */

/* url(...) somewhere in [v, ve): keep it, and set st->bg_url. */
static void take_url(CssStyle *st, const char *v, const char *ve)
{
    const char *p, *e;
    for (p = v; p + 4 <= ve; p++)
        if (ci_eq_n(p, "url(", 4))
            break;
    if (p + 4 > ve) {
        for (p = v; p + 4 <= ve; p++)
            if (ci_eq_n(p, "none", 4))
                st->bg_url = CSS_URL_NONE;
        return;
    }
    p += 4;
    for (e = p; e < ve && *e != ')'; e++)
        ;
    while (p < e && (*p == ' ' || *p == '"' || *p == '\''))
        p++;
    while (e > p && (e[-1] == ' ' || e[-1] == '"' || e[-1] == '\''))
        e--;
    if (e <= p || e - p >= (long)sizeof(inline_url) || (e - p > 5 && ci_eq_n(p, "data:", 5)))
        return;
    if (url_sheet) {
        long at = pool_add(url_sheet, p, (int)(e - p), 0);
        if (at >= 0)
            st->bg_url = at;
    } else {
        memcpy(inline_url, p, (size_t)(e - p));
        inline_url[e - p] = '\0';
        st->bg_url = CSS_URL_INLINE;
    }
}

int css_bg_url(const CssSheet *sheet, const CssStyle *st, char *out, int outlen)
{
    const char *u = NULL;
    if (st->bg_url == CSS_URL_INLINE)
        u = inline_url;
    else if (st->bg_url >= 0 && sheet && st->bg_url < sheet->pool_len)
        u = sheet->pool + st->bg_url;
    if (!u || !u[0] || outlen < 2)
        return 0;
    strncpy(out, u, (size_t)outlen - 1);
    out[outlen - 1] = '\0';
    return 1;
}

/* One length of margin or padding from [*sp, e), moving *sp past it:
   pixels (px, em, rem, or a bare 0), CSS_AUTO, or CSS_UNSET for what is
   not understood (percentages too). Negative margins count as 0. */
static short box_length(const char **sp, const char *e, int allow_auto)
{
    const char *s = *sp, *t;
    long v;
    short r = CSS_UNSET;
    while (s < e && (*s == ' ' || *s == '\t'))
        s++;
    t = s;
    while (t < e && *t != ' ' && *t != '\t')
        t++;
    *sp = t;
    if (t - s == 4 && ci_eq_n(s, "auto", 4))
        return allow_auto ? CSS_AUTO : CSS_UNSET;
    if (!number(&s, t, &v))
        return CSS_UNSET;
    if (v < 0)
        v = 0;
    if (s == t)
        r = v == 0 ? 0 : CSS_UNSET;                 /* a bare number: only 0 */
    else if (t - s == 2 && ci_eq_n(s, "px", 2))
        r = (short)(v / 100 > CSS_BOX_MAX ? CSS_BOX_MAX : v / 100);
    else if ((t - s == 2 && ci_eq_n(s, "em", 2)) || (t - s == 3 && ci_eq_n(s, "rem", 3)))
        r = (short)(v * CSS_EM_PX / 100 > CSS_BOX_MAX ? CSS_BOX_MAX : v * CSS_EM_PX / 100);
    return r;
}

/* margin / padding with one to four values, as CSS spreads them */
static void box_shorthand(CssStyle *st, int first, const char *v, const char *ve)
{
    short val[4];
    int n = 0;
    const char *p = v;
    while (n < 4) {
        while (p < ve && (*p == ' ' || *p == '\t'))
            p++;
        if (p >= ve)
            break;
        val[n++] = box_length(&p, ve, first == CSS_MT);
    }
    if (n == 0)
        return;
    if (n == 1) val[1] = val[0];
    if (n <= 2) val[2] = val[0];
    if (n <= 3) val[3] = val[1];
    for (int i = 0; i < 4; i++)
        st->box[first + i] = val[i];
}

static const struct { const char *name; unsigned long rgb; } named[] = {
    { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
    { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "navy", 0x000080 }, { "maroon", 0x800000 },
    { "purple", 0x800080 }, { "fuchsia", 0xFF00FF }, { "magenta", 0xFF00FF }, { "teal", 0x008080 },
    { "olive", 0x808000 }, { "lime", 0x00FF00 }, { "aqua", 0x00FFFF }, { "cyan", 0x00FFFF },
    { "silver", 0xC0C0C0 }, { "gray", 0x808080 }, { "grey", 0x808080 }, { "orange", 0xFFA500 },
    { "darkgray", 0xA9A9A9 }, { "darkgrey", 0xA9A9A9 }, { "lightgray", 0xD3D3D3 },
    { "lightgrey", 0xD3D3D3 }, { "dimgray", 0x696969 }, { "dimgrey", 0x696969 },
    { "darkblue", 0x00008B }, { "darkred", 0x8B0000 }, { "darkgreen", 0x006400 },
    { "brown", 0xA52A2A }, { "pink", 0xFFC0CB }, { "gold", 0xFFD700 }, { "beige", 0xF5F5DC },
    { "ivory", 0xFFFFF0 }, { "whitesmoke", 0xF5F5F5 }, { "gainsboro", 0xDCDCDC },
    { "lightblue", 0xADD8E6 }, { "lightyellow", 0xFFFFE0 }, { "lightgreen", 0x90EE90 },
    { "steelblue", 0x4682B4 }, { "royalblue", 0x4169E1 }, { "darkorange", 0xFF8C00 },
    { "crimson", 0xDC143C }, { "indigo", 0x4B0082 }, { "violet", 0xEE82EE },
    { "tomato", 0xFF6347 }, { "coral", 0xFF7F50 }, { "salmon", 0xFA8072 }, { "khaki", 0xF0E68C },
    { "tan", 0xD2B48C }, { "skyblue", 0x87CEEB }, { "slategray", 0x708090 },
    { "slategrey", 0x708090 }, { "darkslategray", 0x2F4F4F }, { "darkslategrey", 0x2F4F4F },
    { "midnightblue", 0x191970 }, { "firebrick", 0xB22222 }, { "forestgreen", 0x228B22 },
    { "seagreen", 0x2E8B57 }, { "chocolate", 0xD2691E }, { "linen", 0xFAF0E6 },
    { "aliceblue", 0xF0F8FF }, { "honeydew", 0xF0FFF0 }, { "mintcream", 0xF5FFFA },
    { "snow", 0xFFFAFA }, { "lavender", 0xE6E6FA }, { "wheat", 0xF5DEB3 },
    { "cornflowerblue", 0x6495ED }, { "dodgerblue", 0x1E90FF }, { "deepskyblue", 0x00BFFF },
    { "darkcyan", 0x008B8B }, { "goldenrod", 0xDAA520 }, { "orchid", 0xDA70D6 },
};

static int hexval(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c = lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* A number in [s, e): integer part and hundredths, and the unit after it. */
static int number(const char **sp, const char *e, long *hundredths)
{
    const char *s = *sp;
    long v = 0;
    int neg = 0, digits = 0, frac = 0;
    if (s < e && (*s == '-' || *s == '+'))
        neg = *s++ == '-';
    while (s < e && *s >= '0' && *s <= '9') {
        if (v < 10000000L)
            v = v * 10 + (*s - '0');
        s++;
        digits++;
    }
    v *= 100;
    if (s < e && *s == '.') {
        s++;
        while (s < e && *s >= '0' && *s <= '9') {
            if (frac < 2)
                v += (*s - '0') * (frac == 0 ? 10 : 1);
            frac++;
            digits++;
            s++;
        }
    }
    if (!digits)
        return 0;
    *hundredths = neg ? -v : v;
    *sp = s;
    return 1;
}

unsigned long css_color(const char *v, int len)
{
    const char *s = v, *e = v + len;
    int i, n;
    trim(&s, &e);
    if (s < e && *s == '#') {
        int d[8];
        s++;
        for (n = 0; s + n < e && n < 8 && hexval((unsigned char)s[n]) >= 0; n++)
            d[n] = hexval((unsigned char)s[n]);
        if (s + n != e && !is_space((unsigned char)s[n]))
            return CSS_NO_COLOR;
        if (n == 3 || n == 4)
            return (unsigned long)(d[0] * 17) << 16 | (unsigned long)(d[1] * 17) << 8 | (unsigned long)(d[2] * 17);
        if (n == 6 || n == 8)
            return (unsigned long)(d[0] * 16 + d[1]) << 16 | (unsigned long)(d[2] * 16 + d[3]) << 8 |
                   (unsigned long)(d[4] * 16 + d[5]);
        return CSS_NO_COLOR;
    }
    if (e - s > 4 && (ci_eq_n(s, "rgb(", 4) || ci_eq_n(s, "rgba(", 5))) {
        long c[4];
        int k;
        s = strchr(s, '(') + 1;
        for (k = 0; k < 3; k++) {
            s = skip_ws(s, e);
            if (!number(&s, e, &c[k]))
                return CSS_NO_COLOR;
            if (s < e && *s == '%') {
                c[k] = c[k] * 255 / 100;
                s++;
            }
            c[k] /= 100;
            if (c[k] < 0) c[k] = 0;
            if (c[k] > 255) c[k] = 255;
            s = skip_ws(s, e);
            if (s < e && (*s == ',' || *s == '/'))
                s++;
        }
        /* alpha: a nearly see-through colour is left out */
        s = skip_ws(s, e);
        if (s < e && number(&s, e, &c[3])) {
            if (s < e && *s == '%')
                c[3] /= 100;
            if (c[3] < 30)
                return CSS_NO_COLOR;
        }
        return (unsigned long)c[0] << 16 | (unsigned long)c[1] << 8 | (unsigned long)c[2];
    }
    for (i = 0; i < (int)(sizeof(named) / sizeof(named[0])); i++)
        if (word_is(s, e, named[i].name))
            return named[i].rgb;
    return CSS_NO_COLOR;
}

/* A font size in pixels (hundredths), or -1. */
static long font_px(const char *s, const char *e)
{
    static const struct { const char *w; long px; } kw[] = {
        { "xx-small", 9 }, { "x-small", 10 }, { "small", 13 }, { "medium", 16 }, { "large", 18 },
        { "x-large", 24 }, { "xx-large", 32 }, { "xxx-large", 48 }, { "smaller", 12 }, { "larger", 19 },
    };
    long v;
    int i;
    trim(&s, &e);
    for (i = 0; i < (int)(sizeof(kw) / sizeof(kw[0])); i++)
        if (word_is(s, e, kw[i].w))
            return kw[i].px * 100;
    if (!number(&s, e, &v) || v <= 0)
        return -1;
    if (word_is(s, e, "px"))
        return v;
    if (word_is(s, e, "pt"))
        return v * 4 / 3;
    if (word_is(s, e, "em") || word_is(s, e, "rem"))
        return v * 16;
    if (word_is(s, e, "%"))
        return v * 16 / 100;
    return -1;
}

static int size_class(long px100)
{
    if (px100 >= 2600) return CSS_SIZE_H1;
    if (px100 >= 2100) return CSS_SIZE_H2;
    if (px100 >= 1750) return CSS_SIZE_H3;
    if (px100 <= 1200) return CSS_SIZE_SMALL;
    return CSS_SIZE_NORMAL;
}

static int is_mono_family(const char *s, const char *e)
{
    static const char *const mono[] = { "monospace", "courier", "mono", "consolas", "monaco",
                                        "menlo", "fixed", "terminal", NULL };
    const char *p;
    int k;
    for (p = s; p < e; p++)
        for (k = 0; mono[k]; k++) {
            int n = (int)strlen(mono[k]);
            if (e - p >= n && ci_eq_n(p, mono[k], n))
                return 1;
        }
    return 0;
}

static int weight_bold(const char *s, const char *e, int *bold)
{
    long v;
    const char *t = s;
    if (word_is(s, e, "bold") || word_is(s, e, "bolder")) { *bold = 1; return 1; }
    if (word_is(s, e, "normal") || word_is(s, e, "lighter")) { *bold = 0; return 1; }
    if (number(&t, e, &v) && t == e) { *bold = v >= 60000; return 1; }
    return 0;
}

/* One declaration into st. */
static void declare(CssStyle *st, const char *n, const char *ne, const char *v, const char *ve)
{
    int b;
    if (word_is(n, ne, "display")) {
        if (word_is(v, ve, "none"))
            st->display = CSS_DISPLAY_NONE;
        else if (word_is(v, ve, "inline") || word_is(v, ve, "inline-block") || word_is(v, ve, "inline-flex"))
            st->display = CSS_DISPLAY_INLINE;
        else if (word_is(v, ve, "flex"))
            st->display = CSS_DISPLAY_FLEX;
        else if (word_is(v, ve, "grid") || word_is(v, ve, "inline-grid"))
            st->display = CSS_DISPLAY_GRID;
        else if (!word_is(v, ve, "contents") && !word_is(v, ve, "inherit"))
            st->display = CSS_DISPLAY_BLOCK;
    } else if (word_is(n, ne, "list-style-type") || word_is(n, ne, "list-style")) {
        const char *p;
        st->list_none = 0;
        for (p = v; p + 4 <= ve; p++)
            if (ci_eq_n(p, "none", 4) && (p == v || p[-1] == ' ') && (p + 4 == ve || p[4] == ' ' || p[4] == '!'))
                st->list_none = 1;
    } else if (word_is(n, ne, "flex-direction")) {
        st->flex_column = word_is(v, ve, "column") || word_is(v, ve, "column-reverse");
    } else if (word_is(n, ne, "flex-flow")) {
        const char *p;
        st->flex_column = 0;
        for (p = v; p + 6 <= ve; p++)
            if (ci_eq_n(p, "column", 6))
                st->flex_column = 1;
    } else if (word_is(n, ne, "visibility")) {
        st->hidden = word_is(v, ve, "hidden") || word_is(v, ve, "collapse");
    } else if (word_is(n, ne, "color")) {
        unsigned long c = css_color(v, (int)(ve - v));
        if (c != CSS_NO_COLOR)
            st->color = c;
    } else if (word_is(n, ne, "background-color")) {
        unsigned long c = css_color(v, (int)(ve - v));
        if (c != CSS_NO_COLOR)
            st->background = c;
    } else if (word_is(n, ne, "background")) {
        take_url(st, v, ve);
        /* the first word that is a colour */
        const char *t = v;
        while (t < ve) {
            const char *we = t;
            unsigned long c;
            int depth = 0;
            while (we < ve && (depth || !is_space((unsigned char)*we))) {
                if (*we == '(') depth++;
                if (*we == ')') depth--;
                we++;
            }
            if ((c = css_color(t, (int)(we - t))) != CSS_NO_COLOR) {
                st->background = c;
                break;
            }
            t = skip_ws(we, ve);
        }
    } else if (word_is(n, ne, "font-weight")) {
        if (weight_bold(v, ve, &b))
            st->bold = (signed char)b;
    } else if (word_is(n, ne, "font-style")) {
        if (word_is(v, ve, "italic") || word_is(v, ve, "oblique"))
            st->italic = 1;
        else if (word_is(v, ve, "normal"))
            st->italic = 0;
    } else if (word_is(n, ne, "font-family")) {
        st->fixed = (signed char)is_mono_family(v, ve);
    } else if (word_is(n, ne, "font-size")) {
        long px = font_px(v, ve);
        if (px > 0)
            st->size = (signed char)size_class(px);
    } else if (word_is(n, ne, "font")) {
        /* [style] [weight] size[/line-height] family */
        const char *t = v;
        while (t < ve) {
            const char *we = t;
            long px;
            while (we < ve && !is_space((unsigned char)*we) && *we != '/' && *we != ',')
                we++;
            if (word_is(t, we, "italic") || word_is(t, we, "oblique"))
                st->italic = 1;
            else if (weight_bold(t, we, &b) && !(t[0] >= '0' && t[0] <= '9' && we < ve && *we == '/'))
                st->bold = (signed char)b;
            else if ((px = font_px(t, we)) > 0) {
                st->size = (signed char)size_class(px);
                st->fixed = (signed char)is_mono_family(we, ve);
                break;
            }
            t = skip_ws(we, ve);
            while (t < ve && (*t == '/' || *t == ','))
                t++;
        }
    } else if (word_is(n, ne, "text-align")) {
        if (word_is(v, ve, "center") || word_is(v, ve, "-webkit-center"))
            st->align = 1;
        else if (word_is(v, ve, "right") || word_is(v, ve, "end"))
            st->align = 2;
        else if (word_is(v, ve, "left") || word_is(v, ve, "start") || word_is(v, ve, "justify"))
            st->align = 0;
    } else if (word_is(n, ne, "text-decoration") || word_is(n, ne, "text-decoration-line")) {
        const char *p;
        st->underline = 0;
        for (p = v; p + 9 <= ve; p++)
            if (ci_eq_n(p, "underline", 9))
                st->underline = 1;
    } else if (word_is(n, ne, "grid-template-columns")) {
        /* count the columns: words at the top level, repeat(N, ...) as N
           times its words; repeat(auto-fill/auto-fit, ...) can't be counted */
        const char *q = v;
        int cols = 0, depth = 0;
        while (q < ve && cols < 64) {
            while (q < ve && (*q == ' ' || *q == '\t'))
                q++;
            if (q >= ve)
                break;
            if (ve - q > 7 && ci_eq_n(q, "repeat(", 7)) {
                const char *r = q + 7, *c;
                long times;
                int words = 0, d2 = 0;
                while (r < ve && *r == ' ')
                    r++;
                if (!number(&r, ve, &times) || times <= 0) {
                    cols = 0;
                    break;                /* auto-fill, auto-fit */
                }
                for (c = r; c < ve && *c != ','; c++)
                    ;
                for (c = c < ve ? c + 1 : c; c < ve; c++) {
                    if (*c == '(') d2++;
                    else if (*c == ')') { if (d2-- == 0) break; }
                    else if (*c != ' ' && (c[-1] == ' ' || c[-1] == ',') && d2 == 0) words++;
                }
                cols += (int)(times / 100) * (words ? words : 1);
                q = c < ve ? c + 1 : c;
                continue;
            }
            if (*q == '[') {              /* a line name */
                while (q < ve && *q != ']') q++;
                q++;
                continue;
            }
            cols++;
            for (depth = 0; q < ve && (depth || (*q != ' ' && *q != '\t')); q++) {
                if (*q == '(') depth++;
                else if (*q == ')') depth--;
            }
        }
        if (word_is(v, ve, "none"))
            cols = 1;
        st->grid_cols = (signed char)(cols > 64 ? 64 : cols);
    } else if (word_is(n, ne, "position")) {
        if (word_is(v, ve, "absolute")) st->position = CSS_POS_ABSOLUTE;
        else if (word_is(v, ve, "fixed")) st->position = CSS_POS_FIXED;
        else if (word_is(v, ve, "relative")) st->position = CSS_POS_RELATIVE;
        else if (word_is(v, ve, "sticky") || word_is(v, ve, "-webkit-sticky")) st->position = CSS_POS_STICKY;
        else if (word_is(v, ve, "static")) st->position = CSS_POS_STATIC;
    } else if (word_is(n, ne, "top")) {
        st->off[0] = off_length(v, ve);
    } else if (word_is(n, ne, "right")) {
        st->off[1] = off_length(v, ve);
    } else if (word_is(n, ne, "bottom")) {
        st->off[2] = off_length(v, ve);
    } else if (word_is(n, ne, "left")) {
        st->off[3] = off_length(v, ve);
    } else if (word_is(n, ne, "clip") || word_is(n, ne, "clip-path")) {
        st->clipped = (ve - v >= 5 && (ci_eq_n(v, "rect(", 5) || ci_eq_n(v, "inset", 5))) ? 1 : 0;
    } else if (word_is(n, ne, "background-image")) {
        take_url(st, v, ve);
    } else if (word_is(n, ne, "margin") || word_is(n, ne, "padding")) {
        box_shorthand(st, *n == 'm' || *n == 'M' ? CSS_MT : CSS_PT, v, ve);
    } else if (ne - n > 7 && (ci_eq_n(n, "margin-", 7) || (ne - n > 8 && ci_eq_n(n, "padding-", 8)))) {
        int m = ci_eq_n(n, "margin-", 7), side = -1;
        const char *sd = n + (m ? 7 : 8), *p = v;
        if (word_is(sd, ne, "top")) side = 0;
        else if (word_is(sd, ne, "right")) side = 1;
        else if (word_is(sd, ne, "bottom")) side = 2;
        else if (word_is(sd, ne, "left")) side = 3;
        if (side >= 0)
            st->box[(m ? CSS_MT : CSS_PT) + side] = box_length(&p, ve, m);
    } else if (word_is(n, ne, "max-width")) {
        long w;
        const char *t = v;
        if (number(&t, ve, &w) && w > 0) {
            if (word_is(t, ve, "%") && w <= 10000) {
                st->max_width = (short)(w / 100);
                st->max_width_pct = 1;
            } else if (word_is(t, ve, "px") && w < 400000) {
                st->max_width = (short)(w / 100);
                st->max_width_pct = 0;
            } else if ((word_is(t, ve, "em") || word_is(t, ve, "rem")) && w < 40000) {
                st->max_width = (short)(w * CSS_EM_PX / 100);
                st->max_width_pct = 0;
            }
        }
    } else if (word_is(n, ne, "width")) {
        long w;
        const char *t = v;
        if (number(&t, ve, &w) && w > 0) {
            if (word_is(t, ve, "%") && w <= 10000) {
                st->width = (short)(w / 100);
                st->width_pct = 1;
            } else if (word_is(t, ve, "px") && w < 400000) {
                st->width = (short)(w / 100);
                st->width_pct = 0;
            } else if ((word_is(t, ve, "em") || word_is(t, ve, "rem")) && w < 40000) {
                st->width = (short)(w * CSS_EM_PX / 100);
                st->width_pct = 0;
            }
        }
    } else if (word_is(n, ne, "float")) {
        if (word_is(v, ve, "left") || word_is(v, ve, "inline-start"))
            st->floating = CSS_FLOAT_LEFT;
        else if (word_is(v, ve, "right") || word_is(v, ve, "inline-end"))
            st->floating = CSS_FLOAT_RIGHT;
        else if (word_is(v, ve, "none"))
            st->floating = CSS_FLOAT_NONE;
    } else if (word_is(n, ne, "clear")) {
        if (word_is(v, ve, "both"))
            st->clear = CSS_CLEAR_LEFT | CSS_CLEAR_RIGHT;
        else if (word_is(v, ve, "left"))
            st->clear = CSS_CLEAR_LEFT;
        else if (word_is(v, ve, "right"))
            st->clear = CSS_CLEAR_RIGHT;
        else if (word_is(v, ve, "none"))
            st->clear = 0;
    } else if (word_is(n, ne, "white-space")) {
        st->nowrap = word_is(v, ve, "nowrap") || word_is(v, ve, "pre");
    }
}

/* A declaration block; !important ones go to imp (and *has_imp is set). */
static void parse_decls(const char *s, const char *e, CssStyle *norm, CssStyle *imp, int *has_imp)
{
    while (s < e) {
        const char *de = find_top(s, e, ";"), *colon, *n, *ne, *v, *ve;
        n = s;
        colon = find_top(s, de, ":");
        s = de < e ? de + 1 : e;
        if (colon >= de)
            continue;
        ne = colon;
        v = colon + 1;
        ve = de;
        trim(&n, &ne);
        trim(&v, &ve);
        if (ve - v >= 10) {
            const char *bang = ve - 10;
            while (bang > v && *bang != '!')
                bang--;
            if (*bang == '!') {
                const char *w = skip_ws(bang + 1, ve);
                if (word_is(w, ve, "important")) {
                    ve = bang;
                    trim(&v, &ve);
                    declare(imp, n, ne, v, ve);
                    *has_imp = 1;
                    continue;
                }
            }
        }
        declare(norm, n, ne, v, ve);
    }
}

/* ---- selectors ---- */

/* An identifier at s (escapes are kept as they are). */
static const char *ident_end(const char *s, const char *e)
{
    while (s < e && is_ident((unsigned char)*s)) {
        if (*s == '\\' && s + 1 < e)
            s++;
        s++;
    }
    return s;
}

/* Compile one selector; returns 0 if it can't be used. */
static int add_selector(CssSheet *sh, const char *s, const char *e, int decl, long extra, int order)
{
    Compound c[MAX_COMPOUNDS];
    int n = 0, i, comb = 0;
    long ids = 0, classes = 0, tags = 0;
    Rule *r;
    char kind;
    long key;
    unsigned h;
    const char *ks;

    trim(&s, &e);
    if (s >= e)
        return 0;
    while (s < e) {
        Compound *cp;
        int any = 0;
        s = skip_ws(s, e);
        if (s < e && *s == '>') {
            comb = 2;
            s = skip_ws(s + 1, e);
        }
        if (s >= e)
            return 0;
        if (*s == '+' || *s == '~' || *s == '|')
            return 0;
        if (n == MAX_COMPOUNDS)
            return 0;
        cp = &c[n];
        cp->tag = cp->id = -1;
        cp->ncls = 0;
        cp->comb = 0;
        cp->root = 0;
        cp->nattr = 0;
        if (n > 0)
            c[n - 1].comb = (unsigned char)(comb ? comb : 1);
        comb = 0;
        if (*s == '*') {
            s++;
            any = 1;
        } else if (is_ident((unsigned char)*s)) {
            const char *t = ident_end(s, e);
            cp->tag = pool_add(sh, s, (int)(t - s), 1);
            tags++;
            s = t;
            any = 1;
        }
        while (s < e && (*s == '.' || *s == '#' || *s == ':' || *s == '[')) {
            if (*s == '[') {
                /* [name], [name=value], [name~=value]... */
                const char *t, *ns, *ne, *v = NULL, *ve = NULL;
                char op = 0;
                if (cp->nattr == MAX_ATTRS)
                    return 0;
                ns = skip_ws(s + 1, e);
                ne = ident_end(ns, e);
                if (ne == ns)
                    return 0;
                t = skip_ws(ne, e);
                if (t < e && *t == '=') {
                    op = '=';
                    t++;
                } else if (t + 1 < e && t[1] == '=' && (*t == '~' || *t == '^' || *t == '$' ||
                                                      *t == '*' || *t == '|')) {
                    op = *t;
                    t += 2;
                } else if (t >= e || *t != ']') {
                    return 0;
                }
                if (op) {
                    t = skip_ws(t, e);
                    if (t < e && (*t == '"' || *t == '\'')) {
                        char q = *t++;
                        v = t;
                        while (t < e && *t != q)
                            t++;
                        if (t >= e)
                            return 0;
                        ve = t++;
                    } else {
                        v = t;
                        t = ident_end(t, e);
                        ve = t;
                        if (v == ve)
                            return 0;
                    }
                    t = skip_ws(t, e);
                    if (t < e && (*t == 'i' || *t == 'I' || *t == 's' || *t == 'S'))
                        t = skip_ws(t + 1, e);   /* case flag: values compared as written */
                }
                if (t >= e || *t != ']')
                    return 0;
                cp->attr[cp->nattr].name = pool_add(sh, ns, (int)(ne - ns), 1);
                cp->attr[cp->nattr].value = op ? pool_add(sh, v, (int)(ve - v), 0) : -1;
                cp->attr[cp->nattr].op = op;
                cp->nattr++;
                classes++;
                s = t + 1;
                any = 1;
                continue;
            }
            if (*s == '.' || *s == '#') {
                char k = *s++;
                const char *t = ident_end(s, e);
                if (t == s)
                    return 0;
                if (k == '#') {
                    cp->id = pool_add(sh, s, (int)(t - s), 0);
                    ids++;
                } else {
                    if (cp->ncls == MAX_CLASSES)
                        return 0;
                    cp->cls[cp->ncls++] = pool_add(sh, s, (int)(t - s), 0);
                    classes++;
                }
                s = t;
            } else {
                const char *t;
                s++;
                if (s < e && *s == ':')
                    return 0;                   /* ::before and other pseudo-elements */
                t = ident_end(s, e);
                if (word_is(s, t, "link") || word_is(s, t, "visited") || word_is(s, t, "any-link") ||
                    word_is(s, t, "-webkit-any-link")) {
                    classes++;
                } else if (word_is(s, t, "root")) {
                    cp->root = 1;
                    classes++;
                } else {
                    return 0;                   /* :hover, :first-child, :not()... */
                }
                s = t;
            }
            any = 1;
        }
        if (!any)
            return 0;
        n++;
        if (s < e && !is_space((unsigned char)*s) && *s != '>')
            return 0;                           /* something we don't know */
    }
    if (!n || sh->failed)
        return 0;

    /* store rightmost first */
    if (!(sh->comps = grow(sh, sh->comps, &sh->comps_cap, sh->ncomps + n, sizeof(Compound))) ||
        !(sh->rules = grow(sh, sh->rules, &sh->rules_cap, sh->nrules, sizeof(Rule))))
        return 0;
    for (i = 0; i < n; i++)
        sh->comps[sh->ncomps + i] = c[n - 1 - i];
    /* comb now describes the link to the compound on the left: shift it */
    for (i = 0; i < n; i++)
        sh->comps[sh->ncomps + i].comb = i + 1 < n ? c[n - 2 - i].comb : 0;
    r = &sh->rules[sh->nrules];
    r->first = sh->ncomps;
    r->n = (unsigned char)n;
    r->spec = ids * 10000 + classes * 100 + tags + extra;
    r->order = order;
    r->decl = decl;

    /* bucket by the rightmost compound's id, else first class, else tag */
    {
        const Compound *rc = &sh->comps[sh->ncomps];
        if (rc->id >= 0) {
            kind = '#';
            key = rc->id;
        } else if (rc->ncls) {
            kind = '.';
            key = rc->cls[0];
        } else if (rc->tag >= 0) {
            kind = 't';
            key = rc->tag;
        } else {
            kind = '*';
            key = -1;
        }
    }
    ks = key >= 0 ? sh->pool + key : "";
    h = hash_key(kind, ks, (int)strlen(ks));
    r->next = sh->head[h];
    sh->head[h] = sh->nrules;
    sh->ncomps += n;
    sh->nrules++;
    return 1;
}

/* ---- @media ---- */

static int media_true(const char *s, const char *e, int width)
{
    /* comma-separated queries: any true */
    while (s < e) {
        const char *qe = find_top(s, e, ","), *p = s;
        int ok = 1;
        s = qe < e ? qe + 1 : e;
        while (p < qe && ok) {
            const char *we;
            p = skip_ws(p, qe);
            if (p >= qe)
                break;
            if (*p == '(') {
                const char *close = find_top(p + 1, qe, ")"), *colon, *n, *ne, *v, *ve;
                long px;
                n = p + 1;
                colon = find_top(n, close, ":");
                p = close < qe ? close + 1 : qe;
                if (colon >= close) {
                    ok = 0;                     /* (color), (hover)... */
                    break;
                }
                ne = colon;
                v = colon + 1;
                ve = close;
                trim(&n, &ne);
                trim(&v, &ve);
                if (word_is(n, ne, "min-width") || word_is(n, ne, "max-width")) {
                    const char *t = v;
                    if (!number(&t, ve, &px)) {
                        ok = 0;
                        break;
                    }
                    if (word_is(t, ve, "em") || word_is(t, ve, "rem"))
                        px *= 16;
                    px /= 100;
                    ok = word_is(n, ne, "min-width") ? width >= px : width <= px;
                } else if (word_is(n, ne, "orientation")) {
                    ok = word_is(v, ve, "landscape");
                } else if (word_is(n, ne, "prefers-reduced-motion")) {
                    ok = 1;
                } else {
                    ok = 0;
                }
                continue;
            }
            we = p;
            while (we < qe && !is_space((unsigned char)*we) && *we != '(')
                we++;
            if (word_is(p, we, "only") || word_is(p, we, "and") || word_is(p, we, "screen") ||
                word_is(p, we, "all"))
                ;
            else
                ok = 0;                         /* print, not, speech... */
            p = we;
        }
        if (ok)
            return 1;
    }
    return 0;
}

/* ---- sheet ---- */

static void parse_rules(CssSheet *sh, const char *s, const char *e, int *order, int depth)
{
    while (s < e && !sh->failed) {
        const char *brace, *close, *sel;
        int decl, has_imp = 0;
        CssStyle norm, imp;

        s = skip_ws(s, e);
        if (s >= e)
            break;
        if (*s == '}') {
            s++;
            continue;
        }
        if (*s == '@') {
            const char *name = s + 1, *ne = ident_end(name, e), *stop = find_top(ne, e, ";{");
            if (stop >= e)
                break;
            if (*stop == ';') {
                s = stop + 1;
                continue;
            }
            close = find_close(stop + 1, e);
            if (depth < 4 && ((word_is(name, ne, "media") && media_true(ne, stop, sh->view_width)) ||
                              word_is(name, ne, "supports") || word_is(name, ne, "layer")))
                parse_rules(sh, stop + 1, close, order, depth + 1);
            s = close < e ? close + 1 : e;
            continue;
        }
        brace = find_top(s, e, "{}");
        if (brace >= e)
            break;
        if (*brace == '}') {                    /* a stray block end */
            s = brace + 1;
            continue;
        }
        close = find_close(brace + 1, e);
        sel = s;
        s = close < e ? close + 1 : e;

        css_style_init(&norm);
        css_style_init(&imp);
        parse_decls(brace + 1, close, &norm, &imp, &has_imp);
        if (!(sh->decls = grow(sh, sh->decls, &sh->decls_cap, sh->ndecls + 2, sizeof(CssStyle))))
            break;
        decl = sh->ndecls;
        sh->decls[sh->ndecls++] = norm;
        if (has_imp)
            sh->decls[sh->ndecls++] = imp;
        while (sel < brace) {
            const char *ce = find_top(sel, brace, ",");
            add_selector(sh, sel, ce, decl, 0, *order);
            if (has_imp)
                add_selector(sh, sel, ce, decl + 1, IMPORTANT, *order);
            (*order)++;
            sel = ce < brace ? ce + 1 : brace;
        }
    }
}

CssSheet *css_parse(const char *text, long len, int view_width)
{
    CssSheet *sh = calloc(1, sizeof(CssSheet));
    int order = 0, i;
    if (!sh)
        return NULL;
    for (i = 0; i < HASH_SIZE; i++)
        sh->head[i] = -1;
    sh->view_width = view_width;
    if (text && len > 0) {
        url_sheet = sh;
        parse_rules(sh, text, text + len, &order, 0);
        url_sheet = NULL;
    }
    return sh;
}

void css_free(CssSheet *sh)
{
    if (!sh)
        return;
    free(sh->pool);
    free(sh->comps);
    free(sh->rules);
    free(sh->decls);
    free(sh);
}

int css_rule_count(const CssSheet *sh)
{
    return sh ? sh->nrules : 0;
}

/* ---- matching ---- */

static int has_class(const char *classes, const char *name)
{
    size_t n = strlen(name);
    const char *p = classes;
    if (!classes)
        return 0;
    while (*p) {
        const char *w;
        while (*p && is_space((unsigned char)*p))
            p++;
        w = p;
        while (*p && !is_space((unsigned char)*p))
            p++;
        if ((size_t)(p - w) == n && memcmp(w, name, n) == 0)
            return 1;
    }
    return 0;
}

/* The value of attribute 'name' in an element's attribute text: 1 and
   the value in buf (empty for a bare name), or 0 if it isn't there. */
static int elem_attr(const CssElem *el, const char *name, char *buf, int size)
{
    const char *s = el->attrs, *e;
    size_t nl = strlen(name);
    if (!s)
        return 0;
    e = s + el->attrs_len;
    while (s < e) {
        const char *ns, *ne, *v = s, *ve = s;
        while (s < e && (is_space((unsigned char)*s) || *s == '/'))
            s++;
        ns = s;
        while (s < e && !is_space((unsigned char)*s) && *s != '=' && *s != '/' && *s != '>')
            s++;
        ne = s;
        if (ne == ns) {
            s++;
            continue;
        }
        while (s < e && is_space((unsigned char)*s))
            s++;
        if (s < e && *s == '=') {
            s++;
            while (s < e && is_space((unsigned char)*s))
                s++;
            if (s < e && (*s == '"' || *s == '\'')) {
                char q = *s++;
                v = s;
                while (s < e && *s != q)
                    s++;
                ve = s;
                if (s < e)
                    s++;
            } else {
                v = s;
                while (s < e && !is_space((unsigned char)*s) && *s != '>')
                    s++;
                ve = s;
            }
        }
        if ((size_t)(ne - ns) == nl && ci_eq_n(ns, name, (int)nl)) {
            int n = (int)(ve - v) < size - 1 ? (int)(ve - v) : size - 1;
            memcpy(buf, v, (size_t)n);
            buf[n] = '\0';
            return 1;
        }
    }
    return 0;
}

static int attr_matches(const CssElem *el, const char *name, char op, const char *want)
{
    static char v[512];
    size_t vl, wl;
    if (!elem_attr(el, name, v, sizeof(v)))
        return 0;
    if (!op)
        return 1;
    vl = strlen(v);
    wl = strlen(want);
    switch (op) {
    case '=': return strcmp(v, want) == 0;
    case '^': return wl > 0 && strncmp(v, want, wl) == 0;
    case '$': return wl > 0 && vl >= wl && strcmp(v + vl - wl, want) == 0;
    case '*': return wl > 0 && strstr(v, want) != NULL;
    case '|': return strcmp(v, want) == 0 || (strncmp(v, want, wl) == 0 && v[wl] == '-');
    case '~': {
        const char *p = v;
        if (!wl)
            return 0;
        while (*p) {
            const char *q;
            while (*p && is_space((unsigned char)*p))
                p++;
            q = p;
            while (*q && !is_space((unsigned char)*q))
                q++;
            if ((size_t)(q - p) == wl && strncmp(p, want, wl) == 0)
                return 1;
            p = q;
        }
        return 0;
    }
    }
    return 0;
}

static int match_compound(const CssSheet *sh, const Compound *c, const CssElem *el)
{
    int i;
    for (i = 0; i < c->nattr; i++)
        if (!attr_matches(el, sh->pool + c->attr[i].name, c->attr[i].op,
                          c->attr[i].value >= 0 ? sh->pool + c->attr[i].value : ""))
            return 0;
    if (c->tag >= 0 && strcmp(sh->pool + c->tag, el->tag) != 0)
        return 0;
    if (c->id >= 0 && (!el->id || strcmp(sh->pool + c->id, el->id) != 0))
        return 0;
    for (i = 0; i < c->ncls; i++)
        if (!has_class(el->classes, sh->pool + c->cls[i]))
            return 0;
    if (c->root && strcmp(el->tag, "html") != 0)
        return 0;
    return 1;
}

/* Compound ci of rule r matched element k: do the ones to its left? */
static int match_from(const CssSheet *sh, const Rule *r, int ci, const CssElem *chain, int k)
{
    const Compound *c = &sh->comps[r->first + ci];
    int j;
    if (ci == r->n - 1)
        return 1;
    if (c->comb == 2)
        return k > 0 && match_compound(sh, c + 1, &chain[k - 1]) && match_from(sh, r, ci + 1, chain, k - 1);
    for (j = k - 1; j >= 0; j--)
        if (match_compound(sh, c + 1, &chain[j]) && match_from(sh, r, ci + 1, chain, j))
            return 1;
    return 0;
}

static void merge(CssStyle *o, const CssStyle *s)
{
    if (s->display != CSS_UNSET) o->display = s->display;
    if (s->hidden != CSS_UNSET) o->hidden = s->hidden;
    if (s->bold != CSS_UNSET) o->bold = s->bold;
    if (s->italic != CSS_UNSET) o->italic = s->italic;
    if (s->fixed != CSS_UNSET) o->fixed = s->fixed;
    if (s->underline != CSS_UNSET) o->underline = s->underline;
    if (s->size != CSS_UNSET) o->size = s->size;
    if (s->align != CSS_UNSET) o->align = s->align;
    if (s->nowrap != CSS_UNSET) o->nowrap = s->nowrap;
    if (s->floating != CSS_UNSET) o->floating = s->floating;
    if (s->clear != CSS_UNSET) o->clear = s->clear;
    if (s->flex_column != CSS_UNSET) o->flex_column = s->flex_column;
    if (s->list_none != CSS_UNSET) o->list_none = s->list_none;
    if (s->color != CSS_NO_COLOR) o->color = s->color;
    if (s->background != CSS_NO_COLOR) o->background = s->background;
    if (s->width != CSS_UNSET) {
        o->width = s->width;
        o->width_pct = s->width_pct;
    }
    for (int i = 0; i < 8; i++)
        if (s->box[i] != CSS_UNSET)
            o->box[i] = s->box[i];
    if (s->bg_url != CSS_URL_UNSET)
        o->bg_url = s->bg_url;
    if (s->position != CSS_UNSET) o->position = s->position;
    if (s->grid_cols != CSS_UNSET) o->grid_cols = s->grid_cols;
    if (s->clipped != CSS_UNSET) o->clipped = s->clipped;
    for (int i = 0; i < 4; i++)
        if (s->off[i] != CSS_OFF_UNSET)
            o->off[i] = s->off[i];
    if (s->max_width != CSS_UNSET) {
        o->max_width = s->max_width;
        o->max_width_pct = s->max_width_pct;
    }
}

static int match_count;
static int matches[MAX_MATCHES];

static void collect(const CssSheet *sh, char kind, const char *key, const CssElem *chain, int depth)
{
    unsigned h = hash_key(kind, key, (int)strlen(key));
    int ri;
    for (ri = sh->head[h]; ri >= 0; ri = sh->rules[ri].next) {
        const Rule *r = &sh->rules[ri];
        const Compound *rc = &sh->comps[r->first];
        int k;
        /* the bucket may hold others with the same hash */
        if (kind == '#' && (rc->id < 0 || strcmp(sh->pool + rc->id, key) != 0))
            continue;
        if (kind == '.' && (rc->id >= 0 || !rc->ncls || strcmp(sh->pool + rc->cls[0], key) != 0))
            continue;
        if (kind == 't' && (rc->id >= 0 || rc->ncls || rc->tag < 0 || strcmp(sh->pool + rc->tag, key) != 0))
            continue;
        if (kind == '*' && (rc->id >= 0 || rc->ncls || rc->tag >= 0))
            continue;
        if (!match_compound(sh, rc, &chain[depth - 1]) || !match_from(sh, r, 0, chain, depth - 1))
            continue;
        for (k = 0; k < match_count; k++)
            if (matches[k] == ri)
                break;
        if (k == match_count && match_count < MAX_MATCHES)
            matches[match_count++] = ri;
    }
}

void css_compute(const CssSheet *sh, const CssElem *chain, int depth,
                 const char *inline_style, CssStyle *out)
{
    CssStyle norm, imp;
    int has_imp = 0, i, j;

    css_style_init(out);
    css_style_init(&norm);
    css_style_init(&imp);
    if (inline_style && *inline_style)
        parse_decls(inline_style, inline_style + strlen(inline_style), &norm, &imp, &has_imp);
    match_count = 0;
    if (sh && sh->nrules && depth > 0) {
        const CssElem *el = &chain[depth - 1];
        collect(sh, '*', "", chain, depth);
        collect(sh, 't', el->tag, chain, depth);
        if (el->id && *el->id)
            collect(sh, '#', el->id, chain, depth);
        if (el->classes) {
            const char *p = el->classes;
            char name[64];
            while (*p) {
                const char *w;
                while (*p && is_space((unsigned char)*p))
                    p++;
                w = p;
                while (*p && !is_space((unsigned char)*p))
                    p++;
                if (p > w && p - w < (long)sizeof(name)) {
                    memcpy(name, w, (size_t)(p - w));
                    name[p - w] = '\0';
                    collect(sh, '.', name, chain, depth);
                }
            }
        }
        /* cascade order: specificity (important last), then source order */
        for (i = 1; i < match_count; i++) {
            int m = matches[i];
            const Rule *rm = &sh->rules[m];
            for (j = i - 1; j >= 0; j--) {
                const Rule *rj = &sh->rules[matches[j]];
                if (rj->spec < rm->spec || (rj->spec == rm->spec && rj->order <= rm->order))
                    break;
                matches[j + 1] = matches[j];
            }
            matches[j + 1] = m;
        }
    }
    /* sheet rules, the style attribute, then the sheets' !important ones */
    for (i = 0; i < match_count && sh->rules[matches[i]].spec < IMPORTANT; i++)
        merge(out, &sh->decls[sh->rules[matches[i]].decl]);
    merge(out, &norm);
    for (; i < match_count; i++)
        merge(out, &sh->decls[sh->rules[matches[i]].decl]);
    merge(out, &imp);
}
