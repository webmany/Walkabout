/* test_gifanim.c - frames of an animated GIF */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gifanim.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static unsigned char *slurp(const char *f, long *n)
{
    FILE *fp = fopen(f, "rb");
    unsigned char *b;
    if (!fp)
        return NULL;
    fseek(fp, 0, SEEK_END);
    *n = ftell(fp);
    rewind(fp);
    b = malloc((size_t)*n);
    if (b && fread(b, 1, (size_t)*n, fp) != (size_t)*n) {
        free(b);
        b = NULL;
    }
    fclose(fp);
    return b;
}

/* the colour of frame k at x,y */
static void rgb(const GifAnim *g, int k, int x, int y, int *r, int *gr, int *b)
{
    int i = g->frames[k][y * g->w + x];
    *r = i < g->ncolors ? g->pal[3 * i] : -1;
    *gr = i < g->ncolors ? g->pal[3 * i + 1] : -1;
    *b = i < g->ncolors ? g->pal[3 * i + 2] : -1;
}

int main(void)
{
    static const int want[4][3] = { { 255, 0, 0 }, { 0, 160, 0 }, { 0, 0, 255 }, { 255, 200, 0 } };
    GifAnim g;
    long n, i;
    unsigned char *d = slurp("tests/pages/anim.gif", &n);
    int k, r, gr, b;

    CHECK(d != NULL);
    CHECK(d && gifanim_decode(d, n, 1000000, &g) == 0);
    CHECK(g.nframes == 4 && g.w == 40 && g.h == 30);
    for (k = 0; k < g.nframes && k < 4; k++) {
        rgb(&g, k, k * 8 + 5, 10, &r, &gr, &b);
        CHECK(r == want[k][0] && gr == want[k][1] && b == want[k][2]);
        rgb(&g, k, 39, 0, &r, &gr, &b);
        CHECK(r == 255 && gr == 255 && b == 255);       /* the white around it */
    }
    CHECK(g.delays[0] == 20 && g.delays[3] == 40);
    gifanim_free(&g);
    /* too big for the limit: refused */
    CHECK(gifanim_decode(d, n, 100, &g) == -1);
    /* a frame limit keeps the first frames only */
    CHECK(gifanim_decode(d, n, 40 * 30 * 2, &g) == 0 && g.nframes == 2);
    gifanim_free(&g);
    /* cut short anywhere: no crash, and nothing half-made */
    for (i = 0; d && i < n; i += 7)
        if (gifanim_decode(d, i, 1000000, &g) == 0)
            gifanim_free(&g);
    /* a still GIF is left to the datatype */
    {
        long sn;
        unsigned char *s = slurp("tests/pages/button.gif", &sn);
        CHECK(s && gifanim_decode(s, sn, 1000000, &g) == -1);
        free(s);
    }
    /* random bytes after the header */
    if (d) {
        unsigned char *junk = malloc((size_t)n);
        memcpy(junk, d, (size_t)n);
        for (i = 40; i < n; i++)
            junk[i] = (unsigned char)(i * 131 + 7);
        if (gifanim_decode(junk, n, 1000000, &g) == 0)
            gifanim_free(&g);
        free(junk);
    }
    /* frames placed past the right edge that clear their area after
       (disposal 2): once wrote past the canvas */
    if (d) {
        unsigned char *m = malloc((size_t)n);
        long q = 13 + ((d[10] & 0x80) ? 3L * (2 << (d[10] & 7)) : 0);
        int nimg = 0;
        memcpy(m, d, (size_t)n);
        while (q < n && m[q] != 0x3B) {
            if (m[q] == 0x21) {
                if (m[q + 1] == 0xF9)
                    m[q + 3] = (unsigned char)((m[q + 3] & ~0x1C) | (2 << 2));
                q += 2;
                while (q < n && m[q])
                    q += m[q] + 1;
                q++;
            } else if (m[q] == 0x2C) {
                if (nimg++ > 0) {
                    m[q + 1] = 100;        /* left = 100, picture is 40 wide */
                    m[q + 2] = 0;
                }
                q += 10 + ((m[q + 9] & 0x80) ? 3L * (2 << (m[q + 9] & 7)) : 0);
                q++;                       /* LZW minimum code size */
                while (q < n && m[q])
                    q += m[q] + 1;
                q++;
            } else {
                break;
            }
        }
        CHECK(nimg == 4);
        CHECK(gifanim_decode(m, n, 1000000, &g) == 0 && g.nframes == 4);
        gifanim_free(&g);
        free(m);
    }
    free(d);
    printf("gifanim: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
