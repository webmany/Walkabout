#include <math.h>

#include "pulse_art.h"

const unsigned long pulse_palette[PC_COUNT] = {
    0x0A0E2C, 0x111940, 0x1A2556, 0x24326C,  /* sky */
    0x6A78A8, 0xE8F0FF,                       /* stars */
    0xFFFFFF, 0xFFE28A, 0xFF9A40, 0xB04A2A,   /* meteor head to tail */
    0x2A1A04, 0xF2BE36, 0xFFE89A, 0xB07818,   /* W: outline, fill, light, shade */
    0x05071A,                                 /* frame */
};

typedef struct { double x, y; } V;

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Distance from p to segment ab. */
static double seg_dist(V p, V a, V b)
{
    double dx = b.x - a.x, dy = b.y - a.y;
    double t = clamp01(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy));
    double ex = a.x + t * dx - p.x, ey = a.y + t * dy - p.y;
    return sqrt(ex * ex + ey * ey);
}

/* The W: four slanted strokes, thicker on the outside like a bold serif
   capital, cut flat at the top and bottom. Returns how far inside (> 0)
   or outside (< 0) the letter the point is, in letter units. */
#define W_TOP 0.27
#define W_BOT 0.75
static double w_inside(V p)
{
    static const V pts[5] = {
        { 0.17, W_TOP - 0.05 }, { 0.35, W_BOT + 0.05 }, { 0.50, 0.40 },
        { 0.65, W_BOT + 0.05 }, { 0.83, W_TOP - 0.05 }
    };
    static const double half[4] = { 0.068, 0.045, 0.068, 0.045 };
    double best = -1.0, slab;
    int i;
    for (i = 0; i < 4; i++) {
        double d = half[i] - seg_dist(p, pts[i], pts[i + 1]);
        if (d > best)
            best = d;
    }
    /* intersect with the band between the top and bottom lines */
    slab = p.y - W_TOP;
    if (W_BOT - p.y < slab)
        slab = W_BOT - p.y;
    return slab < best ? slab : best;
}

/* Meteors: each crosses the square once per cycle from the upper right
   towards the lower left, at its own height and time. */
#define NMET 3
static int meteor_colour(V p, int frame, int nframes)
{
    static const struct { double phase, offset, len; } met[NMET] = {
        { 0.00, -0.25, 0.70 }, { 0.37, 0.30, 0.55 }, { 0.68, 0.02, 0.62 }
    };
    const double dx = -0.866, dy = 0.5;      /* travel direction, 30 degrees down */
    int i, best = -1;
    double bestv = 0;

    for (i = 0; i < NMET; i++) {
        double t = fmod((double)frame / nframes + met[i].phase, 1.0);
        /* head runs from beyond the top right to beyond the bottom left */
        double travel = 1.6 + met[i].len;
        V head;
        double rx, ry, s, perp, w, f;
        head.x = 1.25 + met[i].offset * 0.5 + dx * travel * t;
        head.y = -0.15 + met[i].offset + dy * travel * t;
        rx = p.x - head.x;
        ry = p.y - head.y;
        s = -(rx * dx + ry * dy);            /* distance back along the tail */
        perp = fabs(rx * dy - ry * dx);
        if (s < -0.03 || s > met[i].len)
            continue;
        f = s < 0 ? 0 : s / met[i].len;      /* 0 at the head, 1 at the tail end */
        w = 0.030 * (1.0 - f) + 0.010;
        if (perp > w)
            continue;
        f += perp / w * 0.25;                /* dimmer at the edges */
        if (best < 0 || 1 - f > bestv) {
            bestv = 1 - f;
            best = f < 0.12 ? PC_MET_HEAD : f < 0.35 ? PC_MET_HOT : f < 0.65 ? PC_MET_WARM : PC_MET_COOL;
        }
    }
    return best;
}

static int star_colour(int x, int y, int size, int frame)
{
    static const struct { double x, y; int twinkle; } stars[] = {
        { 0.08, 0.10, 0 }, { 0.30, 0.06, 1 }, { 0.62, 0.12, 0 }, { 0.90, 0.08, 2 },
        { 0.05, 0.55, 1 }, { 0.94, 0.48, 0 }, { 0.18, 0.92, 2 }, { 0.50, 0.90, 0 },
        { 0.82, 0.93, 1 }, { 0.44, 0.22, 0 }, { 0.74, 0.30, 2 },
    };
    unsigned i;
    for (i = 0; i < sizeof(stars) / sizeof(stars[0]); i++)
        if ((int)(stars[i].x * size) == x && (int)(stars[i].y * size) == y) {
            int on = stars[i].twinkle == 0 || ((frame / 2 + stars[i].twinkle) % 3) != 0;
            return on ? PC_STAR : PC_STAR_DIM;
        }
    return -1;
}

void pulse_render(int size, int frame, int nframes, unsigned char *out)
{
    int x, y;
    double px = 1.0 / size;

    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            V p;
            double in, in_ul;
            int c;

            p.x = (x + 0.5) * px;
            p.y = (y + 0.5) * px;

            if (x == 0 || y == 0 || x == size - 1 || y == size - 1) {
                out[y * size + x] = PC_FRAME;
                continue;
            }

            c = PC_SKY0 + (int)(p.y * 4.0);
            if (c > PC_SKY3)
                c = PC_SKY3;
            {
                int s = star_colour(x, y, size, frame);
                int m = meteor_colour(p, frame, nframes);
                if (s >= 0)
                    c = s;
                if (m >= 0)
                    c = m;
            }

            in = w_inside(p);
            if (in > 0) {
                V q;
                q.x = p.x - 1.5 * px;
                q.y = p.y - 1.5 * px;
                in_ul = w_inside(q);
                q.x = p.x + 1.5 * px;
                q.y = p.y + 1.5 * px;
                if (in_ul <= 0)
                    c = PC_W_LIGHT;              /* lit from the upper left */
                else if (w_inside(q) <= 0)
                    c = PC_W_DARK;
                else
                    c = PC_W_FILL;
            } else if (in > -1.6 * px) {
                c = PC_W_EDGE;
            }
            out[y * size + x] = (unsigned char)c;
        }
    }
}
