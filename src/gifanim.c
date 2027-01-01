/* gifanim.c - every frame of an animated GIF, composed */

#include <stdlib.h>
#include <string.h>
#include "gifanim.h"

typedef struct {
    const unsigned char *d;
    long len, pos;
} Rd;

static int byte(Rd *r) { return r->pos < r->len ? r->d[r->pos++] : -1; }
static int word(Rd *r) { int a = byte(r), b = byte(r); return a < 0 || b < 0 ? -1 : a | (b << 8); }

static void skip_blocks(Rd *r)
{
    int n;
    while ((n = byte(r)) > 0)
        r->pos += n;
}

/* An index into the shared palette for this colour, added if new. */
static int pal_index(GifAnim *g, const unsigned char *rgb)
{
    int i;
    for (i = 0; i < g->ncolors; i++)
        if (!memcmp(g->pal + 3 * i, rgb, 3))
            return i;
    if (g->ncolors >= 255)                 /* 255 is kept for "transparent" */
        return -1;
    memcpy(g->pal + 3 * g->ncolors, rgb, 3);
    return g->ncolors++;
}

/* The LZW tables: 16 KB, only while decoding. */
typedef struct {
    unsigned short prefix[4096];
    unsigned char suffix[4096], stack[4097];
} Lzw;

/* LZW-decode one frame's pixels (palette indexes) into out (w*h). */
static int lzw(Rd *r, Lzw *t, unsigned char *out, long npix)
{
    unsigned short *prefix = t->prefix;
    unsigned char *suffix = t->suffix, *stack = t->stack;
    int min = byte(r), clear, eoi, avail, size, mask, old = -1, first = 0, bits = 0, n, code;
    unsigned long acc = 0;
    long o = 0;
    int left = 0;

    if (min < 1 || min > 11)
        return -1;
    clear = 1 << min;
    eoi = clear + 1;
    avail = clear + 2;
    size = min + 1;
    mask = (1 << size) - 1;
    for (n = 0; n < clear; n++) {
        prefix[n] = 0;
        suffix[n] = (unsigned char)n;
    }
    for (;;) {
        while (bits < size) {
            int c;
            if (!left) {
                left = byte(r);
                if (left <= 0)
                    goto done;
            }
            if ((c = byte(r)) < 0)
                goto done;
            left--;
            acc |= (unsigned long)c << bits;
            bits += 8;
        }
        code = (int)(acc & (unsigned long)mask);
        acc >>= size;
        bits -= size;
        if (code == clear) {
            size = min + 1;
            mask = (1 << size) - 1;
            avail = clear + 2;
            old = -1;
            continue;
        }
        if (code == eoi)
            break;
        if (old < 0) {
            if (code >= clear)
                break;
            if (o < npix)
                out[o++] = (unsigned char)code;
            old = first = code;
            continue;
        }
        {
            int in = code, sp = 0;
            if (code > avail)
                break;
            if (code == avail) {
                stack[sp++] = (unsigned char)first;
                code = old;
            }
            while (code >= clear && sp < 4096) {
                stack[sp++] = suffix[code];
                code = prefix[code];
            }
            first = suffix[code];
            stack[sp++] = (unsigned char)first;
            while (sp > 0 && o < npix)
                out[o++] = stack[--sp];
            if (avail < 4096) {
                prefix[avail] = (unsigned short)old;
                suffix[avail] = (unsigned char)first;
                avail++;
                if ((avail & mask) == 0 && avail < 4096) {
                    size++;
                    mask = (1 << size) - 1;
                }
            }
            old = in;
        }
    }
done:
    while (left > 0) {                     /* rest of this sub-block, then the others */
        r->pos += left;
        left = 0;
    }
    skip_blocks(r);
    while (o < npix)
        out[o++] = 0;
    return 0;
}

void gifanim_free(GifAnim *g)
{
    int i;
    for (i = 0; i < g->nframes; i++)
        free(g->frames[i]);
    free(g->frames);
    free(g->delays);
    memset(g, 0, sizeof(*g));
}

int gifanim_decode(const void *data, long len, long max_pixels, GifAnim *g)
{
    Rd r;
    unsigned char gct[256 * 3], lct[256 * 3], map[256];
    unsigned char *canvas = NULL, *prev = NULL, *pix = NULL;
    Lzw *tab = NULL;
    int flags, gsize = 0, i, cap = 0;
    int delay = 0, trans = -1, disposal = 0;
    long npix;

    memset(g, 0, sizeof(*g));
    r.d = (const unsigned char *)data;
    r.len = len;
    r.pos = 0;
    if (len < 13 || memcmp(r.d, "GIF8", 4) != 0)
        return -1;
    r.pos = 6;
    g->w = word(&r);
    g->h = word(&r);
    flags = byte(&r);
    byte(&r);                              /* background colour: shown as transparent */
    byte(&r);
    if (g->w <= 0 || g->h <= 0)
        return -1;
    npix = (long)g->w * g->h;
    if (npix > max_pixels)
        return -1;
    if (flags & 0x80) {
        gsize = 2 << (flags & 7);
        if (r.pos + 3 * gsize > len)
            return -1;
        memcpy(gct, r.d + r.pos, (size_t)(3 * gsize));
        r.pos += 3 * gsize;
    }
    g->transparent = 255;
    if (!(canvas = malloc((size_t)npix)) || !(prev = malloc((size_t)npix)) || !(pix = malloc((size_t)npix)) ||
        !(tab = malloc(sizeof(Lzw))))
        goto fail;
    memset(canvas, 255, (size_t)npix);

    for (;;) {
        int c = byte(&r);
        if (c < 0 || c == 0x3B)
            break;
        if (c == 0x21) {
            int label = byte(&r);
            if (label == 0xF9) {               /* graphic control: delay, transparency, disposal */
                int n = byte(&r);
                if (n >= 4) {
                    int f = byte(&r);
                    delay = word(&r);
                    trans = byte(&r);
                    if (!(f & 1))
                        trans = -1;
                    disposal = (f >> 2) & 7;
                    r.pos += n - 4;
                } else if (n > 0) {
                    r.pos += n;
                }
                skip_blocks(&r);
            } else {
                skip_blocks(&r);
            }
            continue;
        }
        if (c != 0x2C)
            goto fail;
        {
            int fx = word(&r), fy = word(&r), fw = word(&r), fh = word(&r), ff = byte(&r);
            const unsigned char *ct = gct;
            int csize = gsize, x, y, pass, row;
            long fpix;
            if (fw <= 0 || fh <= 0 || fx < 0 || fy < 0 || ff < 0)
                goto fail;
            if (ff & 0x80) {
                csize = 2 << (ff & 7);
                if (r.pos + 3 * csize > len)
                    goto fail;
                memcpy(lct, r.d + r.pos, (size_t)(3 * csize));
                r.pos += 3 * csize;
                ct = lct;
            }
            if (!csize)
                goto fail;
            for (i = 0; i < 256; i++) {
                int k = i < csize ? pal_index(g, ct + 3 * i) : 0;
                if (k < 0)
                    goto fail;                 /* more than 255 colours in all */
                map[i] = (unsigned char)k;
            }
            fpix = (long)fw * fh;
            if (fpix > npix * 4)
                goto fail;
            if (fpix > npix) {
                unsigned char *np = realloc(pix, (size_t)fpix);
                if (!np)
                    goto fail;
                pix = np;
            }
            if (lzw(&r, tab, pix, fpix) < 0)
                goto fail;
            if (disposal == 3)
                memcpy(prev, canvas, (size_t)npix);
            /* onto the canvas (interlaced rows in their order) */
            for (pass = 0, row = 0, y = 0; row < fh; row++) {
                static const int start[4] = { 0, 4, 2, 1 }, step[4] = { 8, 8, 4, 2 };
                int ry = row;
                if (ff & 0x40) {
                    while (pass < 4 && y >= fh) {
                        pass++;
                        y = pass < 4 ? start[pass] : fh;
                    }
                    if (pass >= 4)
                        break;
                    ry = y;
                    y += step[pass];
                }
                if (fy + ry >= g->h)
                    continue;
                for (x = 0; x < fw && fx + x < g->w; x++) {
                    int v = pix[(long)row * fw + x];
                    if (v == trans)
                        continue;
                    canvas[(long)(fy + ry) * g->w + fx + x] = map[v];
                }
            }
            /* keep this frame */
            if (g->nframes == cap) {
                int ncap = cap ? cap * 2 : 8;
                unsigned char **nf;
                unsigned short *nd;
                if ((long)ncap * npix > max_pixels * 4 && g->nframes >= 2)
                    break;                     /* enough memory used: loop what we have */
                nf = realloc(g->frames, (size_t)ncap * sizeof(*nf));
                if (!nf)
                    goto fail;
                g->frames = nf;
                nd = realloc(g->delays, (size_t)ncap * sizeof(*nd));
                if (!nd)
                    goto fail;
                g->delays = nd;
                cap = ncap;
            }
            if ((long)(g->nframes + 1) * npix > max_pixels)
                break;
            if (!(g->frames[g->nframes] = malloc((size_t)npix)))
                goto fail;
            memcpy(g->frames[g->nframes], canvas, (size_t)npix);
            /* browsers treat very short delays as 0.1 s */
            g->delays[g->nframes] = (unsigned short)(delay < 2 ? 10 : delay);
            g->nframes++;
            /* what this frame leaves for the next */
            if (disposal == 2 && fx < g->w) {   /* (a frame may lie outside the picture) */
                for (y = fy; y < fy + fh && y < g->h; y++)
                    memset(canvas + (long)y * g->w + fx, 255,
                           (size_t)(fx + fw > g->w ? g->w - fx : fw));
            } else if (disposal == 3) {
                memcpy(canvas, prev, (size_t)npix);
            }
            delay = 0;
            trans = -1;
            disposal = 0;
        }
    }
    free(canvas);
    free(prev);
    free(pix);
    free(tab);
    if (g->nframes < 2) {
        gifanim_free(g);
        return -1;                             /* one frame: the datatype shows it */
    }
    return 0;
fail:
    free(canvas);
    free(prev);
    free(pix);
    free(tab);
    gifanim_free(g);
    return -1;
}
