#ifndef BB_PAGE_H
#define BB_PAGE_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include <graphics/text.h>

#include "html.h"
#include "layout.h"

/* The page area: owns the current Doc and its layout, the fonts and the
   colour pens, and draws the visible part into the window. */

#define PAGE_MAX_PENS 32

typedef struct {
    struct Screen   *screen;
    struct DrawInfo *dri;
    struct TextFont *fonts[FONT_SLOTS];
    BOOL             opened[FONT_SLOTS];   /* TRUE if we must CloseFont it */
    struct RastPort  mrp;                  /* for measuring text */
    int              mslot, mstyle;        /* font/style currently set in mrp */
    Measurer         measurer;

    Doc     *doc;
    Layout   layout;
    BOOL     stale;                        /* needs a new layout */
    long     top;                          /* scroll position in pixels */

    struct { ULONG rgb; LONG pen; } pens[PAGE_MAX_PENS];
    int      npens;
} Page;

int   page_init(Page *pg, struct Screen *scr, struct DrawInfo *dri);
void  page_free(Page *pg);

/* Show a new document (the page takes ownership). Scrolls to the top. */
void  page_set_doc(Page *pg, Doc *doc);

/* Lay out for this width if needed. */
void  page_layout(Page *pg, int width);

void  page_draw(Page *pg, struct Window *win, const struct IBox *box);

/* Clamp and set the scroll position. TRUE if it changed. */
BOOL  page_scroll_to(Page *pg, long top, int view_height);

long  page_height(const Page *pg);

/* Link under a window point inside box, or -1. */
int   page_link_at(const Page *pg, const struct IBox *box, int mx, int my);

#endif
