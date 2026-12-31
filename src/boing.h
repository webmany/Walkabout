#ifndef BB_BOING_H
#define BB_BOING_H

#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>

/* The spinning Boing Ball in the top-right corner (the "throbber"). */

#define BOING_FRAMES 8

typedef struct {
    struct Screen *screen;
    LONG   pen_red, pen_white, pen_shade;   /* -1 if not obtained */
    UWORD  bgpen;
    int    size;                            /* width = height in pixels */
    UBYTE *frames[BOING_FRAMES];            /* chunky pen numbers, size*size each */
    int    frame;
} Boing;

/* Allocate pens on the screen and render the frames. Returns 0 on success. */
int  boing_init(Boing *b, struct Screen *scr, int size, UWORD bgpen);
void boing_free(Boing *b);

/* Draw the current frame centred in the given box. */
void boing_draw(Boing *b, struct RastPort *rp, int left, int top, int width, int height);

/* Advance one frame and draw it. */
void boing_step(Boing *b, struct RastPort *rp, int left, int top, int width, int height);

#endif
