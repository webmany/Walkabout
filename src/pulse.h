#ifndef WA_PULSE_H
#define WA_PULSE_H

#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>

#include "pulse_art.h"

/* The animated logo in the top-right corner (the "pulser"): a bold W with
   meteors streaking behind it, animated while a page loads. */

#define PULSE_FRAMES 16

typedef struct {
    struct Screen *screen;
    LONG   pens[PC_COUNT];                  /* -1 if not obtained */
    int    size;                            /* width = height in pixels */
    UBYTE *frames[PULSE_FRAMES];            /* chunky pen numbers, size*size each */
    int    frame;                           /* 0 is the resting picture */
} Pulse;

/* Allocate pens on the screen and render the frames. Returns 0 on success. */
int  pulse_init(Pulse *p, struct Screen *scr, int size);
void pulse_free(Pulse *p);

/* Draw the current frame centred in the given box. */
void pulse_draw(Pulse *p, struct RastPort *rp, int left, int top, int width, int height);

/* Advance one frame and draw it. */
void pulse_step(Pulse *p, struct RastPort *rp, int left, int top, int width, int height);

#endif
