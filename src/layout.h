#ifndef BB_LAYOUT_H
#define BB_LAYOUT_H

#include "html.h"

/* Positions a Doc's items for a given width. Text is measured through
   callbacks, so this runs (and is tested) on the host as well. */

#define FONT_SLOTS (2 * SZ_COUNT)          /* proportional and fixed, each size */

typedef struct {
    /* Width in pixels of text in the given font slot and style bits. */
    int  (*text_width)(void *ctx, int slot, int style, const char *s, int len);
    /* Ascent (baseline and above) and descent (below) of a font slot. */
    void (*metrics)(void *ctx, int slot, int *ascent, int *descent);
    /* Size of a decoded image; 0 if not loaded (yet). May be NULL. */
    int  (*image_size)(void *ctx, int image, int *w, int *h);
    void *ctx;
} Measurer;

typedef struct {
    long  item;          /* index into doc->items */
    int   x, w;          /* left edge and width, in page coordinates */
    long  top;           /* top of the line it is on */
    short height;        /* height of that line (pictures are at most 4096 high) */
    short baseline;      /* baseline offset from top */
    /* Table cells sit side by side, so frags (kept in item order) are not
       sorted by position. These two keys are, for finding what is in view:
       reach = lowest bottom of this frag and all before it,
       low   = smallest top of this frag and all after it. */
    long  reach, low;
} Frag;

/* Table frames, cell backgrounds and CSS block backgrounds, drawn under
   the text in this order (a block's box comes before what it holds). */
enum { LB_TABLE, LB_CELL, LB_BLOCK };

typedef struct {
    long  top;
    int   x, w, h;
    unsigned char kind;  /* LB_ */
    unsigned char border;/* frame width; 0 for none */
    unsigned long bg;    /* fill, or COLOR_DEFAULT */
} LBox;

typedef struct {
    Frag *frags;
    long  nfrags, cap;
    LBox *boxes;
    long  nboxes, boxcap;
    long  height;        /* total page height in pixels */
    int   width;         /* width it was laid out for */
} Layout;

#define LAYOUT_MARGIN  8
#define LAYOUT_INDENT  28
#define BOX_PAD        3   /* padding inside IT_BOX frames */

int  layout_font_slot(const DocItem *it);

/* Picture size of an IT_IMAGE item: from the HTML attributes, completed by
   the decoded size. Returns 0 if the size is unknown, in which case the
   image is shown as a framed alt-text box. *border gets the border width. */
int  layout_image_box(const Doc *doc, const Measurer *m, const DocItem *it,
                      int *w, int *h, int *border);

#define IMAGE_PLACEHOLDER_W 16   /* alt box width when there is no alt text */

/* Text fields use the fixed font at normal size. */
#define FIELD_SLOT SZ_COUNT

/* Size of a form control (IT_CONTROL): its width, and how far it reaches
   above and below the baseline. */
void layout_control_size(const Doc *doc, const Measurer *m, const DocItem *it,
                         int *w, int *above, int *below);

/* Lay out doc for the given width. Returns 0 on success. */
int  layout_run(Layout *lo, const Doc *doc, const Measurer *m, int width);
void layout_free(Layout *lo);

/* Index of the first frag whose line ends below y (binary search). Walk
   on from there while frags[i].low < the bottom of the view, skipping
   frags outside it. */
long layout_first_visible(const Layout *lo, long y);

/* The frag at page point (x, y), or -1. */
long layout_hit(const Layout *lo, int x, long y);

#endif
