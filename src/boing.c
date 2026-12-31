#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <graphics/view.h>
#include <proto/graphics.h>

#include "boing.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SQUARES 8          /* checker squares per half turn (8 x 8 like the classic demo) */
#define TILT    (-0.35)    /* radians the spin axis leans */

static LONG get_pen(struct Screen *scr, ULONG r, ULONG g, ULONG bl)
{
    return ObtainBestPen(scr->ViewPort.ColorMap,
                         r * 0x01010101UL, g * 0x01010101UL, bl * 0x01010101UL,
                         OBP_Precision, PRECISION_GUI,
                         TAG_END);
}

static void render_frame(Boing *b, UBYTE *out, double phase)
{
    int size = b->size;
    double r = size / 2.0 - 0.5;
    double ct = cos(TILT), st = sin(TILT);
    double sq = M_PI / SQUARES;
    int x, y;

    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            double px = (x - r) / r, py = (y - r) / r, d = px * px + py * py;
            UBYTE pen = (UBYTE)b->bgpen;

            if (d <= 1.0) {
                double pz = sqrt(1.0 - d);
                /* Undo the tilt (rotate around the view axis). */
                double qx = px * ct - py * st;
                double qy = px * st + py * ct;
                double lon = atan2(qx, pz) + phase;
                double lat = asin(qy > 1.0 ? 1.0 : (qy < -1.0 ? -1.0 : qy));
                int cell = (int)floor(lon / sq) + (int)floor(lat / sq);

                if (b->pen_shade >= 0 && d > 0.80 && px + py > 0.6)
                    pen = (UBYTE)b->pen_shade;     /* soft shading on the lower right */
                else
                    pen = (UBYTE)((cell & 1) ? b->pen_white : b->pen_red);
            }
            out[y * size + x] = pen;
        }
    }
}

int boing_init(Boing *b, struct Screen *scr, int size, UWORD bgpen)
{
    int i;

    memset(b, 0, sizeof(*b));
    b->screen = scr;
    b->size = size;
    b->bgpen = bgpen;
    b->pen_red = get_pen(scr, 0xDD, 0x11, 0x11);
    b->pen_white = get_pen(scr, 0xFF, 0xFF, 0xFF);
    b->pen_shade = get_pen(scr, 0x88, 0x88, 0x99);
    if (b->pen_red < 0 || b->pen_white < 0) {
        boing_free(b);
        return -1;
    }

    for (i = 0; i < BOING_FRAMES; i++) {
        b->frames[i] = malloc((size_t)(size * size));
        if (!b->frames[i]) {
            boing_free(b);
            return -1;
        }
        /* One full checker period (two squares) spread across all frames. */
        render_frame(b, b->frames[i], i * (2.0 * M_PI / SQUARES) / BOING_FRAMES);
    }
    return 0;
}

void boing_free(Boing *b)
{
    int i;
    for (i = 0; i < BOING_FRAMES; i++) {
        free(b->frames[i]);
        b->frames[i] = NULL;
    }
    if (b->screen) {
        struct ColorMap *cm = b->screen->ViewPort.ColorMap;
        if (b->pen_red >= 0)   ReleasePen(cm, (ULONG)b->pen_red);
        if (b->pen_white >= 0) ReleasePen(cm, (ULONG)b->pen_white);
        if (b->pen_shade >= 0) ReleasePen(cm, (ULONG)b->pen_shade);
    }
    b->screen = NULL;
    b->pen_red = b->pen_white = b->pen_shade = -1;
}

void boing_draw(Boing *b, struct RastPort *rp, int left, int top, int width, int height)
{
    int x0, y0;
    if (!b->frames[b->frame] || width < b->size || height < b->size)
        return;
    x0 = left + (width - b->size) / 2;
    y0 = top + (height - b->size) / 2;
    WriteChunkyPixels(rp, (ULONG)x0, (ULONG)y0,
                      (ULONG)(x0 + b->size - 1), (ULONG)(y0 + b->size - 1),
                      b->frames[b->frame], (LONG)b->size);
}

void boing_step(Boing *b, struct RastPort *rp, int left, int top, int width, int height)
{
    b->frame = (b->frame + 1) % BOING_FRAMES;
    boing_draw(b, rp, left, top, width, height);
}
