/* A forgiving HTML parser: tag soup in, a flat list of styled items out. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "html.h"
#include "text.h"

#define MAX_NEST  16
#define WORD_MAX  512
#define MAX_TABLES 12
#define URL_MAX_ATTR 1024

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
    int form;                    /* the open <form>, or -1 */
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
    return p->naligns ? p->aligns[p->naligns - 1] : AL_LEFT;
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
        if (type == IT_BLOCK || type == IT_BREAK)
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
    it->style = (unsigned char)((p->bold || (p->heading && p->heading <= 6) ? ST_BOLD : 0) |
                                (p->italic ? ST_ITALIC : 0) |
                                (p->underline ? ST_UNDERLINE : 0) |
                                (p->fixed || p->pre ? ST_FIXED : 0));
    it->size = (unsigned char)cur_size(p);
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
    { "prime", 0x2032 }, { "Prime", 0x2033 }, { "rarr", '>' }, { "larr", '<' },
};

/* Decode the entity at s (just after '&'). Returns the number of bytes used
   (including a trailing ';') and stores the Latin-1 character, or 0. */
static int decode_entity(const char *s, const char *end, unsigned char *out)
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
        *out = text_latin1_for(cp);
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
            *out = (unsigned char)(160 + i);
            goto found;
        }
    for (i = 0; i < (int)(sizeof(other_entities) / sizeof(other_entities[0])); i++)
        if (strcmp(name, other_entities[i].name) == 0) {
            *out = text_latin1_for(other_entities[i].cp);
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
        unsigned char c;
        int used;
        if (*s == '&' && (used = decode_entity(s + 1, end, &c)) > 0) {
            out[n++] = (char)c;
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
static const char *handle_tag(Parser *p, const char *name, int closing,
                              const char *a, int alen, const char *after, const char *end)
{
    char v[URL_MAX_ATTR];

    /* A tag ends the word being collected, so the word keeps the style it
       was written in. (No space is added: "foo<b>bar</b>" stays joined.) */
    flush_word(p);

    /* Raw-text elements */
    if (!closing && (name_is(name, "script") || name_is(name, "style")))
        return skip_raw(after, end, name, NULL, 0);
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
            Doc *d = p->doc;
            flush_word(p);
            if (d->nlinks == d->links_cap) {
                long ncap = d->links_cap ? d->links_cap * 2 : 64;
                long *nl = realloc(d->links, (size_t)ncap * sizeof(long));
                if (!nl) {
                    p->failed = 1;
                    return after;
                }
                d->links = nl;
                d->links_cap = ncap;
            }
            d->links[d->nlinks] = pool_add(p, v, (long)strlen(v));
            p->link = (int)d->nlinks++;
            if (p->link > 32000)
                p->link = -1;
        }

    /* Line and block structure */
    } else if (name_is(name, "br")) {
        line_break(p);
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
    d->refresh_secs = -1;
    d->refresh_url = -1;
    d->bgcolor = d->text_color = d->link_color = d->vlink_color = COLOR_DEFAULT;
    return d;
}

static void init_parser(Parser *p, Doc *d)
{
    memset(p, 0, sizeof(*p));
    p->doc = d;
    p->link = -1;
    p->form = -1;
    p->para_align = -1;
    p->at_line_start = 1;
}

static Doc *finish(Parser *p, char *buf)
{
    flush_word(p);
    while (p->ntables)
        close_table(p);
    free(buf);
    if (p->failed) {
        doc_free(p->doc);
        return NULL;
    }
    return p->doc;
}

Doc *doc_from_html(const char *src, long len)
{
    Parser p;
    Doc *d = new_doc();
    char *buf;
    const char *s, *end;

    if (!d)
        return NULL;
    buf = malloc((size_t)len + 1);
    if (!buf) {
        free(d);
        return NULL;
    }
    memcpy(buf, src, (size_t)len);
    len = text_normalize(buf, len);
    init_parser(&p, d);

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
            unsigned char ch;
            int used = decode_entity(s + 1, end, &ch);
            if (used > 0) {
                /* A decoded character is never whitespace-collapsed, except
                   that &nbsp; (0xA0) stays a non-breaking space. */
                if (p.pre && ch == '\n')
                    text_char(&p, ch);
                else
                    add_char(&p, (char)ch);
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
    buf = malloc((size_t)len + 1);
    if (!buf) {
        free(d);
        return NULL;
    }
    memcpy(buf, src, (size_t)len);
    len = text_normalize(buf, len);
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
