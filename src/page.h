#ifndef BB_PAGE_H
#define BB_PAGE_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/classusr.h>
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include <graphics/text.h>

#include "html.h"
#include "layout.h"
#include "forms.h"
#include "prefs.h"

/* The page area: owns the current Doc and its layout, the fonts and the
   colour pens, and draws the visible part into the window. */

#define PAGE_MAX_PENS 32

enum { IMG_PENDING, IMG_LOADED, IMG_FAILED };

typedef struct {
    UBYTE  state;            /* IMG_ */
    short  share;            /* index of the image whose picture we show, or -1 */
    Object *dto;             /* datatype object (owns bitmap and pens) */
    struct BitMap *bm;
    int    w, h;             /* size of bm */
    ULONG  tmpfile;          /* number of its T: file, 0 if none */
    struct BitMap *scaled;   /* this place's copy at another size, or NULL */
    int    sw, sh;           /* size of scaled */
    int    kw, kh;           /* size read from its first bytes, before it arrives */
    /* an animated GIF: a bitmap per frame (bm is the one shown) */
    struct BitMap **frames;
    unsigned short *delays;  /* 1/100 s each */
    int    nframes, cur;
    long   left;             /* ms until the next frame */
    LONG  *pens;             /* the pens its colours use (256; ncolors + see-through obtained) */
    int    npens;
} PageImage;

typedef struct {
    struct Screen   *screen;
    struct DrawInfo *dri;
    struct TextFont *fonts[FONT_SLOTS];
    BOOL             opened[FONT_SLOTS];   /* TRUE if we must CloseFont it */
    struct RastPort  mrp;                  /* for measuring text */
    int              mslot, mstyle;        /* font/style currently set in mrp */
    Measurer         measurer;

    const Prefs *prefs;                    /* fonts, colours, link style */
    char     font_key[3 * PREFS_NAME_MAX + 16];   /* fonts currently open */
    struct TextFont *bold[SZ_COUNT];       /* the bold font per size, or NULL */

    Doc     *doc;
    unsigned char *visited;                /* per link: followed before */
    Layout   layout;
    BOOL     stale;                        /* needs a new layout */
    long     top;                          /* scroll position in pixels */

    struct { ULONG rgb; LONG pen; } pens[PAGE_MAX_PENS];
    int      npens;

    PageImage *images;                     /* one per doc->images entry */
    int      nimages;
    long     hl_first, hl_last;            /* Find: items shown selected, or -1 */
    FormState forms;                       /* what the user typed and ticked */
} Page;

/* Fonts and colours come from prefs, which must stay valid. */
int   page_init(Page *pg, struct Screen *scr, struct DrawInfo *dri, const Prefs *prefs);

/* Settings changed: reopen fonts if needed and lay out again. */
void  page_prefs_changed(Page *pg);

/* Show this link in the followed-link colour. */
void  page_mark_visited(Page *pg, int link);
void  page_free(Page *pg);

/* Show a new document (the page takes ownership). Scrolls to the top. */
void  page_set_doc(Page *pg, Doc *doc);

/* Lay out for this width if needed. */
void  page_layout(Page *pg, int width);

void  page_draw(Page *pg, struct Window *win, const struct IBox *box);

/* Draw again just the part of the page under frag (a form control that
   changed). */
void  page_draw_frag(Page *pg, struct Window *win, const struct IBox *box, long frag);

/* The form control at window point (mx, my): its index, or -1; *frag
   gets its frag. */
int   page_control_at(const Page *pg, const struct IBox *box, int mx, int my, long *frag);

/* The text position in the text field at frag nearest window point
   (mx, my), for putting the cursor where it was clicked. */
int   page_field_point(Page *pg, const struct IBox *box, long frag, int mx, int my);

/* Window point (mx, my) as a point in the picture of image frag. */
void  page_picture_point(Page *pg, const struct IBox *box, long frag, int mx, int my, int *x, int *y);

/* Where a form control is on the page: its frag, or -1. */
long  page_control_frag(const Page *pg, int control);
/* Redraw only the places showing this image (after it has loaded, when
   the layout did not change). */
void  page_draw_image(Page *pg, struct Window *win, const struct IBox *box, int image);

/* Draw the page from y = top, height lines, into rp at 0,0 for printing:
   black text on white. Lines starting at or below stop (if > 0) are left
   out, so a sheet can end early. layer clips the drawing. */
struct Layer;
void  page_render(Page *pg, struct RastPort *rp, struct Layer *layer, int width, long top, int height, long stop);

/* Where to end a printed page near y without cutting a line in half. */
long  page_break_before(const Page *pg, long y);

/* Find: show items first..last selected (-1: none). */
void  page_set_highlight(Page *pg, long first, long last);

/* Top of the line holding this item (or the next one shown), or -1. */
long  page_item_top(const Page *pg, long item);

/* Clamp and set the scroll position. TRUE if it changed. */
BOOL  page_scroll_to(Page *pg, long top, int view_height);

long  page_height(const Page *pg);

/* Link under a window point inside box, or -1. */
int   page_link_at(const Page *pg, const struct IBox *box, int mx, int my);
/* The document item drawn under the pointer, or -1. */
long  page_item_at(const Page *pg, const struct IBox *box, int mx, int my);
/* Over a linked picture with ismap: where (pixels into the picture). */
BOOL  page_ismap_point(const Page *pg, const struct IBox *box, int mx, int my, int *x, int *y);

/* Images. Decoding needs datatypes.library (DataTypesBase may be NULL). */
int   page_image_count(const Page *pg);
int   page_image_state(const Page *pg, int image);
int   page_images_pending(const Page *pg);    /* how many not loaded yet */
/* Decode a downloaded picture. Returns 0 on success. On success or failure
   the page may need a new layout (page_layout notices). */
int   page_image_decode(Page *pg, int image, const void *data, long len);
void  page_image_failed(Page *pg, int image);
/* Move animated GIFs on by elapsed ms. The pictures that changed are put
   in changed[] (up to max; *nchanged says how many). Returns the ms
   until the next frame is due, or -1 if nothing on the page animates.
   With elapsed 0 and changed NULL it only says when the next is due. */
long  page_animate(Page *pg, long elapsed, int *changed, int max, int *nchanged);
/* A picture's size, known before the picture itself (from its first
   bytes), so its box is the right size while it loads. */
void  page_image_set_size(Page *pg, int image, int w, int h);
/* Does this picture's box still wait on the picture for its size? */
int   page_image_needs_size(const Page *pg, int image);
/* Show image 'from' (already loaded) for 'image' too: same address. */
void  page_image_share(Page *pg, int image, int from);
/* Mark every image as not loaded again (for the Images button). */
void  page_images_reset_failed(Page *pg);

#endif
