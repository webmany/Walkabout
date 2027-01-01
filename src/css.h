#ifndef BB_CSS_H
#define BB_CSS_H

/* Basic CSS: enough of CSS 1 and 2 to make today's pages readable on a
   browser that draws like Netscape 3. Style sheets are parsed into rules;
   for each element the parser asks which properties apply, in cascade
   order (specificity, then source order, !important on top, the style
   attribute over all).

   Selectors: type, .class, #id, *, combined (p.note), descendant and
   child (>) combinators, :link/:visited (treated as matching), :root and
   attributes ([a], [a=v], [a~=v], [a^=v], [a$=v], [a*=v], [a|=v]).
   Rules needing what can't be known while reading a page in one pass
   (:hover, :first-child, siblings, ::before...) are skipped.
   @media is evaluated for a screen of a given width; @supports blocks are
   read; @font-face, @keyframes and the like are skipped.

   Properties: display, visibility, color, background(-color), font-weight,
   font-style, font-family (monospace or not), font-size, font, text-align,
   text-decoration, width (px, em, %), white-space: nowrap, float, clear,
   display: flex with flex-direction (a row of items side by side).
   Portable and tested on the host. */

#define CSS_UNSET (-1)

enum { CSS_DISPLAY_NONE, CSS_DISPLAY_BLOCK, CSS_DISPLAY_INLINE, CSS_DISPLAY_FLEX, CSS_DISPLAY_GRID };
enum { CSS_SIZE_SMALL, CSS_SIZE_NORMAL, CSS_SIZE_H3, CSS_SIZE_H2, CSS_SIZE_H1 };

#define CSS_NO_COLOR 0xFFFFFFFFUL

typedef struct {
    signed char display;        /* CSS_DISPLAY_ or CSS_UNSET */
    signed char hidden;         /* visibility: hidden */
    signed char bold, italic, fixed, underline;    /* 0, 1 or CSS_UNSET */
    signed char size;           /* CSS_SIZE_ or CSS_UNSET */
    signed char align;          /* 0 left, 1 centre, 2 right, or CSS_UNSET */
    signed char nowrap;
    unsigned long color;        /* 0xRRGGBB or CSS_NO_COLOR */
    unsigned long background;
    short width;                /* CSS_UNSET, or pixels (width_pct 0) / percent */
    unsigned char width_pct;
    signed char floating;       /* CSS_FLOAT_ or CSS_UNSET */
    signed char clear;          /* CSS_CLEAR_ bits (0 none), or CSS_UNSET */
    signed char flex_column;    /* flex-direction: column (1) or row (0), or CSS_UNSET */
    signed char list_none;      /* list-style(-type): none (1), or another (0), or CSS_UNSET */
    short box[8];               /* margin top right bottom left, then padding: pixels,
                                   CSS_AUTO (margins), or CSS_UNSET */
    short max_width;            /* CSS_UNSET, or pixels / percent (max_width_pct) */
    unsigned char max_width_pct;
    long bg_url;                /* background-image: CSS_URL_ values, or where it is kept */
    signed char position;       /* CSS_POS_ or CSS_UNSET */
    signed char clipped;        /* clip: rect(...) or clip-path: inset(...): 1, or CSS_UNSET */
    short off[4];               /* top right bottom left in pixels (may be negative), or CSS_OFF_UNSET */
    signed char grid_cols;      /* grid-template-columns: how many (0: repeat(auto-fill...)), or CSS_UNSET */
} CssStyle;

enum { CSS_POS_STATIC, CSS_POS_RELATIVE, CSS_POS_ABSOLUTE, CSS_POS_FIXED, CSS_POS_STICKY };
#define CSS_OFF_UNSET (-32768)

#define CSS_URL_UNSET  (-1)
#define CSS_URL_NONE   (-3)         /* background-image: none */
#define CSS_URL_INLINE (-2)         /* from a style attribute (kept until the next one) */


#define CSS_AUTO (-2)
enum { CSS_MT, CSS_MR, CSS_MB, CSS_ML, CSS_PT, CSS_PR, CSS_PB, CSS_PL };
#define CSS_BOX_MAX 400             /* pixels: larger margins and padding are cut to this */

enum { CSS_FLOAT_NONE, CSS_FLOAT_LEFT, CSS_FLOAT_RIGHT, CSS_FLOAT_POSITIONED };
#define CSS_CLEAR_LEFT  1
#define CSS_CLEAR_RIGHT 2
#define CSS_EM_PX       9           /* pixels in an em, for widths */

/* An element as the matcher sees it. */
typedef struct {
    const char *tag;            /* lower case */
    const char *id;             /* or NULL */
    const char *classes;        /* space-separated, or NULL */
    const char *attrs;          /* its attributes as written in the tag, or NULL */
    int attrs_len;
} CssElem;

typedef struct CssSheet CssSheet;

/* The background-image URL of a style css_compute gave: 1 and the URL in
   out, or 0 if it has none. */
int css_bg_url(const CssSheet *sheet, const CssStyle *st, char *out, int outlen);

/* Parse style sheet text (which may be several sheets one after another).
   view_width is the width in pixels to judge @media (min/max-width) by.
   Returns NULL only when out of memory. */
CssSheet *css_parse(const char *text, long len, int view_width);
void      css_free(CssSheet *sheet);
int       css_rule_count(const CssSheet *sheet);

/* The style for chain[depth - 1], whose ancestors are chain[0..depth-2]
   (outermost first). inline_style is its style attribute, or NULL.
   sheet may be NULL. */
void css_compute(const CssSheet *sheet, const CssElem *chain, int depth,
                 const char *inline_style, CssStyle *out);

void css_style_init(CssStyle *s);

/* A CSS colour value ("#abc", "red", "rgb(1,2,3)"): 0xRRGGBB, or
   CSS_NO_COLOR for transparent, inherit and the like. */
unsigned long css_color(const char *v, int len);

#endif
