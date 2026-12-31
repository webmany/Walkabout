#ifndef BB_VIEW_H
#define BB_VIEW_H

#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>

/* The page area. For now it shows word-wrapped plain text; it will become the
   output of the HTML layout engine. */

typedef struct {
    long start;          /* offset into text */
    long len;
} ViewLine;

typedef struct {
    char     *text;      /* owned, NUL-terminated */
    long      text_len;
    ViewLine *lines;
    long      nlines;
    long      cap;
    long      top;       /* first visible line */
    int       wrap_width;/* pixel width the lines were wrapped for, 0 = stale */
    UWORD     widths[256];
    UWORD     line_height;
    UWORD     baseline;
} View;

void view_init(View *v);
void view_free(View *v);

/* Copy and clean up text for display. Returns 0 on success. */
int  view_set_text(View *v, const char *text, long len);

/* Re-wrap for the given width if needed, using rp's font. */
void view_layout(View *v, struct RastPort *rp, int width);

/* How many whole lines fit in a box of this height. */
long view_visible(const View *v, int height);

/* Clamp and set the first visible line. Returns TRUE if it changed. */
BOOL view_scroll_to(View *v, long top, int height);

void view_draw(View *v, struct RastPort *rp, const struct IBox *box, UWORD textpen, UWORD bgpen);

#endif
