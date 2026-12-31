#include <stdlib.h>
#include <string.h>

#include <graphics/view.h>
#include <proto/graphics.h>

#include "pulse.h"

int pulse_init(Pulse *p, struct Screen *scr, int size)
{
    UBYTE *art;
    int i, j;

    memset(p, 0, sizeof(*p));
    for (i = 0; i < PC_COUNT; i++)
        p->pens[i] = -1;
    p->screen = scr;
    p->size = size;
    for (i = 0; i < PC_COUNT; i++) {
        unsigned long c = pulse_palette[i];
        p->pens[i] = ObtainBestPen(scr->ViewPort.ColorMap,
                                   ((c >> 16) & 0xFF) * 0x01010101UL,
                                   ((c >> 8) & 0xFF) * 0x01010101UL,
                                   (c & 0xFF) * 0x01010101UL,
                                   OBP_Precision, PRECISION_IMAGE,
                                   TAG_END);
        if (p->pens[i] < 0) {
            pulse_free(p);
            return -1;
        }
    }

    art = malloc((size_t)(size * size));
    if (!art) {
        pulse_free(p);
        return -1;
    }
    for (i = 0; i < PULSE_FRAMES; i++) {
        p->frames[i] = malloc((size_t)(size * size));
        if (!p->frames[i]) {
            free(art);
            pulse_free(p);
            return -1;
        }
        pulse_render(size, i, PULSE_FRAMES, art);
        for (j = 0; j < size * size; j++)
            p->frames[i][j] = (UBYTE)p->pens[art[j]];
    }
    free(art);
    return 0;
}

void pulse_free(Pulse *p)
{
    int i;
    for (i = 0; i < PULSE_FRAMES; i++) {
        free(p->frames[i]);
        p->frames[i] = NULL;
    }
    if (p->screen)
        for (i = 0; i < PC_COUNT; i++)
            if (p->pens[i] >= 0) {
                ReleasePen(p->screen->ViewPort.ColorMap, (ULONG)p->pens[i]);
                p->pens[i] = -1;
            }
    p->screen = NULL;
}

void pulse_draw(Pulse *p, struct RastPort *rp, int left, int top, int width, int height)
{
    int x0, y0;
    if (!p->frames[p->frame] || width < p->size || height < p->size)
        return;
    x0 = left + (width - p->size) / 2;
    y0 = top + (height - p->size) / 2;
    WriteChunkyPixels(rp, (ULONG)x0, (ULONG)y0,
                      (ULONG)(x0 + p->size - 1), (ULONG)(y0 + p->size - 1),
                      p->frames[p->frame], (LONG)p->size);
}

void pulse_step(Pulse *p, struct RastPort *rp, int left, int top, int width, int height)
{
    p->frame = (p->frame + 1) % PULSE_FRAMES;
    pulse_draw(p, rp, left, top, width, height);
}
