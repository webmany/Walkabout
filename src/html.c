/* A forgiving HTML parser: tag soup in, a flat list of styled items out. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "html.h"
#include "text.h"
#include "css.h"

#define MAX_NEST  16
#define WORD_MAX  512
#define MAX_TABLES 12
#define URL_MAX_ATTR 1024
#define MAX_ELEMS 64

/* An open element, for CSS: what selectors match against, and what its
   style changed (put back when it closes). */
typedef struct {
    char tag[16];
    char id[32];
    char classes[96];
    char attrs[160];             /* its attributes as written (cut short), for [attr] selectors */
    unsigned char in_hidden;     /* it, or one around it, is not shown */
    unsigned char own_hidden;    /* it made the page hidden from here */
    unsigned char skip;          /* its tags aren't acted on (display: inline on a block) */
    unsigned char made_block;    /* display: block on an inline element */
    unsigned char has_bg;        /* it started a background (IT_BG_START) */
    unsigned char has_float;     /* it started a float (IT_FLOAT_START) */
    unsigned char positioned;    /* CSS position other than static */
    unsigned char flex_level;    /* a flex row: the table it opened (ntables then), else 0 */
    unsigned char grid_cols;     /* a grid laid out as that table: columns (0: one row) */
    short grid_n;                /* its items so far */
    unsigned char flex_item;     /* a child of a flex row: it opened a cell */
    signed char saved_no_bullets; /* list-style it replaced, or -1 if it set none */
    signed char bold, italic, fixed, underline, size;     /* CSS, or CSS_UNSET */
    short saved_ncolors;         /* -1 if it set no colour */
    short saved_naligns;         /* -1 if it set no alignment */
} Elem;

/* Case-insensitive compare (libnix may lack strcasecmp). */
static int ci_eq(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int ci_prefix(const char *s, const char *prefix, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)prefix[i]))
            return 0;
    return 1;
}

typedef struct {
    Doc *doc;
    int bold, italic, underline, fixed, pre, small, big;
    int heading;                 /* 0 or 1..6 */
    int link;                    /* current link index or -1 */
    unsigned long colors[MAX_NEST];
    int ncolors;
    int aligns[MAX_NEST];
    int naligns;
    int para_align;              /* -1 if the paragraph has no align= */
    int indent, dd;
    unsigned char bg_css;        /* CSS chose the page's background picture (or none) */
    struct { int ordered, counter; } lists[MAX_NEST];
    int nlists;
    int pending_space;           /* whitespace seen since the last word */
    int at_line_start;           /* nothing on the line yet */
    int pre_skip_nl;             /* drop a newline right after <pre> */
    int column;                  /* column inside <pre>, for tabs */
    char word[WORD_MAX];
    int wlen;
    int failed;                  /* out of memory */
    struct {                     /* open tables, innermost last */
        int in_row, in_cell;
        unsigned char row_align, row_valign;
        unsigned long row_bg, table_bg;
        /* state saved at the start of the cell, put back at its end */
        int naligns, bold, ncolors, nlists, para_align, indent, dd, heading;
    } tables[MAX_TABLES];
    int ntables;
    int in_structure;            /* adding a table item (no implicit cell) */
    int no_bullets;              /* list-style: none in force (inherited) */
    int form;                    /* the open <form>, or -1 */
    int frameset;                /* the open <frameset>, or -1 */
    long map;                    /* the open <map>'s name, or -1 */
    /* CSS */
    const CssSheet *css;
    int view_width;
    signed char void_float;      /* CSS float of the void tag (img) being read, or CSS_UNSET */
    Elem elems[MAX_ELEMS];
    int nelems;
    int hidden;                  /* inside display: none */
    signed char eff_bold, eff_italic, eff_fixed, eff_underline, eff_size;   /* or CSS_UNSET */
} Parser;

/* ------------------------------------------------------------------ */
/* Doc building                                                        */

static long pool_add(Parser *p, const char *s, long n)
{
    Doc *d = p->doc;
    long at;
    if (d->pool_len + n + 1 > d->pool_cap) {
        long ncap = d->pool_cap ? d->pool_cap : 4096;
        char *np;
        while (d->pool_len + n + 1 > ncap)
            ncap *= 2;
        np = realloc(d->pool, (size_t)ncap);
        if (!np) {
            p->failed = 1;
            return 0;
        }
        d->pool = np;
        d->pool_cap = ncap;
    }
    at = d->pool_len;
    memcpy(d->pool + at, s, (size_t)n);
    d->pool[at + n] = '\0';
    d->pool_len += n + 1;
    return at;
}

static int cur_align(Parser *p)
{
    if (p->para_align >= 0)
        return p->para_align;
    /* deeper than MAX_NEST: the last one kept (pushes past it only count) */
    if (!p->naligns)
        return AL_LEFT;
    return p->aligns[(p->naligns < MAX_NEST ? p->naligns : MAX_NEST) - 1];
}

static int cur_size(Parser *p)
{
    switch (p->heading) {
    case 1: return SZ_H1;
    case 2: return SZ_H2;
    case 3: return SZ_H3;
    case 4: return SZ_NORMAL;
    case 5: case 6: return SZ_SMALL;
    }
    if (p->big) return SZ_H3;
    if (p->small) return SZ_SMALL;
    return SZ_NORMAL;
}

static void open_cell(Parser *p, const char *a, int alen, int header);

static DocItem *add_item(Parser *p, int type, const char *text, long len)
{
    Doc *d = p->doc;
    DocItem *it;
    int indent;

    if (p->failed)
        return NULL;
    if (p->ntables && !p->in_structure && !p->tables[p->ntables - 1].in_cell) {
        /* Content between cells: breaks and gaps are dropped, anything
           else goes in a cell of its own, as browsers of the time did. */
        if (type == IT_BLOCK || type == IT_BREAK || type == IT_BG_START || type == IT_BG_END)
            return NULL;
        open_cell(p, "", 0, 0);
    }
    if (d->nitems == d->items_cap) {
        long ncap = d->items_cap ? d->items_cap * 2 : 1024;
        DocItem *ni = realloc(d->items, (size_t)ncap * sizeof(DocItem));
        if (!ni) {
            p->failed = 1;
            return NULL;
        }
        d->items = ni;
        d->items_cap = ncap;
    }
    it = &d->items[d->nitems++];
    memset(it, 0, sizeof(*it));
    it->type = (unsigned char)type;
    it->style = (unsigned char)(((p->eff_bold != CSS_UNSET ? p->eff_bold : (p->bold || (p->heading && p->heading <= 6)))
                                     ? ST_BOLD : 0) |
                                ((p->eff_italic != CSS_UNSET ? p->eff_italic : p->italic) ? ST_ITALIC : 0) |
                                ((p->eff_underline != CSS_UNSET ? p->eff_underline : p->underline) ? ST_UNDERLINE : 0) |
                                ((p->eff_fixed != CSS_UNSET ? p->eff_fixed : (p->fixed || p->pre)) ? ST_FIXED : 0));
    it->size = (unsigned char)(p->eff_size != CSS_UNSET ? p->eff_size : cur_size(p));
    it->align = (unsigned char)cur_align(p);
    indent = p->indent + p->dd;
    it->indent = (unsigned char)(indent > 40 ? 40 : indent);
    it->link = (short)p->link;
    it->color = p->ncolors ? p->colors[p->ncolors - 1] : COLOR_DEFAULT;
    it->text = text ? pool_add(p, text, len) : 0;
    it->len = text ? len : 0;
    return it;
}

/* Emit the word being collected. */
static void flush_word(Parser *p)
{
    DocItem *it;
    if (p->wlen == 0)
        return;
    it = add_item(p, IT_TEXT, p->word, p->wlen);
    if (it)
        it->space = (unsigned char)(p->pending_space && !p->at_line_start);
    p->wlen = 0;
    p->pending_space = 0;
    p->at_line_start = 0;
}

static void add_char(Parser *p, char c)
{
    if (p->hidden)
        return;
    if (p->wlen == WORD_MAX - 1) {
        /* Very long word: emit what we have; the rest follows with no space,
           so the layout keeps the pieces together. */
        int saved = p->pending_space;
        flush_word(p);
        p->pending_space = 0;
        (void)saved;
    }
    p->word[p->wlen++] = c;
    p->column++;
}

static void block(Parser *p, int gap)
{
    Doc *d = p->doc;
    flush_word(p);
    p->pending_space = 0;
    p->at_line_start = 1;
    if (d->nitems && d->items[d->nitems - 1].type == IT_BLOCK) {
        DocItem *last = &d->items[d->nitems - 1];
        if (gap > last->space)
            last->space = (unsigned char)gap;
        return;
    }
    if (d->nitems == 0 || d->items[d->nitems - 1].type == IT_CELL)
        return;                     /* nothing above: no gap needed */
    {
        DocItem *it = add_item(p, IT_BLOCK, NULL, 0);
        if (it)
            it->space = (unsigned char)gap;
    }
}

static void line_break(Parser *p)
{
    flush_word(p);
    add_item(p, IT_BREAK, NULL, 0);
    p->pending_space = 0;
    p->at_line_start = 1;
    p->column = 0;
}

static void add_box(Parser *p, const char *text)
{
    DocItem *it;
    flush_word(p);
    it = add_item(p, IT_BOX, text, (long)strlen(text));
    if (it)
        it->space = (unsigned char)(p->pending_space && !p->at_line_start);
    p->pending_space = 0;
    p->at_line_start = 0;
}

static int get_attr(const char *a, int alen, const char *want, char *out, int outlen);
static void collapse_spaces(char *s);
static int parse_align(const char *a, int alen, int fallback);
static void push_align(Parser *p, int al);

/* A size attribute in pixels; percentages and junk give 0. */
static int pixel_attr(const char *a, int alen, const char *name)
{
    char v[16];
    int n = 0;
    const char *q;
    if (!get_attr(a, alen, name, v, sizeof(v)))
        return 0;
    for (q = v; *q == ' '; q++)
        ;
    while (*q >= '0' && *q <= '9' && n < 10000)
        n = n * 10 + (*q++ - '0');
    if (*q == '%' || n > 4096)
        return 0;
    return n;
}

static void *grow_array(Parser *p, void **arr, long *cap, long n, size_t size);

/* A link for href (target= from the tag's attributes); its index or -1. */
static int new_link(Parser *p, const char *href, const char *a, int alen)
{
    Doc *d = p->doc;
    char t[64];
    if (d->nlinks >= 32000)
        return -1;
    if (d->nlinks == d->links_cap) {
        long ncap = d->links_cap ? d->links_cap * 2 : 64;
        long *nl = realloc(d->links, (size_t)ncap * sizeof(long));
        long *nt;
        if (!nl) {
            p->failed = 1;
            return -1;
        }
        d->links = nl;
        nt = realloc(d->link_targets, (size_t)ncap * sizeof(long));
        if (!nt) {
            p->failed = 1;
            return -1;
        }
        d->link_targets = nt;
        d->links_cap = ncap;
    }
    d->links[d->nlinks] = pool_add(p, href, (long)strlen(href));
    d->link_targets[d->nlinks] = get_attr(a, alen, "target", t, sizeof(t)) && t[0]
                                 ? pool_add(p, t, (long)strlen(t)) : -1;
    return (int)d->nlinks++;
}

#define MAX_AREA_COORDS 200

/* <area shape coords href> in the open <map>. */
static void add_area(Parser *p, const char *a, int alen)
{
    Doc *d = p->doc;
    char v[URL_MAX_ATTR], shape[16];
    DocArea *ar;
    const char *c;
    int n = 0;

    if (d->nareas >= 4000)
        return;
    ar = grow_array(p, (void **)&d->areas, &d->areas_cap, d->nareas, sizeof(DocArea));
    if (!ar)
        return;
    memset(ar, 0, sizeof(*ar));
    ar->map = p->map;
    ar->coords = d->ncoords;
    ar->link = -1;
    shape[0] = '\0';
    get_attr(a, alen, "shape", shape, sizeof(shape));
    if (!shape[0] || ci_eq(shape, "rect") || ci_eq(shape, "rectangle"))
        ar->shape = AREA_RECT;
    else if (ci_eq(shape, "circle") || ci_eq(shape, "circ"))
        ar->shape = AREA_CIRCLE;
    else if (ci_eq(shape, "poly") || ci_eq(shape, "polygon"))
        ar->shape = AREA_POLY;
    else if (ci_eq(shape, "default"))
        ar->shape = AREA_DEFAULT;
    else
        return;                          /* unknown: not added */
    if (get_attr(a, alen, "coords", v, sizeof(v))) {
        for (c = v; *c && n < MAX_AREA_COORDS; ) {
            long x = 0;
            int neg = 0, digits = 0;
            while (*c && !(*c >= '0' && *c <= '9') && *c != '-')
                c++;
            if (*c == '-') {
                neg = 1;
                c++;
            }
            while (*c >= '0' && *c <= '9') {
                if (x < 100000)
                    x = x * 10 + (*c - '0');
                c++;
                digits++;
            }
            if (*c == '.')               /* fractions: drop them */
                while (*c == '.' || (*c >= '0' && *c <= '9'))
                    c++;
            if (!digits)
                break;
            {
                short *sp = grow_array(p, (void **)&d->coords, &d->coords_cap, d->ncoords, sizeof(short));
                if (!sp)
                    return;
                *sp = (short)(neg ? -x : (x > 32000 ? 32000 : x));
                d->ncoords++;
                n++;
            }
        }
    }
    ar->ncoords = (short)n;
    if ((ar->shape == AREA_RECT && n < 4) || (ar->shape == AREA_CIRCLE && n < 3) ||
        (ar->shape == AREA_POLY && n < 6)) {
        d->ncoords -= n;                 /* not enough to be anything */
        return;
    }
    if (get_attr(a, alen, "href", v, sizeof(v)) && !get_attr(a, alen, "nohref", shape, sizeof(shape)))
        ar->link = (short)new_link(p, v, a, alen);
    d->nareas++;
}

int doc_map_link(const Doc *d, int image, int x, int y)
{
    const char *name;
    long i;
    int dflt = -1;
    if (image < 0 || image >= d->nimages || d->images[image].usemap < 0)
        return -1;
    name = d->pool + d->images[image].usemap;
    for (i = 0; i < d->nareas; i++) {
        const DocArea *ar = &d->areas[i];
        const short *c = d->coords + ar->coords;
        int in = 0;
        if (!ci_eq(d->pool + ar->map, name))
            continue;
        switch (ar->shape) {
        case AREA_RECT: {
            int x1 = c[0] < c[2] ? c[0] : c[2], x2 = c[0] < c[2] ? c[2] : c[0];
            int y1 = c[1] < c[3] ? c[1] : c[3], y2 = c[1] < c[3] ? c[3] : c[1];
            in = x >= x1 && x <= x2 && y >= y1 && y <= y2;
            break;
        }
        case AREA_CIRCLE: {
            long dx = x - c[0], dy = y - c[1];
            in = dx * dx + dy * dy <= (long)c[2] * c[2];
            break;
        }
        case AREA_POLY: {
            int k, j, n = ar->ncoords / 2;
            for (k = 0, j = n - 1; k < n; j = k++) {
                int xk = c[2 * k], yk = c[2 * k + 1], xj = c[2 * j], yj = c[2 * j + 1];
                if (((yk > y) != (yj > y)) &&
                    x < (long)(xj - xk) * (y - yk) / (yj - yk) + xk)
                    in = !in;
            }
            break;
        }
        case AREA_DEFAULT:
            if (dflt < 0)
                dflt = ar->link >= 0 ? ar->link : -2;
            break;
        }
        if (in)
            return ar->link;
    }
    return dflt >= 0 ? dflt : -1;
}

static void add_image(Parser *p, const char *a, int alen)
{
    Doc *d = p->doc;
    char src[URL_MAX_ATTR], alt[256], v[16];
    DocItem *it;
    DocImage *im;
    int has_alt = get_attr(a, alen, "alt", alt, sizeof(alt));

    if (has_alt)
        collapse_spaces(alt);
    if (!get_attr(a, alen, "src", src, sizeof(src)) || !src[0] || d->nimages >= DOC_MAX_IMAGES) {
        /* Nothing to load: show the alt text as before. */
        if (!has_alt)
            add_box(p, "Image");
        else if (alt[0])
            add_box(p, alt);
        return;
    }
    if (d->nimages == d->images_cap) {
        long ncap = d->images_cap ? d->images_cap * 2 : 16;
        DocImage *ni = realloc(d->images, (size_t)ncap * sizeof(DocImage));
        if (!ni) {
            p->failed = 1;
            return;
        }
        d->images = ni;
        d->images_cap = ncap;
    }
    flush_word(p);
    it = add_item(p, IT_IMAGE, has_alt ? alt : NULL, has_alt ? (long)strlen(alt) : 0);
    if (!it)
        return;
    it->space = (unsigned char)(p->pending_space && !p->at_line_start);
    it->image = (short)d->nimages;
    im = &d->images[d->nimages++];
    im->src = pool_add(p, src, (long)strlen(src));
    im->width = (short)pixel_attr(a, alen, "width");
    im->height = (short)pixel_attr(a, alen, "height");
    im->border = get_attr(a, alen, "border", v, sizeof(v)) ? (short)pixel_attr(a, alen, "border") : -1;
    im->control = -1;
    im->usemap = -1;
    im->floated = 0;
    if (get_attr(a, alen, "align", v, sizeof(v)) && (ci_eq(v, "left") || ci_eq(v, "right")))
        im->floated = (unsigned char)((ci_eq(v, "left") ? AL_LEFT : AL_RIGHT) + 1);
    if (p->void_float == CSS_FLOAT_LEFT)
        im->floated = AL_LEFT + 1;
    else if (p->void_float == CSS_FLOAT_RIGHT)
        im->floated = AL_RIGHT + 1;
    else if (p->void_float == CSS_FLOAT_NONE)
        im->floated = 0;
    if (get_attr(a, alen, "usemap", src, sizeof(src)) && src[0]) {
        const char *m = strchr(src, '#') ? strchr(src, '#') + 1 : src;
        if (*m)
            im->usemap = pool_add(p, m, (long)strlen(m));
    }
    im->ismap = get_attr(a, alen, "ismap", v, sizeof(v)) != 0;
    p->pending_space = 0;
    p->at_line_start = 0;
}

/* ------------------------------------------------------------------ */
/* Tables                                                              */

/* A number attribute; 'dflt' if missing, 'bare' if given without a value. */
static int num_attr(const char *a, int alen, const char *name, int dflt, int bare, int maxv)
{
    char v[16];
    int n = 0;
    const char *q = v;
    if (!get_attr(a, alen, name, v, sizeof(v)))
        return dflt;
    while (*q == ' ' || *q == '"')
        q++;
    if (!(*q >= '0' && *q <= '9'))
        return bare;
    while (*q >= '0' && *q <= '9' && n <= maxv)
        n = n * 10 + (*q++ - '0');
    return n > maxv ? maxv : n;
}

/* The page's background picture: an image that no item shows. */
static void set_bg_image(Parser *p, const char *src)
{
    Doc *d = p->doc;
    DocImage *im;
    while (*src == ' ')
        src++;
    if (!src[0] || d->nimages >= DOC_MAX_IMAGES)
        return;
    if (d->bg_image >= 0) {              /* a later one wins: reuse its entry */
        d->images[d->bg_image].src = pool_add(p, src, (long)strlen(src));
        return;
    }
    if (d->nimages == d->images_cap) {
        long ncap = d->images_cap ? d->images_cap * 2 : 16;
        DocImage *ni = realloc(d->images, (size_t)ncap * sizeof(DocImage));
        if (!ni) {
            p->failed = 1;
            return;
        }
        d->images = ni;
        d->images_cap = ncap;
    }
    im = &d->images[d->nimages];
    memset(im, 0, sizeof(*im));
    im->src = pool_add(p, src, (long)strlen(src));
    im->border = -1;
    im->control = -1;
    im->usemap = -1;
    d->bg_image = (short)d->nimages++;
}

static int add_docbox(Parser *p, const char *a, int alen, DocBox **out)
{
    Doc *d = p->doc;
    DocBox *b;
    char v[24];
    if (d->nboxes >= 30000) {
        *out = NULL;
        return -1;
    }
    if (d->nboxes == d->boxes_cap) {
        long ncap = d->boxes_cap ? d->boxes_cap * 2 : 32;
        DocBox *nb = realloc(d->boxes, (size_t)ncap * sizeof(DocBox));
        if (!nb) {
            p->failed = 1;
            *out = NULL;
            return -1;
        }
        d->boxes = nb;
        d->boxes_cap = ncap;
    }
    b = &d->boxes[d->nboxes];
    memset(b, 0, sizeof(*b));
    b->bgcolor = COLOR_DEFAULT;
    b->valign = VA_MIDDLE;
    b->colspan = b->rowspan = 1;
    if (get_attr(a, alen, "width", v, sizeof(v))) {
        b->width = (short)num_attr(a, alen, "width", 0, 0, 4000);
        b->width_pct = strchr(v, '%') != NULL;
        if (b->width_pct && b->width > 100)
            b->width = 100;
    }
    if (get_attr(a, alen, "bgcolor", v, sizeof(v)))
        b->bgcolor = html_parse_color(v);
    if (get_attr(a, alen, "valign", v, sizeof(v)))
        b->valign = ci_eq(v, "top") || ci_eq(v, "baseline") ? VA_TOP : ci_eq(v, "bottom") ? VA_BOTTOM : VA_MIDDLE;
    b->nowrap = get_attr(a, alen, "nowrap", v, sizeof(v)) ? 1 : 0;
    *out = b;
    return (int)d->nboxes++;
}

static DocItem *add_structure(Parser *p, int type)
{
    DocItem *it;
    p->in_structure = 1;
    it = add_item(p, type, NULL, 0);
    p->in_structure = 0;
    if (it)
        it->image = -1;
    return it;
}

static void close_cell(Parser *p)
{
    int t = p->ntables - 1;
    if (t < 0 || !p->tables[t].in_cell)
        return;
    flush_word(p);
    if (p->doc->nitems && p->doc->items[p->doc->nitems - 1].type == IT_BLOCK)
        p->doc->nitems--;           /* no gap at the bottom of a cell */
    add_structure(p, IT_CELL_END);
    p->tables[t].in_cell = 0;
    p->naligns = p->tables[t].naligns;
    p->bold = p->tables[t].bold;
    p->ncolors = p->tables[t].ncolors;
    p->nlists = p->tables[t].nlists;
    p->para_align = p->tables[t].para_align;
    p->indent = p->tables[t].indent;
    p->dd = p->tables[t].dd;
    p->heading = p->tables[t].heading;
    p->pending_space = 0;
    p->at_line_start = 1;
}

static void close_row(Parser *p)
{
    int t = p->ntables - 1;
    if (t < 0)
        return;
    close_cell(p);
    if (p->tables[t].in_row) {
        add_structure(p, IT_ROW_END);
        p->tables[t].in_row = 0;
    }
}

static void open_row(Parser *p, const char *a, int alen)
{
    int t = p->ntables - 1;
    DocBox *b;
    int bi;
    DocItem *it;
    close_row(p);
    bi = add_docbox(p, a, alen, &b);
    it = add_structure(p, IT_ROW);
    if (it)
        it->image = (short)bi;
    p->tables[t].in_row = 1;
    p->tables[t].row_align = (unsigned char)parse_align(a, alen, AL_LEFT);
    p->tables[t].row_valign = b ? b->valign : VA_MIDDLE;
    p->tables[t].row_bg = b ? b->bgcolor : COLOR_DEFAULT;
    if (b && b->bgcolor == COLOR_DEFAULT)
        b->bgcolor = p->tables[t].table_bg;
}

static void open_cell(Parser *p, const char *a, int alen, int header)
{
    int t = p->ntables - 1;
    DocBox *b;
    int bi;
    DocItem *it;
    char v[16];
    if (t < 0)
        return;
    close_cell(p);
    if (!p->tables[t].in_row)
        open_row(p, "", 0);
    bi = add_docbox(p, a, alen, &b);
    if (b) {
        b->colspan = (short)num_attr(a, alen, "colspan", 1, 1, 100);
        b->rowspan = (short)num_attr(a, alen, "rowspan", 1, 1, 1000);
        if (b->colspan < 1) b->colspan = 1;
        if (b->rowspan < 1) b->rowspan = 1;
        if (!get_attr(a, alen, "valign", v, sizeof(v)))
            b->valign = p->tables[t].row_valign;
        if (b->bgcolor == COLOR_DEFAULT)
            b->bgcolor = p->tables[t].row_bg != COLOR_DEFAULT ? p->tables[t].row_bg : p->tables[t].table_bg;
        b->align = (unsigned char)parse_align(a, alen, header ? AL_CENTER : p->tables[t].row_align);
        if (header == 2) {      /* <caption>: the full width, no frame */
            b->colspan = 0;
            b->caption = 1;
            b->bgcolor = COLOR_DEFAULT;
        }
    }
    it = add_structure(p, IT_CELL);
    if (it)
        it->image = (short)bi;
    p->tables[t].in_cell = 1;
    p->tables[t].naligns = p->naligns;
    p->tables[t].bold = p->bold;
    p->tables[t].ncolors = p->ncolors;
    p->tables[t].nlists = p->nlists;
    p->tables[t].para_align = p->para_align;
    p->tables[t].indent = p->indent;
    p->tables[t].dd = p->dd;
    p->tables[t].heading = p->heading;
    p->para_align = -1;
    p->heading = 0;
    push_align(p, b ? b->align : AL_LEFT);
    if (header == 1)
        p->bold++;
    p->pending_space = 0;
    p->at_line_start = 1;
}

static void open_table(Parser *p, const char *a, int alen)
{
    DocBox *b;
    int bi;
    DocItem *it;
    if (p->ntables >= MAX_TABLES)
        return;                 /* too deep: the cells' text just runs on */
    block(p, 0);
    bi = add_docbox(p, a, alen, &b);
    if (b) {
        b->border = (short)num_attr(a, alen, "border", 0, 1, 20);
        b->padding = (short)num_attr(a, alen, "cellpadding", 1, 1, 100);
        b->spacing = (short)num_attr(a, alen, "cellspacing", 2, 2, 100);
        b->align = (unsigned char)parse_align(a, alen, cur_align(p));
        {
            char v[16];
            if (get_attr(a, alen, "align", v, sizeof(v)) && (ci_eq(v, "left") || ci_eq(v, "right")))
                b->floated = 1;     /* text wraps beside it, as in Netscape */
        }
    }
    it = add_structure(p, IT_TABLE);
    if (it)
        it->image = (short)bi;
    memset(&p->tables[p->ntables], 0, sizeof(p->tables[0]));
    p->tables[p->ntables].table_bg = b ? b->bgcolor : COLOR_DEFAULT;
    p->ntables++;
}

static void close_table(Parser *p)
{
    if (!p->ntables)
        return;
    close_row(p);
    add_structure(p, IT_TABLE_END);
    p->ntables--;
    p->pending_space = 0;
    p->at_line_start = 1;
}

/* ------------------------------------------------------------------ */
/* Entities                                                            */

/* Latin-1 names for code points 160..255, in order. */
static const char *const latin1_names[96] = {
    "nbsp", "iexcl", "cent", "pound", "curren", "yen", "brvbar", "sect",
    "uml", "copy", "ordf", "laquo", "not", "shy", "reg", "macr",
    "deg", "plusmn", "sup2", "sup3", "acute", "micro", "para", "middot",
    "cedil", "sup1", "ordm", "raquo", "frac14", "frac12", "frac34", "iquest",
    "Agrave", "Aacute", "Acirc", "Atilde", "Auml", "Aring", "AElig", "Ccedil",
    "Egrave", "Eacute", "Ecirc", "Euml", "Igrave", "Iacute", "Icirc", "Iuml",
    "ETH", "Ntilde", "Ograve", "Oacute", "Ocirc", "Otilde", "Ouml", "times",
    "Oslash", "Ugrave", "Uacute", "Ucirc", "Uuml", "Yacute", "THORN", "szlig",
    "agrave", "aacute", "acirc", "atilde", "auml", "aring", "aelig", "ccedil",
    "egrave", "eacute", "ecirc", "euml", "igrave", "iacute", "icirc", "iuml",
    "eth", "ntilde", "ograve", "oacute", "ocirc", "otilde", "ouml", "divide",
    "oslash", "ugrave", "uacute", "ucirc", "uuml", "yacute", "thorn", "yuml"
};

static const struct { const char *name; unsigned long cp; } other_entities[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
    { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
    { "sbquo", 0x201A }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bdquo", 0x201E },
    { "hellip", 0x2026 }, { "bull", 0x2022 }, { "trade", 0x2122 }, { "euro", 0x20AC },
    { "minus", 0x2212 }, { "ensp", ' ' }, { "emsp", ' ' }, { "thinsp", ' ' },
    { "prime", 0x2032 }, { "Prime", 0x2033 }, { "rarr", 0x2192 }, { "larr", 0x2190 },
    { "uarr", 0x2191 }, { "darr", 0x2193 }, { "harr", 0x2194 }, { "rArr", 0x21D2 }, { "lArr", 0x21D0 },
    { "OElig", 0x152 }, { "oelig", 0x153 }, { "Scaron", 0x160 }, { "scaron", 0x161 },
    { "Yuml", 0x178 }, { "fnof", 0x192 }, { "circ", 0x2C6 }, { "tilde", 0x2DC },
    { "dagger", 0x2020 }, { "Dagger", 0x2021 }, { "permil", 0x2030 }, { "lsaquo", 0x2039 },
    { "rsaquo", 0x203A }, { "frasl", 0x2044 }, { "le", 0x2264 }, { "ge", 0x2265 }, { "ne", 0x2260 },
    { "asymp", 0x2248 }, { "infin", 0x221E }, { "radic", 0x221A }, { "equiv", 0x2261 },
    { "lowast", 0x2217 }, { "middot", 0xB7 }, { "zwj", 0x200D }, { "zwnj", 0x200C },
    { "lrm", 0x200E }, { "rlm", 0x200F }, { "hearts", 0x2665 }, { "check", 0x2713 },
    { "alpha", 0x3B1 }, { "beta", 0x3B2 }, { "gamma", 0x3B3 }, { "delta", 0x3B4 },
    { "pi", 0x3C0 }, { "sigma", 0x3C3 }, { "omega", 0x3C9 }, { "mu", 0x3BC }, { "lambda", 0x3BB },
    { "Delta", 0x394 }, { "Sigma", 0x3A3 }, { "Omega", 0x3A9 }, { "Pi", 0x3A0 },
};

/* Decode the entity at s (just after '&'). Returns the number of bytes used
   (including a trailing ';') and stores what to show in out (up to 4
   Latin-1 characters, maybe none), or 0. */
static int decode_entity(const char *s, const char *end, char out[5])
{
    char name[12];
    int n = 0, i;
    unsigned long cp;

    if (s < end && *s == '#') {
        const char *q = s + 1;
        int hex = 0;
        cp = 0;
        if (q < end && (*q == 'x' || *q == 'X')) {
            hex = 1;
            q++;
        }
        while (q < end && (hex ? isxdigit((unsigned char)*q) : isdigit((unsigned char)*q)) && q - s < 10) {
            int v = isdigit((unsigned char)*q) ? *q - '0' : (tolower((unsigned char)*q) - 'a' + 10);
            cp = cp * (hex ? 16 : 10) + (unsigned long)v;
            q++;
        }
        if (q == s + 1 + hex)
            return 0;
        if (q < end && *q == ';')
            q++;
        if (cp >= 0x80 && cp < 0xA0)
            cp = text_cp1252(cp);           /* pages often mean Windows-1252 */
        text_sub(cp, out);
        return (int)(q - s);
    }

    while (s + n < end && n < 10 && isalnum((unsigned char)s[n])) {
        name[n] = s[n];
        n++;
    }
    name[n] = '\0';
    if (n == 0)
        return 0;

    for (i = 0; i < 96; i++)
        if (strcmp(name, latin1_names[i]) == 0) {
            out[0] = (char)(160 + i);
            out[1] = '\0';
            goto found;
        }
    for (i = 0; i < (int)(sizeof(other_entities) / sizeof(other_entities[0])); i++)
        if (strcmp(name, other_entities[i].name) == 0) {
            text_sub(other_entities[i].cp, out);
            goto found;
        }
    return 0;

found:
    if (s + n < end && s[n] == ';')
        n++;
    return n;
}

/* Copy src to out decoding entities (for attribute values and the title). */
static void decode_into(const char *src, int srclen, char *out, int outlen)
{
    const char *s = src, *end = src + srclen;
    int n = 0;
    while (s < end && n < outlen - 1) {
        char c[5];
        int used, k;
        if (*s == '&' && (used = decode_entity(s + 1, end, c)) > 0) {
            for (k = 0; c[k] && n < outlen - 1; k++)
                out[n++] = c[k];
            s += used + 1;
        } else {
            out[n++] = *s++;
        }
    }
    out[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* Text                                                                */

static void text_char(Parser *p, unsigned char c)
{
    if (p->hidden)
        return;
    if (p->pre) {
        if (c == '\n') {
            if (p->pre_skip_nl && p->wlen == 0 && p->at_line_start) {
                p->pre_skip_nl = 0;
                return;
            }
            p->pre_skip_nl = 0;
            line_break(p);
            return;
        }
        p->pre_skip_nl = 0;
        if (c == '\t') {
            do
                add_char(p, ' ');
            while (p->column % 8);
            return;
        }
        add_char(p, (char)c);
        return;
    }

    if (c == ' ' || c == '\n' || c == '\t' || c == '\f') {
        flush_word(p);
        p->pending_space = 1;
        return;
    }
    add_char(p, (char)c);
}

/* ------------------------------------------------------------------ */
/* Tags                                                                */

static int name_is(const char *name, const char *s)
{
    return strcmp(name, s) == 0;
}

/* Find attribute 'want' in the attribute text of a tag. */
static int get_attr(const char *a, int alen, const char *want, char *out, int outlen)
{
    const char *end = a + alen;
    size_t wlen = strlen(want);

    while (a < end) {
        const char *name, *val = NULL;
        int nlen, vlen = 0;

        while (a < end && (isspace((unsigned char)*a) || *a == '/'))
            a++;
        name = a;
        while (a < end && !isspace((unsigned char)*a) && *a != '=' && *a != '>' && *a != '/')
            a++;
        nlen = (int)(a - name);
        while (a < end && isspace((unsigned char)*a))
            a++;
        if (a < end && *a == '=') {
            a++;
            while (a < end && isspace((unsigned char)*a))
                a++;
            if (a < end && (*a == '"' || *a == '\'')) {
                char q = *a++;
                val = a;
                while (a < end && *a != q)
                    a++;
                vlen = (int)(a - val);
                if (a < end)
                    a++;
            } else {
                val = a;
                while (a < end && !isspace((unsigned char)*a) && *a != '>')
                    a++;
                vlen = (int)(a - val);
            }
        }
        if (nlen == 0) {
            if (a < end)
                a++;
            continue;
        }
        if ((size_t)nlen == wlen) {
            int i, same = 1;
            for (i = 0; i < nlen; i++)
                if (tolower((unsigned char)name[i]) != want[i]) {
                    same = 0;
                    break;
                }
            if (same) {
                if (val)
                    decode_into(val, vlen, out, outlen);
                else if (outlen > 0)
                    out[0] = '\0';
                return 1;
            }
        }
    }
    return 0;
}

static const struct { const char *name; unsigned long rgb; } color_names[] = {
    { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
    { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "navy", 0x000080 }, { "maroon", 0x800000 },
    { "purple", 0x800080 }, { "gray", 0x808080 }, { "grey", 0x808080 }, { "silver", 0xC0C0C0 },
    { "teal", 0x008080 }, { "olive", 0x808000 }, { "lime", 0x00FF00 }, { "aqua", 0x00FFFF },
    { "fuchsia", 0xFF00FF }, { "orange", 0xFFA500 }, { "brown", 0xA52A2A }, { "pink", 0xFFC0CB },
};

unsigned long html_parse_color(const char *s)
{
    int i, n;
    unsigned long v = 0;

    while (*s == ' ')
        s++;
    if (*s == '#')
        s++;
    for (n = 0; n < 6 && isxdigit((unsigned char)s[n]); n++)
        v = v * 16 + (unsigned long)(isdigit((unsigned char)s[n]) ? s[n] - '0' : tolower((unsigned char)s[n]) - 'a' + 10);
    if (n == 6 && !isalnum((unsigned char)s[6]))
        return v;
    if (n == 3 && !isalnum((unsigned char)s[3])) {      /* #rgb */
        unsigned long r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        return (r * 17) << 16 | (g * 17) << 8 | b * 17;
    }
    for (i = 0; i < (int)(sizeof(color_names) / sizeof(color_names[0])); i++) {
        const char *a = color_names[i].name, *b = s;
        while (*a && tolower((unsigned char)*b) == *a) {
            a++;
            b++;
        }
        if (!*a && !isalnum((unsigned char)*b))
            return color_names[i].rgb;
    }
    return COLOR_DEFAULT;
}

static int parse_align(const char *a, int alen, int fallback)
{
    char v[16];
    if (!get_attr(a, alen, "align", v, sizeof(v)))
        return fallback;
    if (ci_eq(v, "center") || ci_eq(v, "middle"))
        return AL_CENTER;
    if (ci_eq(v, "right"))
        return AL_RIGHT;
    return AL_LEFT;
}

static void push_align(Parser *p, int al)
{
    if (p->naligns < MAX_NEST)
        p->aligns[p->naligns] = al;
    p->naligns++;
}

static void pop_align(Parser *p)
{
    if (p->naligns > 0)
        p->naligns--;
}

static void dec(int *v)
{
    if (*v > 0)
        (*v)--;
}

/* Skip to the matching closing tag of a raw-text element (script, style...).
   Returns a pointer just past it. If 'collect' is set, the text is copied. */
static const char *skip_raw(const char *s, const char *end, const char *name, char *collect, int clen)
{
    size_t n = strlen(name);
    const char *start = s;
    while (s < end) {
        if (*s == '<' && s + 1 < end && s[1] == '/' && (size_t)(end - s) > n + 1 &&
            ci_prefix(s + 2, name, n)) {
            if (collect)
                decode_into(start, (int)(s - start), collect, clen);
            s += 2 + n;
            while (s < end && *s != '>')
                s++;
            return s < end ? s + 1 : s;
        }
        s++;
    }
    if (collect)
        decode_into(start, (int)(s - start), collect, clen);
    return end;
}

static void collapse_spaces(char *s)
{
    char *o = s, *i = s;
    int sp = 1;
    for (; *i; i++) {
        if (isspace((unsigned char)*i)) {
            if (!sp)
                *o++ = ' ';
            sp = 1;
        } else {
            *o++ = *i;
            sp = 0;
        }
    }
    if (o > s && o[-1] == ' ')
        o--;
    *o = '\0';
}

static void start_list(Parser *p, int ordered, const char *a, int alen)
{
    char v[16];
    block(p, p->nlists == 0 ? 2 : 0);
    if (p->nlists < MAX_NEST) {
        p->lists[p->nlists].ordered = ordered;
        p->lists[p->nlists].counter = 1;
        if (ordered && get_attr(a, alen, "start", v, sizeof(v)))
            p->lists[p->nlists].counter = atoi(v);
    }
    p->nlists++;
    p->indent++;
}

static void end_list(Parser *p)
{
    if (p->nlists > 0) {
        p->nlists--;
        dec(&p->indent);
    }
    block(p, p->nlists == 0 ? 2 : 0);
}

static void list_item(Parser *p)
{
    DocItem *it;
    char num[16];
    int depth = p->nlists > 0 ? p->nlists - 1 : 0;

    block(p, 0);
    if (p->no_bullets) {
        p->at_line_start = 1;            /* list-style: none */
        return;
    }
    if (p->nlists > 0 && depth < MAX_NEST && p->lists[depth].ordered) {
        snprintf(num, sizeof(num), "%d.", p->lists[depth].counter++);
        it = add_item(p, IT_BULLET, num, (long)strlen(num));
    } else {
        it = add_item(p, IT_BULLET, NULL, 0);
    }
    if (it)
        it->space = (unsigned char)depth;
    p->at_line_start = 1;
}

/* ------------------------------------------------------------------ */
/* Forms                                                               */

static void *grow_array(Parser *p, void **arr, long *cap, long n, size_t size)
{
    if (n == *cap) {
        long ncap = *cap ? *cap * 2 : 16;
        void *na = realloc(*arr, (size_t)ncap * size);
        if (!na) {
            p->failed = 1;
            return NULL;
        }
        *arr = na;
        *cap = ncap;
    }
    return (char *)*arr + (size_t)n * size;
}

static void start_form(Parser *p, const char *a, int alen)
{
    Doc *d = p->doc;
    DocForm *f;
    char v[URL_MAX_ATTR];
    p->form = -1;
    if (!(f = grow_array(p, (void **)&d->forms, &d->forms_cap, d->nforms, sizeof(DocForm))))
        return;
    f->action = get_attr(a, alen, "action", v, sizeof(v)) && v[0] ? pool_add(p, v, (long)strlen(v)) : -1;
    f->post = get_attr(a, alen, "method", v, sizeof(v)) && ci_eq(v, "post");
    f->multipart = get_attr(a, alen, "enctype", v, sizeof(v)) && ci_eq(v, "multipart/form-data");
    f->target = get_attr(a, alen, "target", v, sizeof(v)) && v[0] ? pool_add(p, v, (long)strlen(v)) : -1;
    p->form = (int)d->nforms++;
}

/* A new control with its name; -1 if there are too many. */
static int new_control(Parser *p, int type, const char *a, int alen, DocControl **out)
{
    Doc *d = p->doc;
    DocControl *c;
    char v[256];
    *out = NULL;
    if (d->ncontrols >= DOC_MAX_CONTROLS)
        return -1;
    if (!(c = grow_array(p, (void **)&d->controls, &d->controls_cap, d->ncontrols, sizeof(DocControl))))
        return -1;
    memset(c, 0, sizeof(*c));
    c->form = (short)p->form;
    c->type = (unsigned char)type;
    c->name = get_attr(a, alen, "name", v, sizeof(v)) && v[0] ? pool_add(p, v, (long)strlen(v)) : -1;
    c->value = -1;
    c->opt_first = -1;
    *out = c;
    return (int)d->ncontrols++;
}

static void control_item(Parser *p, int ci, const char *label)
{
    DocItem *it;
    flush_word(p);
    it = add_item(p, IT_CONTROL, label, label ? (long)strlen(label) : 0);
    if (it) {
        it->space = (unsigned char)(p->pending_space && !p->at_line_start);
        it->image = (short)ci;
    }
    p->pending_space = 0;
    p->at_line_start = 0;
}

static void input_box(Parser *p, const char *a, int alen)
{
    char type[16], val[1024], tmp[16];
    int t, ci;
    DocControl *c;
    const char *label = NULL;

    if (!get_attr(a, alen, "type", type, sizeof(type)))
        strcpy(type, "text");
    if (ci_eq(type, "hidden")) t = FC_HIDDEN;
    else if (ci_eq(type, "password")) t = FC_PASSWORD;
    else if (ci_eq(type, "checkbox")) t = FC_CHECKBOX;
    else if (ci_eq(type, "radio")) t = FC_RADIO;
    else if (ci_eq(type, "submit") || ci_eq(type, "image")) t = FC_SUBMIT;
    else if (ci_eq(type, "reset")) t = FC_RESET;
    else if (ci_eq(type, "button")) t = FC_BUTTON;
    else if (ci_eq(type, "file")) t = FC_FILE;
    else t = FC_TEXT;                       /* text, and newer kinds: search, email... */

    ci = new_control(p, t, a, alen, &c);
    if (ci < 0)
        return;
    if (!get_attr(a, alen, "value", val, sizeof(val)))
        val[0] = '\0';
    switch (t) {
    case FC_TEXT:
    case FC_PASSWORD:
        c->size = (short)num_attr(a, alen, "size", 20, 20, 200);
        if (c->size < 1)
            c->size = 1;
        c->maxlength = (short)num_attr(a, alen, "maxlength", 0, 0, 30000);
        break;
    case FC_CHECKBOX:
    case FC_RADIO:
        c->checked = get_attr(a, alen, "checked", tmp, sizeof(tmp)) ? 1 : 0;
        if (!val[0])
            strcpy(val, "on");
        break;
    case FC_SUBMIT:
        c->image = ci_eq(type, "image");
        if (c->image && (!get_attr(a, alen, "alt", val, sizeof(val)) || !val[0]))
            strcpy(val, "Submit");
        if (!val[0])
            strcpy(val, "Submit");
        label = val;
        break;
    case FC_RESET:
        if (!val[0])
            strcpy(val, "Reset");
        label = val;
        break;
    case FC_BUTTON:
        label = val[0] ? val : " ";
        break;
    case FC_FILE:
        /* a button showing the chosen file's name; room for about 24 letters */
        val[0] = '\0';
        label = "Choose File...          ";
        break;
    }
    c->value = pool_add(p, val, (long)strlen(val));
    if (t == FC_SUBMIT && c->image) {
        /* a picture that sends the form: shown like <img> once it loads */
        long before = p->doc->nimages;
        char src[8];
        if (get_attr(a, alen, "src", src, sizeof(src)) && src[0]) {
            add_image(p, a, alen);
            if (p->doc->nimages > before) {
                p->doc->images[before].control = (short)ci;
                return;
            }
        }
    }
    if (t != FC_HIDDEN)
        control_item(p, ci, label);
}

static void textarea(Parser *p, const char *a, int alen, const char *body, const char *after, const char *end)
{
    char val[4096];
    const char *stop = after;
    int ci;
    DocControl *c;

    /* the text runs up to the "</textarea>" just before 'after' */
    if (stop > body) {
        const char *q = stop - 1;
        while (q > body && *q != '<')
            q--;
        if (*q == '<')
            stop = q;
    }
    (void)end;
    if (stop > body && *body == '\r')
        body++;
    if (stop > body && *body == '\n')
        body++;                             /* a newline right after the tag doesn't count */
    decode_into(body, (int)(stop - body), val, sizeof(val));
    ci = new_control(p, FC_TEXTAREA, a, alen, &c);
    if (ci < 0)
        return;
    c->rows = (short)num_attr(a, alen, "rows", 3, 3, 50);
    c->cols = (short)num_attr(a, alen, "cols", 30, 30, 200);
    if (c->rows < 1) c->rows = 1;
    if (c->cols < 1) c->cols = 1;
    c->value = pool_add(p, val, (long)strlen(val));
    control_item(p, ci, NULL);
}

static void select_control(Parser *p, const char *a, int alen, const char *body, const char *after)
{
    Doc *d = p->doc;
    const char *s = body;
    int ci;
    DocControl *c;

    ci = new_control(p, FC_SELECT, a, alen, &c);
    if (ci < 0)
        return;
    c->opt_first = d->noptions;
    {
        char tmp[8];
        c->multiple = get_attr(a, alen, "multiple", tmp, sizeof(tmp)) ? 1 : 0;
    }
    while (s < after) {
        const char *gt, *te;
        char attrs[512], text[256], val[256], tmp[8];
        int an;
        DocOption *o;
        if (!(*s == '<' && after - s > 7 && ci_prefix(s + 1, "option", 6) &&
              (s[7] == '>' || s[7] == ' ' || s[7] == '\t' || s[7] == '\n' || s[7] == '\r'))) {
            s++;
            continue;
        }
        gt = s + 7;
        while (gt < after && *gt != '>')
            gt++;
        an = (int)(gt - (s + 7));
        if (an > (int)sizeof(attrs) - 1)
            an = (int)sizeof(attrs) - 1;
        memcpy(attrs, s + 7, (size_t)an);
        attrs[an] = '\0';
        te = gt < after ? gt + 1 : gt;
        s = te;
        while (te < after && *te != '<')
            te++;
        decode_into(s, (int)(te - s), text, sizeof(text));
        collapse_spaces(text);
        s = te;
        if (d->noptions >= 30000 ||
            !(o = grow_array(p, (void **)&d->options, &d->options_cap, d->noptions, sizeof(DocOption))))
            break;
        o->text = pool_add(p, text, (long)strlen(text));
        o->value = get_attr(attrs, an, "value", val, sizeof(val)) ? pool_add(p, val, (long)strlen(val)) : o->text;
        o->selected = get_attr(attrs, an, "selected", tmp, sizeof(tmp)) ? 1 : 0;
        if (o->selected)
            c->selected = (short)(d->noptions - c->opt_first);
        d->noptions++;
        if (++c->nopts >= 1000)
            break;
    }
    control_item(p, ci, NULL);
}

/* Handle one tag. Returns where parsing continues (raw-text elements skip
   ahead past their closing tag). */
static const char *tag_action(Parser *p, const char *name, int closing,
                              const char *a, int alen, const char *after, const char *end)
{
    char v[URL_MAX_ATTR];

    /* A tag ends the word being collected, so the word keeps the style it
       was written in. (No space is added: "foo<b>bar</b>" stays joined.) */
    flush_word(p);

    /* Raw-text elements */
    if (!closing && (name_is(name, "script") || name_is(name, "style")))
        return skip_raw(after, end, name, NULL, 0);
    if (!closing && name_is(name, "iframe")) {
        /* An inline frame: a framed link to its page (as Netscape 3 had
           none, its fallback text inside is skipped). */
        char src[URL_MAX_ATTR], label[160], t[120];
        if (get_attr(a, alen, "src", src, sizeof(src)) && src[0] &&
            strncmp(src, "about:", 6) != 0 && strncmp(src, "javascript:", 11) != 0 &&
            strncmp(src, "data:", 5) != 0) {
            short old = (short)p->link;
            if (!get_attr(a, alen, "title", t, sizeof(t)) || !t[0]) {
                const char *u = strstr(src, "//") ? strstr(src, "//") + 2 : src;
                snprintf(t, sizeof(t), "%.48s%s", u, strlen(u) > 48 ? "..." : "");
            }
            collapse_spaces(t);
            snprintf(label, sizeof(label), "Inline frame: %s", t);
            p->link = new_link(p, src, "", 0);
            add_box(p, label);
            p->link = old;
            p->pending_space = 1;
        }
        return skip_raw(after, end, "iframe", NULL, 0);
    }
    if (!closing && name_is(name, "title")) {
        after = skip_raw(after, end, "title", p->doc->title, sizeof(p->doc->title));
        collapse_spaces(p->doc->title);
        return after;
    }
    if (!closing && name_is(name, "textarea")) {
        const char *body = after;
        after = skip_raw(after, end, "textarea", NULL, 0);
        textarea(p, a, alen, body, after, end);
        return after;
    }
    if (!closing && name_is(name, "select")) {
        const char *body = after;
        after = skip_raw(after, end, "select", NULL, 0);
        select_control(p, a, alen, body, after);
        return after;
    }
    if (name_is(name, "form")) {
        block(p, closing ? 1 : 0);
        if (closing)
            p->form = -1;
        else
            start_form(p, a, alen);
        return after;
    }

    /* Inline styles */
    if (name_is(name, "b") || name_is(name, "strong")) {
        if (closing) dec(&p->bold); else p->bold++;
    } else if (name_is(name, "i") || name_is(name, "em") || name_is(name, "cite") ||
               name_is(name, "var") || name_is(name, "dfn")) {
        if (closing) dec(&p->italic); else p->italic++;
    } else if (name_is(name, "u") || name_is(name, "ins")) {
        if (closing) dec(&p->underline); else p->underline++;
    } else if (name_is(name, "tt") || name_is(name, "code") || name_is(name, "kbd") || name_is(name, "samp")) {
        if (closing) dec(&p->fixed); else p->fixed++;
    } else if (name_is(name, "small")) {
        if (closing) dec(&p->small); else p->small++;
    } else if (name_is(name, "big")) {
        if (closing) dec(&p->big); else p->big++;
    } else if (name_is(name, "font")) {
        if (closing) {
            if (p->ncolors > 0) p->ncolors--;
        } else {
            unsigned long c = COLOR_DEFAULT;
            if (get_attr(a, alen, "color", v, sizeof(v)))
                c = html_parse_color(v);
            if (c == COLOR_DEFAULT && p->ncolors)
                c = p->colors[p->ncolors - 1];
            if (p->ncolors < MAX_NEST)
                p->colors[p->ncolors++] = c;
        }
    } else if (name_is(name, "a")) {
        if (closing) {
            flush_word(p);
            p->link = -1;
        } else if (get_attr(a, alen, "href", v, sizeof(v))) {
            flush_word(p);
            p->link = new_link(p, v, a, alen);
        }
    } else if (name_is(name, "map")) {
        p->map = -1;
        if (!closing && (get_attr(a, alen, "name", v, sizeof(v)) || get_attr(a, alen, "id", v, sizeof(v))) && v[0])
            p->map = pool_add(p, v[0] == '#' ? v + 1 : v, (long)strlen(v[0] == '#' ? v + 1 : v));
    } else if (name_is(name, "area") && !closing) {
        if (p->map >= 0)
            add_area(p, a, alen);

    /* Line and block structure */
    } else if (name_is(name, "br")) {
        line_break(p);
        if (get_attr(a, alen, "clear", v, sizeof(v)) && !ci_eq(v, "none")) {
            DocItem *c = add_structure(p, IT_CLEAR);
            if (c)
                c->space = (unsigned char)(ci_eq(v, "left") ? 1 : ci_eq(v, "right") ? 2 : 3);
        }
    } else if (name_is(name, "p")) {
        block(p, 2);
        p->para_align = closing ? -1 : parse_align(a, alen, -1);
    } else if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
        block(p, 2);
        if (closing) {
            p->heading = 0;
            p->para_align = -1;
        } else {
            p->heading = name[1] - '0';
            p->para_align = parse_align(a, alen, -1);
        }
    } else if (name_is(name, "center")) {
        block(p, 0);
        if (closing) pop_align(p); else push_align(p, AL_CENTER);
    } else if (name_is(name, "div") || name_is(name, "section") || name_is(name, "article") ||
               name_is(name, "header") || name_is(name, "footer") || name_is(name, "nav") ||
               name_is(name, "main") || name_is(name, "aside") || name_is(name, "figure") ||
               name_is(name, "noscript") ||
               name_is(name, "fieldset") || name_is(name, "figcaption")) {
        block(p, 0);
        if (closing) pop_align(p); else push_align(p, parse_align(a, alen, cur_align(p)));
    } else if (name_is(name, "address")) {
        block(p, 0);
        if (closing) dec(&p->italic); else p->italic++;
    } else if (name_is(name, "blockquote")) {
        block(p, 2);
        if (closing) dec(&p->indent); else p->indent++;
    } else if (name_is(name, "ul") || name_is(name, "menu") || name_is(name, "dir")) {
        if (closing) end_list(p); else start_list(p, 0, a, alen);
    } else if (name_is(name, "ol")) {
        if (closing) end_list(p); else start_list(p, 1, a, alen);
    } else if (name_is(name, "li")) {
        if (!closing) list_item(p);
    } else if (name_is(name, "dl")) {
        block(p, p->dd ? 0 : 1);
        if (closing) p->dd = 0;
    } else if (name_is(name, "dt")) {
        block(p, 0);
        if (!closing) p->dd = 0;
    } else if (name_is(name, "dd")) {
        block(p, 0);
        if (!closing) p->dd = 1;
    } else if (name_is(name, "pre") || name_is(name, "listing") || name_is(name, "xmp")) {
        block(p, 2);
        if (closing) {
            dec(&p->pre);
        } else {
            p->pre++;
            p->pre_skip_nl = 1;
            p->column = 0;
        }
    } else if (name_is(name, "hr")) {
        block(p, 1);
        add_item(p, IT_HR, NULL, 0);
        block(p, 1);
    } else if (name_is(name, "table")) {
        if (closing) close_table(p); else open_table(p, a, alen);
    } else if (name_is(name, "tr")) {
        if (p->ntables) {
            if (closing) close_row(p); else open_row(p, a, alen);
        }
    } else if (name_is(name, "td") || name_is(name, "th")) {
        if (p->ntables) {
            if (closing) close_cell(p); else open_cell(p, a, alen, name_is(name, "th"));
        }
    } else if (name_is(name, "caption")) {
        /* shown as a centred line above the table's cells */
        if (p->ntables) {
            if (closing) {
                close_row(p);
            } else {
                close_row(p);
                open_cell(p, "align=center", 12, 2);
            }
        }

    /* Replaced elements */
    } else if (name_is(name, "img") && !closing) {
        add_image(p, a, alen);
    } else if (name_is(name, "input") && !closing) {
        input_box(p, a, alen);

    /* Document-level */
    } else if (name_is(name, "body") && !closing) {
        Doc *d = p->doc;
        if (get_attr(a, alen, "bgcolor", v, sizeof(v))) d->bgcolor = html_parse_color(v);
        if (get_attr(a, alen, "text", v, sizeof(v)))    d->text_color = html_parse_color(v);
        if (get_attr(a, alen, "link", v, sizeof(v)))    d->link_color = html_parse_color(v);
        if (get_attr(a, alen, "vlink", v, sizeof(v)))   d->vlink_color = html_parse_color(v);
        {
            char u[URL_MAX_ATTR];
            if (!p->bg_css && get_attr(a, alen, "background", u, sizeof(u)))
                set_bg_image(p, u);
        }
    } else if (name_is(name, "meta") && !closing) {
        char c[URL_MAX_ATTR];
        int secs;
        if (get_attr(a, alen, "http-equiv", v, sizeof(v)) && ci_eq(v, "refresh") &&
            get_attr(a, alen, "content", c, sizeof(c)) && p->doc->refresh_secs < 0) {
            char target[URL_MAX_ATTR];
            if (html_parse_refresh(c, &secs, target, sizeof(target)) == 0) {
                p->doc->refresh_secs = secs;
                p->doc->refresh_url = target[0] ? pool_add(p, target, (long)strlen(target)) : -1;
            }
        }
    } else if (name_is(name, "base") && !closing) {
        if (get_attr(a, alen, "href", v, sizeof(v)))
            p->doc->base = pool_add(p, v, (long)strlen(v));
        if (get_attr(a, alen, "target", v, sizeof(v)) && v[0])
            p->doc->base_target = pool_add(p, v, (long)strlen(v));
    } else if (name_is(name, "frameset") || (name_is(name, "frame") && !closing)) {
        Doc *d = p->doc;
        DocFrame *f;
        if (closing) {
            if (p->frameset >= 0)
                p->frameset = d->frames[p->frameset].parent;
        } else if ((name_is(name, "frame") ? p->frameset >= 0 : (p->frameset >= 0 || d->nframes == 0)) &&
                   d->nframes < DOC_MAX_FRAMES &&
                   (f = grow_array(p, (void **)&d->frames, &d->frames_cap, d->nframes, sizeof(DocFrame)))) {
            memset(f, 0, sizeof(*f));
            f->parent = (short)p->frameset;
            f->sizes = f->src = f->name = -1;
            if (name_is(name, "frameset")) {
                f->is_set = 1;
                if (get_attr(a, alen, "cols", v, sizeof(v)) && v[0]) {
                    f->by_cols = 1;
                    f->sizes = pool_add(p, v, (long)strlen(v));
                } else if (get_attr(a, alen, "rows", v, sizeof(v)) && v[0]) {
                    f->sizes = pool_add(p, v, (long)strlen(v));
                }
                f->border = !((get_attr(a, alen, "frameborder", v, sizeof(v)) && (v[0] == '0' || ci_eq(v, "no"))) ||
                              (get_attr(a, alen, "border", v, sizeof(v)) && v[0] == '0'));
                if (f->parent >= 0 && !d->frames[f->parent].border)
                    f->border = 0;
                p->frameset = (int)d->nframes;
            } else {
                if (get_attr(a, alen, "src", v, sizeof(v)) && v[0])
                    f->src = pool_add(p, v, (long)strlen(v));
                if (get_attr(a, alen, "name", v, sizeof(v)) && v[0])
                    f->name = pool_add(p, v, (long)strlen(v));
            }
            d->nframes++;
        }
    } else if (name_is(name, "plaintext") && !closing) {
        /* Everything after this is plain text. */
        block(p, 2);
        p->pre++;
        p->pre_skip_nl = 1;
        while (after < end)
            text_char(p, (unsigned char)*after++);
    }
    return after;
}

/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* CSS: the open elements                                              */

static int in_list(const char *tag, const char *const *list)
{
    for (; *list; list++)
        if (strcmp(tag, *list) == 0)
            return 1;
    return 0;
}

static const char *const void_tags[] = { "area", "base", "br", "col", "embed", "hr", "img", "input",
    "link", "meta", "param", "source", "track", "wbr", "keygen", "basefont", "frame", "isindex",
    "spacer", "bgsound", NULL };
/* Tags whose content the parser reads itself, up to their end tag */
static const char *const raw_tags[] = { "script", "style", "title", "textarea", "select", "iframe", NULL };
/* Blocks that display: inline turns into plain runs of text */
static const char *const inlinable[] = { "p", "div", "li", "ul", "ol", "dl", "dt", "dd", "h1", "h2",
    "h3", "h4", "h5", "h6", "center", "blockquote", "address", "header", "footer", "nav", "section",
    "article", "aside", "main", "figure", "figcaption", NULL };
/* Elements that end an open <p> */
static const char *const closes_p[] = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol",
    "dl", "table", "pre", "blockquote", "form", "center", "address", "header", "footer", "section",
    "article", "nav", "aside", "main", "figure", "fieldset", "menu", "dir", "listing", "xmp", NULL };
static const char *const inline_tags[] = { "a", "span", "b", "i", "u", "em", "strong", "font",
    "label", "small", "big", "code", "tt", "kbd", "samp", "cite", "abbr", "acronym", "sub", "sup",
    "var", "dfn", "q", "s", "strike", "time", "mark", NULL };
static const char *const block_tags[] = { "p", "div", "li", "ul", "ol", "dl", "dt", "dd", "h1", "h2",
    "h3", "h4", "h5", "h6", "center", "blockquote", "address", "header", "footer", "nav", "section",
    "article", "aside", "main", "figure", "figcaption", "pre", "caption", "form", "fieldset", NULL };
/* Table parts are never hidden: that would unbalance the table */
static const char *const keep_shown[] = { "tr", "td", "th", "tbody", "thead", "tfoot", "caption",
    "body", "html", NULL };

static int to_size(int css_size)
{
    switch (css_size) {
    case CSS_SIZE_SMALL: return SZ_SMALL;
    case CSS_SIZE_H3:    return SZ_H3;
    case CSS_SIZE_H2:    return SZ_H2;
    case CSS_SIZE_H1:    return SZ_H1;
    }
    return SZ_NORMAL;
}

/* What the open elements make text look like, innermost first: a CSS
   value, or what the tag itself does. CSS_UNSET leaves it to the
   counters, which are right for plain HTML. */
static void recompute(Parser *p)
{
    static const char *const bold_tags[] = { "b", "strong", "th", "h1", "h2", "h3", "h4", "h5", "h6", NULL };
    static const char *const italic_tags[] = { "i", "em", "cite", "var", "dfn", "address", NULL };
    static const char *const fixed_tags[] = { "tt", "code", "kbd", "samp", "pre", "listing", "xmp", NULL };
    static const char *const underline_tags[] = { "u", "ins", NULL };
    int i, any_css = 0;
    p->eff_bold = p->eff_italic = p->eff_fixed = p->eff_underline = p->eff_size = CSS_UNSET;
    for (i = 0; i < p->nelems && !any_css; i++) {
        const Elem *e = &p->elems[i];
        any_css = e->bold != CSS_UNSET || e->italic != CSS_UNSET || e->fixed != CSS_UNSET ||
                  e->underline != CSS_UNSET || e->size != CSS_UNSET;
    }
    if (!any_css)
        return;
    for (i = p->nelems - 1; i >= 0; i--) {
        const Elem *e = &p->elems[i];
        if (p->eff_bold == CSS_UNSET)
            p->eff_bold = e->bold != CSS_UNSET ? e->bold : in_list(e->tag, bold_tags) ? 1 : CSS_UNSET;
        if (p->eff_italic == CSS_UNSET)
            p->eff_italic = e->italic != CSS_UNSET ? e->italic : in_list(e->tag, italic_tags) ? 1 : CSS_UNSET;
        if (p->eff_fixed == CSS_UNSET)
            p->eff_fixed = e->fixed != CSS_UNSET ? e->fixed : in_list(e->tag, fixed_tags) ? 1 : CSS_UNSET;
        if (p->eff_underline == CSS_UNSET)
            p->eff_underline = e->underline != CSS_UNSET ? e->underline :
                               in_list(e->tag, underline_tags) ? 1 : CSS_UNSET;
        if (p->eff_size == CSS_UNSET) {
            if (e->size != CSS_UNSET)
                p->eff_size = (signed char)to_size(e->size);
            else if (e->tag[0] == 'h' && e->tag[1] >= '1' && e->tag[1] <= '6' && !e->tag[2])
                p->eff_size = (signed char)(e->tag[1] == '1' ? SZ_H1 : e->tag[1] == '2' ? SZ_H2 :
                                            e->tag[1] == '3' ? SZ_H3 : e->tag[1] == '4' ? SZ_NORMAL : SZ_SMALL);
            else if (strcmp(e->tag, "small") == 0)
                p->eff_size = SZ_SMALL;
            else if (strcmp(e->tag, "big") == 0)
                p->eff_size = SZ_H3;
        }
    }
}

/* Close the top element: undo what it did, and act on its end tag
   unless it was hidden or skipped. */
static void pop_elem(Parser *p, const char *end)
{
    Elem *e = &p->elems[p->nelems - 1];
    int act = !e->in_hidden && !e->skip, has_float = e->has_float, flex_item = e->flex_item;
    char tag[16];
    strcpy(tag, e->tag);
    if (e->flex_level) {
        while (p->ntables >= e->flex_level)
            close_table(p);
    }
    if (e->has_bg) {
        flush_word(p);
        add_item(p, IT_BG_END, NULL, 0);
        p->at_line_start = 1;
        p->pending_space = 0;
    }
    if (e->made_block && !e->in_hidden)
        block(p, 0);
    if (e->saved_ncolors >= 0 && p->ncolors > e->saved_ncolors)
        p->ncolors = e->saved_ncolors;
    if (e->saved_no_bullets >= 0)
        p->no_bullets = e->saved_no_bullets;
    if (e->saved_naligns >= 0 && p->naligns > e->saved_naligns)
        p->naligns = e->saved_naligns;
    if (e->own_hidden)
        p->hidden--;
    p->nelems--;
    recompute(p);
    if (act)
        tag_action(p, tag, 1, "", 0, end, end);
    if (flex_item && p->nelems > 0 && p->elems[p->nelems - 1].flex_level == p->ntables &&
        p->ntables && p->tables[p->ntables - 1].in_cell)
        close_cell(p);                   /* only the cell of its own flex row */
    if (has_float) {
        flush_word(p);
        add_structure(p, IT_FLOAT_END);
        p->at_line_start = 0;
        p->pending_space = 1;
    }
}

/* The innermost open 'tag' before any of 'stops', or -1. */
static int find_open(const Parser *p, const char *tag, const char *const *stops)
{
    int i;
    for (i = p->nelems - 1; i >= 0; i--) {
        if (strcmp(p->elems[i].tag, tag) == 0)
            return i;
        if (stops && in_list(p->elems[i].tag, stops))
            return -1;
    }
    return -1;
}

static void close_to(Parser *p, int k, const char *end)
{
    while (k >= 0 && p->nelems > k)
        pop_elem(p, end);
}

/* Tags that end open ones without saying so: <p> before a block, a new
   <li>, <dt>/<dd>, <tr>, <td>/<th>, <option>. */
static void implied_ends(Parser *p, const char *tag, const char *end)
{
    static const char *const p_stops[] = { "td", "th", "table", "button", "body", "html", "li", "dd", NULL };
    static const char *const li_stops[] = { "ul", "ol", "menu", "dir", "table", "td", "th", NULL };
    static const char *const dl_stops[] = { "dl", "table", "td", "th", NULL };
    static const char *const tr_stops[] = { "table", NULL };
    static const char *const td_stops[] = { "tr", "table", NULL };
    static const char *const opt_stops[] = { "select", NULL };
    if (in_list(tag, closes_p))
        close_to(p, find_open(p, "p", p_stops), end);
    if (strcmp(tag, "li") == 0)
        close_to(p, find_open(p, "li", li_stops), end);
    if (strcmp(tag, "dt") == 0 || strcmp(tag, "dd") == 0) {
        int a = find_open(p, "dt", dl_stops), b = find_open(p, "dd", dl_stops);
        close_to(p, a > b ? a : b, end);
    }
    if (strcmp(tag, "tr") == 0)
        close_to(p, find_open(p, "tr", tr_stops), end);
    if (strcmp(tag, "td") == 0 || strcmp(tag, "th") == 0) {
        int a = find_open(p, "td", td_stops), b = find_open(p, "th", td_stops);
        close_to(p, a > b ? a : b, end);
    }
    if (strcmp(tag, "option") == 0)
        close_to(p, find_open(p, "option", opt_stops), end);
}

/* The style the sheets and the style attribute give an element with
   these attributes, inside the open ones. Fills e's id and classes. */
static void style_for(Parser *p, const char *tag, const char *a, int alen, Elem *e, CssStyle *st)
{
    static CssElem chain[MAX_ELEMS + 1];
    static char style[1024];
    int i, n = 0, has_style;
    char v[8];

    e->id[0] = e->classes[0] = '\0';
    snprintf(e->attrs, sizeof(e->attrs), "%.*s", alen < (int)sizeof(e->attrs) - 1 ? alen : (int)sizeof(e->attrs) - 1, a);
    has_style = p->view_width > 0 && get_attr(a, alen, "style", style, sizeof(style));
    if (!p->css && !has_style) {
        css_style_init(st);
    } else {
        get_attr(a, alen, "id", e->id, sizeof(e->id));
        get_attr(a, alen, "class", e->classes, sizeof(e->classes));
        for (i = 0; i < p->nelems; i++, n++) {
            chain[n].tag = p->elems[i].tag;
            chain[n].id = p->elems[i].id[0] ? p->elems[i].id : NULL;
            chain[n].classes = p->elems[i].classes[0] ? p->elems[i].classes : NULL;
            chain[n].attrs = p->elems[i].attrs;
            chain[n].attrs_len = (int)strlen(p->elems[i].attrs);
        }
        chain[n].tag = tag;
        chain[n].id = e->id[0] ? e->id : NULL;
        chain[n].classes = e->classes[0] ? e->classes : NULL;
        chain[n].attrs = a;
        chain[n].attrs_len = alen;
        css_compute(p->css, chain, n + 1, has_style ? style : NULL, st);
        /* moved off the page or clipped to nothing (skip links, text only
           for screen readers): not shown */
        if ((st->position == CSS_POS_ABSOLUTE || st->position == CSS_POS_FIXED) &&
            (st->clipped == 1 || (st->width != CSS_UNSET && !st->width_pct && st->width <= 1) ||
             (st->off[0] != CSS_OFF_UNSET && st->off[0] <= -999) ||
             (st->off[1] != CSS_OFF_UNSET && st->off[1] <= -999) ||
             (st->off[3] != CSS_OFF_UNSET && st->off[3] <= -999)))
            st->display = CSS_DISPLAY_NONE;
    }
    if (get_attr(a, alen, "hidden", v, sizeof(v)))
        st->display = CSS_DISPLAY_NONE;
}

/* Colours, widths and alignment from CSS on the table item just added. */
static void style_box(Parser *p, const char *tag, const CssStyle *st)
{
    Doc *d = p->doc;
    DocBox *b;
    if (!d->nboxes || (st->background == CSS_NO_COLOR && st->width == CSS_UNSET &&
                       st->align == CSS_UNSET && st->nowrap == CSS_UNSET && st->floating == CSS_UNSET))
        return;
    b = &d->boxes[d->nboxes - 1];
    if (strcmp(tag, "table") == 0 && st->floating != CSS_UNSET) {
        b->floated = st->floating != CSS_FLOAT_NONE;
        if (b->floated)
            b->align = (unsigned char)(st->floating == CSS_FLOAT_LEFT ? AL_LEFT : AL_RIGHT);
    }
    if (st->background != CSS_NO_COLOR) {
        b->bgcolor = st->background;
        if (p->ntables && strcmp(tag, "tr") == 0)
            p->tables[p->ntables - 1].row_bg = st->background;
        else if (p->ntables && strcmp(tag, "table") == 0)
            p->tables[p->ntables - 1].table_bg = st->background;
    }
    if (st->width != CSS_UNSET && strcmp(tag, "tr") != 0) {
        b->width = st->width;
        b->width_pct = st->width_pct;
    }
    if (st->align != CSS_UNSET && strcmp(tag, "table") != 0) {
        b->align = (unsigned char)st->align;
        if (p->ntables && strcmp(tag, "tr") == 0)
            p->tables[p->ntables - 1].row_align = (unsigned char)st->align;
        else if ((strcmp(tag, "td") == 0 || strcmp(tag, "th") == 0) && p->naligns > 0 && p->naligns <= MAX_NEST)
            p->aligns[p->naligns - 1] = st->align;      /* what the cell started with */
    }
    if (st->nowrap == 1)
        b->nowrap = 1;
}

static const char *handle_tag(Parser *p, const char *name, int closing,
                              const char *a, int alen, const char *after, const char *end)
{
    CssStyle st;
    Elem *e;
    int was_hidden = p->hidden > 0, i;

    flush_word(p);
    if (closing) {
        for (i = p->nelems - 1; i >= 0; i--)
            if (strcmp(p->elems[i].tag, name) == 0)
                break;
        if (i < 0)                       /* not open (or too deep to follow) */
            return was_hidden ? after : tag_action(p, name, 1, a, alen, after, end);
        close_to(p, i + 1, after);       /* the ones left open inside it */
        pop_elem(p, after);
        return after;
    }

    if (in_list(name, void_tags)) {
        if (was_hidden)
            return after;
        p->void_float = CSS_UNSET;
        if (p->css || alen > 4) {
            Elem tmp;
            style_for(p, name, a, alen, &tmp, &st);
            if (st.display == CSS_DISPLAY_NONE || st.hidden == 1)
                return after;
            p->void_float = st.floating;
        }
        if (strcmp(name, "hr") == 0)
            implied_ends(p, name, after);
        after = tag_action(p, name, 0, a, alen, after, end);
        p->void_float = CSS_UNSET;
        return after;
    }

    if (!was_hidden)
        implied_ends(p, name, after);
    if (p->nelems == MAX_ELEMS) {        /* too deep to follow: as before */
        if (was_hidden)
            return in_list(name, raw_tags) ? skip_raw(after, end, name, NULL, 0) : after;
        return tag_action(p, name, 0, a, alen, after, end);
    }

    e = &p->elems[p->nelems];
    memset(e, 0, sizeof(*e));
    snprintf(e->tag, sizeof(e->tag), "%s", name);
    e->saved_ncolors = e->saved_naligns = -1;
    e->saved_no_bullets = -1;
    e->bold = e->italic = e->fixed = e->underline = e->size = CSS_UNSET;
    if (was_hidden) {
        css_style_init(&st);
        e->in_hidden = 1;
    } else {
        style_for(p, name, a, alen, e, &st);
        if ((st.display == CSS_DISPLAY_NONE || st.hidden == 1) && !in_list(name, keep_shown)) {
            e->in_hidden = e->own_hidden = 1;
            p->hidden++;
        }
    }
    p->nelems++;

    if (e->in_hidden) {
        if (in_list(name, raw_tags)) {   /* skip what it holds, and its end tag */
            after = skip_raw(after, end, name, NULL, 0);
            if (e->own_hidden)
                p->hidden--;
            p->nelems--;
        }
        return after;
    }

    /* what CSS changes */
    e->bold = st.bold;
    e->italic = st.italic;
    e->fixed = st.fixed;
    e->underline = st.underline;
    e->size = st.size;
    if (strcmp(name, "body") == 0 || strcmp(name, "html") == 0) {
        if (st.background != CSS_NO_COLOR)
            p->doc->bgcolor = st.background;
        if (st.color != CSS_NO_COLOR)
            p->doc->text_color = st.color;
        if (st.bg_url != CSS_URL_UNSET)
            p->bg_css = 1;
        if (st.bg_url == CSS_URL_NONE) {
            p->doc->bg_image = -1;
        } else if (st.bg_url != CSS_URL_UNSET) {
            char u[URL_MAX_ATTR];
            if (css_bg_url(p->css, &st, u, sizeof(u)))
                set_bg_image(p, u);
        }
    }
    if (st.display == CSS_DISPLAY_INLINE && in_list(name, inlinable)) {
        e->skip = 1;
        p->pending_space = 1;
    } else if ((st.display == CSS_DISPLAY_BLOCK || st.display == CSS_DISPLAY_FLEX ||
                st.display == CSS_DISPLAY_GRID) && in_list(name, inline_tags)) {
        e->made_block = 1;
        block(p, 0);
    }
    recompute(p);

    if (st.list_none != CSS_UNSET) {
        e->saved_no_bullets = (signed char)p->no_bullets;   /* inherited by what's inside */
        p->no_bullets = st.list_none;
    }
    if (p->nelems >= 2 && p->elems[p->nelems - 2].flex_level &&
        p->ntables == p->elems[p->nelems - 2].flex_level && !e->skip) {
        Elem *g = &p->elems[p->nelems - 2];
        if (g->grid_cols > 1) {
            /* a grid item: a new row after every grid_cols, columns shared out evenly */
            char ca[40];
            if (g->grid_n > 0 && g->grid_n % g->grid_cols == 0)
                open_row(p, "", 0);
            if (g->grid_n < 30000)
                g->grid_n++;
            snprintf(ca, sizeof ca, "valign=top width=%d%%", 100 / g->grid_cols);
            open_cell(p, ca, (int)strlen(ca), 0);
        } else {
            open_cell(p, "valign=top", 10, 0);   /* a flex item: a cell of the row */
        }
        e = &p->elems[p->nelems - 1];
        e->flex_item = 1;
    }
    if (!e->skip && !in_list(name, raw_tags)) {
        long boxes = p->doc->nboxes;
        after = tag_action(p, name, 0, a, alen, after, end);
        if (p->doc->nboxes > boxes)
            style_box(p, name, &st);
    }
    /* After the tag's own work (a table cell saves the colours and
       alignment it starts with, and puts them back at its end). */
    e = &p->elems[p->nelems - 1];
    if (st.color != CSS_NO_COLOR && strcmp(name, "body") != 0 && strcmp(name, "html") != 0 &&
        p->ncolors < MAX_NEST) {
        e->saved_ncolors = (short)p->ncolors;
        p->colors[p->ncolors++] = st.color;
    }
    if (st.align != CSS_UNSET && (in_list(name, block_tags) || e->made_block)) {
        e->saved_naligns = (short)p->naligns;
        push_align(p, st.align);
    }
    if (st.clear != CSS_UNSET && st.clear != 0 && !e->skip) {
        DocItem *c;
        flush_word(p);
        if ((c = add_structure(p, IT_CLEAR)) != NULL)
            c->space = (unsigned char)st.clear;
    }
    e->positioned = st.position == CSS_POS_RELATIVE || st.position == CSS_POS_ABSOLUTE ||
                    st.position == CSS_POS_FIXED || st.position == CSS_POS_STICKY;
    if ((st.position == CSS_POS_ABSOLUTE || st.position == CSS_POS_FIXED) && st.display != CSS_DISPLAY_NONE)
        st.floating = CSS_FLOAT_POSITIONED;
    if ((st.floating == CSS_FLOAT_LEFT || st.floating == CSS_FLOAT_RIGHT ||
         st.floating == CSS_FLOAT_POSITIONED) && !e->skip &&
        strcmp(name, "table") != 0 && strcmp(name, "body") != 0 && strcmp(name, "html") != 0 &&
        !in_list(name, raw_tags) && !(p->ntables && !p->tables[p->ntables - 1].in_cell)) {
        DocBox *b = NULL;
        int bi = -1;
        DocItem *it;
        flush_word(p);
        if ((st.width != CSS_UNSET || st.floating == CSS_FLOAT_POSITIONED) &&
            (bi = add_docbox(p, "", 0, &b)) >= 0 && b) {
            if (st.width != CSS_UNSET) {
                b->width = st.width;
                b->width_pct = st.width_pct;
            }
            if (st.floating == CSS_FLOAT_POSITIONED) {
                /* offsets from the page; inside another positioned element
                   they would be from that, which we don't know: left where it is */
                int anc = 0;
                for (int k = 0; k < p->nelems - 1; k++)
                    if (p->elems[k].positioned)
                        anc = 1;
                for (int k = 0; k < 4; k++)
                    b->box[k] = anc || st.off[k] == CSS_OFF_UNSET ? POS_UNSET : st.off[k];
            }
        }
        it = add_structure(p, IT_FLOAT_START);
        if (it) {
            it->align = (unsigned char)(st.floating == CSS_FLOAT_POSITIONED ? AL_CENTER :
                                        st.floating == CSS_FLOAT_LEFT ? AL_LEFT : AL_RIGHT);
            it->image = (short)bi;
            e->has_float = 1;
        }
        p->at_line_start = 1;
        p->pending_space = 0;
    }
    int has_box = 0;
    for (int k = 0; k < 8; k++)
        if (st.box[k] > 0 || st.box[k] == CSS_AUTO)
            has_box = 1;
    if ((st.width != CSS_UNSET || st.max_width != CSS_UNSET) && st.floating != CSS_FLOAT_LEFT &&
        st.floating != CSS_FLOAT_RIGHT)
        has_box = 1;
    if (!strcmp(name, "body") || !strcmp(name, "html") || !strcmp(name, "table") ||
        !strcmp(name, "tr") || !strcmp(name, "td") || !strcmp(name, "th") || e->has_float)
        has_box = 0;                     /* these have their own spacing */
    if ((st.background != CSS_NO_COLOR || has_box) && (in_list(name, block_tags) || e->made_block) &&
        !e->skip && !(p->ntables && !p->tables[p->ntables - 1].in_cell)) {
        DocItem *it;
        DocBox *b = NULL;
        int bi = -1;
        flush_word(p);
        if (has_box && (bi = add_docbox(p, "", 0, &b)) >= 0 && b) {
            for (int k = 0; k < 8; k++)
                b->box[k] = (short)(st.box[k] == CSS_AUTO ? BOX_AUTO : st.box[k] > 0 ? st.box[k] : 0);
            b->width = (short)(st.width != CSS_UNSET ? st.width : 0);
            b->width_pct = st.width_pct;
            b->max_width = (short)(st.max_width != CSS_UNSET ? st.max_width : 0);
            b->max_width_pct = st.max_width_pct;
        }
        it = add_item(p, IT_BG_START, NULL, 0);
        if (it) {
            it->color = st.background != CSS_NO_COLOR ? st.background : COLOR_DEFAULT;
            it->image = (short)bi;
            e->has_bg = 1;
        }
        p->at_line_start = 1;
        p->pending_space = 0;
    }
    if (((st.display == CSS_DISPLAY_FLEX && st.flex_column != 1) ||
         (st.display == CSS_DISPLAY_GRID && st.grid_cols != CSS_UNSET && st.grid_cols != 1)) &&
        !e->skip && !in_list(name, raw_tags) &&
        strcmp(name, "table") != 0 && strcmp(name, "tr") != 0 && strcmp(name, "td") != 0 &&
        strcmp(name, "th") != 0 && strcmp(name, "body") != 0 && strcmp(name, "html") != 0 &&
        p->ntables < MAX_TABLES) {
        /* a flex row: its items side by side, as the cells of a table */
        flush_word(p);
        if (st.display == CSS_DISPLAY_GRID && st.grid_cols > 1)
            open_table(p, "border=0 cellpadding=0 cellspacing=4 width=100%", 47);   /* a grid fills its box */
        else
            open_table(p, "border=0 cellpadding=0 cellspacing=4", 37);
        e = &p->elems[p->nelems - 1];
        e->flex_level = (unsigned char)p->ntables;
        e->grid_cols = (unsigned char)(st.display == CSS_DISPLAY_GRID && st.grid_cols > 1 ? st.grid_cols : 0);
        e->grid_n = 0;
    }
    if (in_list(name, raw_tags) && !e->skip) {
        /* it reads its own end tag: close it here, without acting again */
        after = tag_action(p, name, 0, a, alen, after, end);
        e->skip = 1;
        pop_elem(p, after);
    }
    return after;
}

/* Find the end of a raw element's text: the start of its end tag. */
static const char *raw_text_end(const char *body, const char *end, const char *name)
{
    size_t n = strlen(name);
    const char *s;
    for (s = body; s + 1 < end; s++)
        if (s[0] == '<' && s[1] == '/' && (size_t)(end - s) > n + 1 && ci_prefix(s + 2, name, n))
            return s;
    return end;
}

static const char *skip_comment(const char *p, const char *end)
{
    const char *c = p + 3;
    while (c + 2 < end && !(c[0] == '-' && c[1] == '-' && c[2] == '>'))
        c++;
    return c;
}

/* All the <style> elements' text, after 'ext' (the linked sheets). */
static char *gather_styles(const char *s, long len, const char *ext, long ext_len, long *out_len)
{
    const char *end = s + len, *p = s;
    long cap = ext_len + 1024, n = 0;
    char *out = malloc((size_t)cap + 1);
    if (!out)
        return NULL;
    if (ext && ext_len > 0) {
        memcpy(out, ext, (size_t)ext_len);
        n = ext_len;
        out[n++] = '\n';
    }
    while (p < end) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt || end - lt < 7)
            break;
        p = lt + 1;
        if (ci_prefix(p, "script", 6)) {
            p = skip_raw(p, end, "script", NULL, 0);
        } else if (ci_prefix(p, "!--", 3)) {
            p = skip_comment(p, end);
        } else if (ci_prefix(p, "style", 5) && (isspace((unsigned char)p[5]) || p[5] == '>')) {
            const char *a = p + 5, *gt = memchr(a, '>', (size_t)(end - a)), *body, *te;
            char media[64];
            if (!gt)
                break;
            body = gt + 1;
            te = raw_text_end(body, end, "style");
            media[0] = '\0';
            get_attr(a, (int)(gt - a), "media", media, sizeof(media));
            if (!media[0] || strstr(media, "screen") || strstr(media, "all")) {
                long add = (long)(te - body);
                if (n + add + 2 > cap) {
                    char *no;
                    while (n + add + 2 > cap)
                        cap *= 2;
                    no = realloc(out, (size_t)cap + 1);
                    if (!no) {
                        free(out);
                        return NULL;
                    }
                    out = no;
                }
                memcpy(out + n, body, (size_t)add);
                n += add;
                out[n++] = '\n';
            }
            p = te;
        }
    }
    out[n] = '\0';
    *out_len = n;
    return out;
}

int html_find_stylesheets(const char *s, long len, char (*hrefs)[512], int max)
{
    const char *end = s + len, *p = s;
    int n = 0;
    while (p < end && n < max) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt || end - lt < 6)
            break;
        p = lt + 1;
        if (ci_prefix(p, "script", 6)) {
            p = skip_raw(p, end, "script", NULL, 0);
        } else if (ci_prefix(p, "!--", 3)) {
            p = skip_comment(p, end);
        } else if (ci_prefix(p, "link", 4) && isspace((unsigned char)p[4])) {
            const char *a = p + 4, *gt = memchr(a, '>', (size_t)(end - a));
            char rel[64], media[64];
            int k;
            if (!gt)
                break;
            rel[0] = media[0] = '\0';
            get_attr(a, (int)(gt - a), "rel", rel, sizeof(rel));
            get_attr(a, (int)(gt - a), "media", media, sizeof(media));
            for (k = 0; rel[k]; k++)
                rel[k] = (char)tolower((unsigned char)rel[k]);
            for (k = 0; media[k]; k++)
                media[k] = (char)tolower((unsigned char)media[k]);
            if (strstr(rel, "stylesheet") && !strstr(rel, "alternate") &&
                (!media[0] || strstr(media, "screen") || strstr(media, "all")) &&
                get_attr(a, (int)(gt - a), "href", hrefs[n], 512) && hrefs[n][0])
                n++;
            p = gt;
        }
    }
    return n;
}

int html_parse_refresh(const char *s, int *secs, char *url, int urllen)
{
    long n = 0;
    int digits = 0;
    const char *e;
    url[0] = '\0';
    while (*s == ' ' || *s == '\t')
        s++;
    while (*s >= '0' && *s <= '9') {
        if (n < 100000)
            n = n * 10 + (*s - '0');
        s++;
        digits++;
    }
    if (*s == '.')                          /* "2.5" counts as 2 */
        while (*++s >= '0' && *s <= '9')
            ;
    if (!digits)
        return -1;
    *secs = (int)n;
    while (*s == ' ' || *s == '\t' || *s == ';' || *s == ',')
        s++;
    if ((s[0] | 32) == 'u' && (s[1] | 32) == 'r' && (s[2] | 32) == 'l') {
        const char *q = s + 3;
        while (*q == ' ')
            q++;
        if (*q == '=') {
            s = q + 1;
            while (*s == ' ')
                s++;
        }
    }
    if (*s == '\'' || *s == '"') {
        char quote = *s++;
        e = strchr(s, quote);
        if (!e)
            e = s + strlen(s);
    } else {
        e = s + strlen(s);
        while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
            e--;
    }
    if (e - s >= urllen)
        e = s + urllen - 1;
    memcpy(url, s, (size_t)(e - s));
    url[e - s] = '\0';
    return 0;
}

static Doc *new_doc(void)
{
    Doc *d = calloc(1, sizeof(Doc));
    if (!d)
        return NULL;
    d->base = -1;
    d->base_target = -1;
    d->refresh_secs = -1;
    d->refresh_url = -1;
    d->bgcolor = d->text_color = d->link_color = d->vlink_color = COLOR_DEFAULT;
    d->bg_image = -1;
    return d;
}

static void init_parser(Parser *p, Doc *d)
{
    memset(p, 0, sizeof(*p));
    p->doc = d;
    p->link = -1;
    p->form = -1;
    p->frameset = -1;
    p->void_float = CSS_UNSET;
    p->map = -1;
    p->para_align = -1;
    p->at_line_start = 1;
    p->eff_bold = p->eff_italic = p->eff_fixed = p->eff_underline = p->eff_size = CSS_UNSET;
}

/* Give back what the doubling arrays didn't use: about a fifth of a
   page's memory, kept for as long as it is shown. */
static void *fit(void *a, long n, long *cap, size_t size)
{
    void *na;
    if (!a || n <= 0 || n >= *cap)
        return a;
    na = realloc(a, (size_t)n * size);
    if (!na)
        return a;
    *cap = n;
    return na;
}

static void doc_trim(Doc *d)
{
    long lc = d->links_cap;
    d->items = fit(d->items, d->nitems, &d->items_cap, sizeof(DocItem));
    d->pool = fit(d->pool, d->pool_len + 1, &d->pool_cap, 1);
    if (d->nlinks > 0 && d->nlinks < lc) {
        long *a = realloc(d->links, (size_t)d->nlinks * sizeof(long));
        long *b = realloc(d->link_targets, (size_t)d->nlinks * sizeof(long));
        if (a)
            d->links = a;
        if (b)
            d->link_targets = b;
        d->links_cap = d->nlinks;          /* both hold at least this many */
    }
    d->images = fit(d->images, d->nimages, &d->images_cap, sizeof(DocImage));
    d->boxes = fit(d->boxes, d->nboxes, &d->boxes_cap, sizeof(DocBox));
}

static Doc *finish(Parser *p, char *buf)
{
    flush_word(p);
    while (p->nelems) {                  /* backgrounds still open end here */
        if (p->elems[p->nelems - 1].has_bg)
            add_item(p, IT_BG_END, NULL, 0);
        p->nelems--;
    }
    css_free((CssSheet *)p->css);
    p->css = NULL;
    while (p->ntables)
        close_table(p);
    free(buf);
    if (p->failed) {
        doc_free(p->doc);
        return NULL;
    }
    doc_trim(p->doc);
    return p->doc;
}

static int doc_charset = TEXT_AUTO;

void doc_set_charset(int charset)
{
    doc_charset = charset;
}

Doc *doc_from_html(const char *src, long len)
{
    return doc_from_html_css(src, len, NULL, 0, 640);
}

Doc *doc_from_html_css(const char *src, long len, const char *css, long css_len, int view_width)
{
    Parser p;
    Doc *d = new_doc();
    char *buf;
    const char *s, *end;

    if (!d)
        return NULL;
    buf = text_decode(src, len, doc_charset != TEXT_AUTO ? doc_charset : text_meta_charset(src, len), &len);
    if (!buf) {
        free(d);
        return NULL;
    }
    init_parser(&p, d);
    {
        long sl = 0;
        char *styles = view_width > 0 ? gather_styles(buf, len, css, css_len, &sl) : NULL;
        if (styles && sl > 0)
            p.css = css_parse(styles, sl, view_width);
        free(styles);
        p.view_width = view_width;
    }

    s = buf;
    end = buf + len;
    while (s < end && !p.failed) {
        unsigned char c = (unsigned char)*s;

        if (c == '<' && s + 1 < end) {
            const char *t = s + 1;
            int closing = 0;

            if (*t == '!' || *t == '?') {
                if (end - t >= 3 && t[0] == '!' && t[1] == '-' && t[2] == '-') {
                    const char *close = t + 3;
                    while (close + 2 < end && !(close[0] == '-' && close[1] == '-' && close[2] == '>'))
                        close++;
                    s = close + 2 < end ? close + 3 : end;
                } else {
                    while (s < end && *s != '>')
                        s++;
                    if (s < end)
                        s++;
                }
                continue;
            }
            if (*t == '/') {
                closing = 1;
                t++;
            }
            if (t < end && isalpha((unsigned char)*t)) {
                char name[16];
                int n = 0;
                const char *attrs, *gt;
                char quote = 0;

                while (t < end && (isalnum((unsigned char)*t) || *t == '-' || *t == ':')) {
                    if (n < (int)sizeof(name) - 1)
                        name[n++] = (char)tolower((unsigned char)*t);
                    t++;
                }
                name[n] = '\0';
                attrs = t;
                gt = t;
                while (gt < end) {
                    if (quote) {
                        if (*gt == quote)
                            quote = 0;
                    } else if (*gt == '"' || *gt == '\'') {
                        /* only treat as a quote right after '=' (or spaces after it) */
                        const char *b = gt - 1;
                        while (b > attrs && isspace((unsigned char)*b))
                            b--;
                        if (*b == '=')
                            quote = *gt;
                    } else if (*gt == '>') {
                        break;
                    }
                    gt++;
                }
                s = handle_tag(&p, name, closing, attrs, (int)(gt - attrs), gt < end ? gt + 1 : end, end);
                continue;
            }
            /* A lone '<' is text. */
        }

        if (c == '&') {
            char ch[5];
            int used = decode_entity(s + 1, end, ch), k;
            if (used > 0) {
                /* A decoded character is never whitespace-collapsed, except
                   that &nbsp; (0xA0) stays a non-breaking space. */
                for (k = 0; ch[k]; k++) {
                    if (p.pre && ch[k] == '\n')
                        text_char(&p, (unsigned char)ch[k]);
                    else
                        add_char(&p, ch[k]);
                }
                s += used + 1;
                continue;
            }
        }

        text_char(&p, c);
        s++;
    }
    return finish(&p, buf);
}

Doc *doc_from_text(const char *src, long len)
{
    Parser p;
    Doc *d = new_doc();
    char *buf;
    long i;

    if (!d)
        return NULL;
    buf = text_decode(src, len, doc_charset, &len);
    if (!buf) {
        free(d);
        return NULL;
    }
    init_parser(&p, d);
    p.pre = 1;
    for (i = 0; i < len && !p.failed; i++)
        text_char(&p, (unsigned char)buf[i]);
    return finish(&p, buf);
}

void doc_free(Doc *doc)
{
    if (!doc)
        return;
    free(doc->items);
    free(doc->pool);
    free(doc->links);
    free(doc->link_targets);
    free(doc->areas);
    free(doc->coords);
    free(doc->frames);
    free(doc->frame_items);
    free(doc->images);
    free(doc->boxes);
    free(doc->forms);
    free(doc->controls);
    free(doc->options);
    free(doc);
}

const char *doc_str(const Doc *doc, long offset)
{
    return offset >= 0 && offset < doc->pool_len ? doc->pool + offset : "";
}

const char *doc_text(const Doc *doc, const DocItem *it)
{
    return it->len ? doc->pool + it->text : "";
}

const char *doc_link(const Doc *doc, int link)
{
    if (link < 0 || link >= doc->nlinks)
        return NULL;
    return doc->pool + doc->links[link];
}

const char *doc_image_src(const Doc *doc, int image)
{
    if (image < 0 || image >= doc->nimages)
        return NULL;
    return doc->pool + doc->images[image].src;
}

const char *doc_base(const Doc *doc)
{
    return doc->base >= 0 ? doc->pool + doc->base : NULL;
}

/* ------------------------------------------------------------------ */
/* Find                                                                */

static int fold(int c, int match_case)
{
    c &= 0xFF;
    if (match_case)
        return c;
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        return c + 32;                       /* ASCII and Latin-1 capitals */
    return c;
}

/* Build the searchable stream: text plus, for each char, the item it
   came from. */
static long build_stream(const Doc *doc, char **text, long **owner)
{
    long i, n = 0, cap = 0;
    char *t = NULL;
    long *o = NULL;
    for (i = 0; i < doc->nitems; i++) {
        const DocItem *it = &doc->items[i];
        int is_text = it->type == IT_TEXT || it->type == IT_BOX;
        long need = n + (is_text ? it->len : 0) + 2;
        if (need > cap) {
            long nc = cap ? cap * 2 : 4096;
            char *nt;
            long *no;
            while (nc < need)
                nc *= 2;
            nt = realloc(t, (size_t)nc);
            if (!nt)
                break;
            t = nt;
            no = realloc(o, (size_t)nc * sizeof(long));
            if (!no)
                break;
            o = no;
            cap = nc;
        }
        if (is_text) {
            if (it->space && n && t[n - 1] != ' ') {
                t[n] = ' ';
                o[n++] = i;
            }
            memcpy(t + n, doc_text(doc, it), (size_t)it->len);
            {
                long k;
                for (k = 0; k < it->len; k++)
                    o[n + k] = i;
            }
            n += it->len;
        } else if (n && t[n - 1] != ' ') {
            t[n] = ' ';                      /* line breaks count as spaces */
            o[n++] = i;
        }
    }
    *text = t;
    *owner = o;
    return n;
}

int doc_find(const Doc *doc, const char *needle, int match_case, long from, DocMatch *m)
{
    char nd[256];
    char *t;
    long *o, n, i;
    int nl = 0, found = 0;

    /* the needle, with runs of spaces made single and the ends trimmed */
    while (*needle == ' ')
        needle++;
    for (; *needle && nl < (int)sizeof(nd) - 1; needle++)
        if (*needle != ' ' || (nl && nd[nl - 1] != ' '))
            nd[nl++] = *needle;
    while (nl && nd[nl - 1] == ' ')
        nl--;
    nd[nl] = '\0';
    if (!nl || !doc)
        return 0;

    n = build_stream(doc, &t, &o);
    if (from < 0)
        from = 0;
    for (i = from; t && i + nl <= n; i++) {
        int k;
        for (k = 0; k < nl; k++)
            if (fold((unsigned char)t[i + k], match_case) != fold((unsigned char)nd[k], match_case))
                break;
        if (k == nl) {
            long a = i, b = i + nl - 1;
            while (a < b && t[a] == ' ')
                a++;
            m->pos = i;
            m->first = o[a];
            m->last = o[b];
            found = 1;
            break;
        }
    }
    free(t);
    free(o);
    return found;
}

long doc_find_pos(const Doc *doc, long item)
{
    char *t;
    long *o, n, i, pos = 0;
    n = build_stream(doc, &t, &o);
    for (i = 0; i < n; i++)
        if (o[i] >= item) {
            pos = i;
            break;
        }
    if (i == n)
        pos = n;
    free(t);
    free(o);
    return pos;
}

int doc_frame_of_item(const Doc *doc, long item)
{
    int k;
    for (k = 0; k < doc->nframe_items; k++)
        if (item >= doc->frame_items[2 * k] && item < doc->frame_items[2 * k + 1])
            return k;
    return -1;
}

const char *doc_link_target(const Doc *doc, int link)
{
    if (link < 0 || link >= doc->nlinks || !doc->link_targets || doc->link_targets[link] < 0)
        return "";
    return doc->pool + doc->link_targets[link];
}

int doc_frame_count(const Doc *doc)
{
    long i;
    int n = 0;
    for (i = 0; i < doc->nframes; i++)
        n += !doc->frames[i].is_set;
    return n;
}

const char *doc_frame_src(const Doc *doc, int n)
{
    long i;
    for (i = 0; i < doc->nframes; i++)
        if (!doc->frames[i].is_set && n-- == 0)
            return doc_str(doc, doc->frames[i].src);
    return "";
}

/* ------------------------------------------------------------------ */
/* Frames into one document                                            */

typedef struct {
    Parser p;                    /* for the pool and arrays of the new document */
    const Doc *top;
    Doc *const *docs;
    int ndocs;
    DocResolveFn resolve;
    void *ctx;
    int leaf;                    /* frames placed so far */
} Composer;

static long copy_str(Composer *c, const Doc *from, long off)
{
    const char *s;
    if (off < 0)
        return -1;
    s = from->pool + off;
    return pool_add(&c->p, s, (long)strlen(s));
}

static long absolute(Composer *c, const Doc *from, int frame, long off)
{
    char out[URL_MAX_ATTR];
    c->resolve(c->ctx, doc_base(from), frame, off >= 0 ? from->pool + off : "", out, sizeof(out));
    return pool_add(&c->p, out, (long)strlen(out));
}

/* "#n" for the frame a target names (from: the frame it is in). */
static long target_for(Composer *c, const char *t, int from)
{
    char buf[16];
    long i;
    int n = 0;
    if (!t || !*t || ci_eq(t, "_self")) {
        snprintf(buf, sizeof(buf), "#%d", from);
        return pool_add(&c->p, buf, (long)strlen(buf));
    }
    for (i = 0; i < c->top->nframes; i++) {
        const DocFrame *f = &c->top->frames[i];
        if (f->is_set)
            continue;
        if (f->name >= 0 && strcmp(c->top->pool + f->name, t) == 0) {
            snprintf(buf, sizeof(buf), "#%d", n);
            return pool_add(&c->p, buf, (long)strlen(buf));
        }
        n++;
    }
    /* _top, _parent, _blank and names we don't have: the whole window */
    return pool_add(&c->p, "_top", 4);
}

static DocItem *raw_item(Composer *c, int type)
{
    Doc *d = c->p.doc;
    DocItem *it = grow_array(&c->p, (void **)&d->items, &d->items_cap, d->nitems, sizeof(DocItem));
    if (!it)
        return NULL;
    memset(it, 0, sizeof(*it));
    it->type = (unsigned char)type;
    it->link = -1;
    it->color = COLOR_DEFAULT;
    d->nitems++;
    return it;
}

/* A table, row or cell item with its box. */
static DocBox *struct_item(Composer *c, int type)
{
    Doc *d = c->p.doc;
    DocItem *it;
    DocBox *b = grow_array(&c->p, (void **)&d->boxes, &d->boxes_cap, d->nboxes, sizeof(DocBox));
    if (!b)
        return NULL;
    memset(b, 0, sizeof(*b));
    b->bgcolor = COLOR_DEFAULT;
    b->colspan = b->rowspan = 1;
    b->valign = VA_TOP;
    it = raw_item(c, type);
    if (!it)
        return NULL;
    it->image = (short)d->nboxes++;
    return b;
}

/* Put frame page f's items and everything they refer to in the new
   document. */
static void copy_doc(Composer *c, const Doc *f, int frame)
{
    Doc *d = c->p.doc;
    long base_link = d->nlinks, base_img = d->nimages, base_box = d->nboxes;
    long base_form = d->nforms, base_ctl = d->ncontrols, base_opt = d->noptions, i;
    const char *base_target = f->base_target >= 0 ? f->pool + f->base_target : NULL;

    for (i = 0; i < f->nlinks && !c->p.failed; i++) {
        if (d->nlinks == d->links_cap) {
            long ncap = d->links_cap ? d->links_cap * 2 : 64;
            long *nl = realloc(d->links, (size_t)ncap * sizeof(long)), *nt;
            if (!nl) { c->p.failed = 1; return; }
            d->links = nl;
            nt = realloc(d->link_targets, (size_t)ncap * sizeof(long));
            if (!nt) { c->p.failed = 1; return; }
            d->link_targets = nt;
            d->links_cap = ncap;
        }
        d->links[d->nlinks] = absolute(c, f, frame, f->links[i]);
        d->link_targets[d->nlinks] = target_for(c, f->link_targets && f->link_targets[i] >= 0
                                                   ? f->pool + f->link_targets[i] : base_target, frame);
        d->nlinks++;
    }
    for (i = 0; i < f->nimages && !c->p.failed; i++) {
        DocImage *im = grow_array(&c->p, (void **)&d->images, &d->images_cap, d->nimages, sizeof(DocImage));
        if (!im)
            return;
        *im = f->images[i];
        im->src = absolute(c, f, frame, f->images[i].src);
        im->usemap = copy_str(c, f, f->images[i].usemap);
        if (im->control >= 0)
            im->control = (short)(im->control + base_ctl);
        d->nimages++;
    }
    {
        long base_coord = d->ncoords;
        for (i = 0; i < f->ncoords && !c->p.failed; i++) {
            short *sp = grow_array(&c->p, (void **)&d->coords, &d->coords_cap, d->ncoords, sizeof(short));
            if (!sp)
                return;
            *sp = f->coords[i];
            d->ncoords++;
        }
        for (i = 0; i < f->nareas && !c->p.failed; i++) {
            DocArea *ar = grow_array(&c->p, (void **)&d->areas, &d->areas_cap, d->nareas, sizeof(DocArea));
            if (!ar)
                return;
            *ar = f->areas[i];
            ar->map = copy_str(c, f, ar->map);
            ar->coords += base_coord;
            if (ar->link >= 0)
                ar->link = (short)(ar->link + base_link);
            d->nareas++;
        }
    }
    for (i = 0; i < f->nboxes && !c->p.failed; i++) {
        DocBox *b = grow_array(&c->p, (void **)&d->boxes, &d->boxes_cap, d->nboxes, sizeof(DocBox));
        if (!b)
            return;
        *b = f->boxes[i];
        d->nboxes++;
    }
    for (i = 0; i < f->nforms && !c->p.failed; i++) {
        DocForm *fm = grow_array(&c->p, (void **)&d->forms, &d->forms_cap, d->nforms, sizeof(DocForm));
        if (!fm)
            return;
        *fm = f->forms[i];
        fm->action = absolute(c, f, frame, f->forms[i].action);
        fm->target = target_for(c, f->forms[i].target >= 0 ? f->pool + f->forms[i].target : base_target, frame);
        d->nforms++;
    }
    for (i = 0; i < f->ncontrols && !c->p.failed; i++) {
        DocControl *ct = grow_array(&c->p, (void **)&d->controls, &d->controls_cap, d->ncontrols, sizeof(DocControl));
        if (!ct)
            return;
        *ct = f->controls[i];
        if (ct->form >= 0)
            ct->form = (short)(ct->form + base_form);
        ct->name = copy_str(c, f, ct->name);
        ct->value = copy_str(c, f, ct->value);
        ct->opt_first += base_opt;
        d->ncontrols++;
    }
    for (i = 0; i < f->noptions && !c->p.failed; i++) {
        DocOption *o = grow_array(&c->p, (void **)&d->options, &d->options_cap, d->noptions, sizeof(DocOption));
        if (!o)
            return;
        *o = f->options[i];
        o->text = copy_str(c, f, o->text);
        o->value = copy_str(c, f, o->value);
        d->noptions++;
    }
    for (i = 0; i < f->nitems && !c->p.failed; i++) {
        const DocItem *src = &f->items[i];
        DocItem *it = grow_array(&c->p, (void **)&d->items, &d->items_cap, d->nitems, sizeof(DocItem));
        if (!it)
            return;
        *it = *src;
        if (src->len > 0)
            it->text = pool_add(&c->p, f->pool + src->text, src->len);
        else
            it->text = it->len = 0;
        if (it->link >= 0)
            it->link = (short)(it->link + base_link);
        switch (it->type) {
        case IT_IMAGE:
            it->image = (short)(it->image + base_img);
            break;
        case IT_TABLE: case IT_ROW: case IT_CELL:
            it->image = (short)(it->image + base_box);
            break;
        case IT_CONTROL:
            it->image = (short)(it->image + base_ctl);
            break;
        }
        if (it->color == COLOR_DEFAULT && f->text_color != COLOR_DEFAULT && it->link < 0)
            it->color = f->text_color;
        d->nitems++;
    }
}

/* The n-th entry of a rows=/cols= list into a cell's width. */
static void part_size(const char *sizes, int n, DocBox *b)
{
    const char *s = sizes;
    long v = 0;
    while (s && *s && n > 0)
        if (*s++ == ',')
            n--;
    if (!s || !*s)
        return;
    while (*s == ' ')
        s++;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    while (*s == ' ')
        s++;
    if (*s == '*' || v <= 0)
        return;                          /* what is left over */
    if (*s == '%') {
        b->width = (short)(v > 100 ? 100 : v);
        b->width_pct = 1;
    } else {
        b->width = (short)(v > 4000 ? 4000 : v);
    }
}

static void place_frame(Composer *c, long node)
{
    const DocFrame *fr = &c->top->frames[node];
    long i;
    int part = 0;
    DocBox *b;

    if (!fr->is_set) {
        int k = c->leaf++;
        const Doc *f = k < c->ndocs ? c->docs[k] : NULL;
        long first = c->p.doc->nitems;
        if (f && !f->nframes)
            copy_doc(c, f, k);
        if (c->p.doc->frame_items && k < c->p.doc->nframe_items) {
            c->p.doc->frame_items[2 * k] = first;
            c->p.doc->frame_items[2 * k + 1] = c->p.doc->nitems;
        }
        return;
    }
    b = struct_item(c, IT_TABLE);
    if (!b)
        return;
    b->width = 100;
    b->width_pct = 1;
    b->border = fr->border ? 2 : 0;
    b->padding = 4;
    b->spacing = 0;
    if (fr->by_cols && !struct_item(c, IT_ROW))
        return;
    for (i = node + 1; i < c->top->nframes && !c->p.failed; i++) {
        const DocFrame *ch = &c->top->frames[i];
        if (ch->parent != node)
            continue;
        if (!fr->by_cols && !struct_item(c, IT_ROW))
            return;
        b = struct_item(c, IT_CELL);
        if (!b)
            return;
        if (fr->by_cols && fr->sizes >= 0)
            part_size(c->top->pool + fr->sizes, part, b);
        if (!ch->is_set) {
            int k = c->leaf;
            if (k < c->ndocs && c->docs[k])
                b->bgcolor = c->docs[k]->bgcolor;
        } else {
            b->padding = 0;
        }
        place_frame(c, i);
        raw_item(c, IT_CELL_END);
        if (!fr->by_cols)
            raw_item(c, IT_ROW_END);
        part++;
    }
    if (fr->by_cols)
        raw_item(c, IT_ROW_END);
    raw_item(c, IT_TABLE_END);
}

Doc *doc_compose_frames(const Doc *top, Doc *const *docs, int ndocs, DocResolveFn resolve, void *ctx)
{
    Composer c;
    Doc *d = new_doc();
    long i;
    if (!d)
        return NULL;
    memset(&c, 0, sizeof(c));
    init_parser(&c.p, d);
    c.top = top;
    c.docs = docs;
    c.ndocs = ndocs;
    c.resolve = resolve;
    c.ctx = ctx;
    snprintf(d->title, sizeof(d->title), "%s", top->title);
    d->frame_items = calloc((size_t)(ndocs > 0 ? ndocs : 1) * 2, sizeof(long));
    if (!d->frame_items) {
        doc_free(d);
        return NULL;
    }
    d->nframe_items = ndocs;
    for (i = 0; i < top->nframes && !c.p.failed; i++)
        if (top->frames[i].parent < 0) {
            place_frame(&c, i);
            break;                       /* one outermost frameset */
        }
    if (c.p.failed) {
        doc_free(d);
        return NULL;
    }
    doc_trim(d);
    return d;
}
