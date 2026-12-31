/* imgsize.c - a picture's width and height from its first bytes */

#include "imgsize.h"

static unsigned be16(const unsigned char *p) { return ((unsigned)p[0] << 8) | p[1]; }
static unsigned le16(const unsigned char *p) { return ((unsigned)p[1] << 8) | p[0]; }
static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | p[3];
}

static int ok(long w, long h, int *pw, int *ph)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return 0;
    *pw = (int)w;
    *ph = (int)h;
    return 1;
}

int image_dims(const void *data, long len, int *w, int *h)
{
    const unsigned char *d = (const unsigned char *)data;
    long i;

    if (!d || len < 10)
        return 0;
    /* GIF: logical screen size */
    if (d[0] == 'G' && d[1] == 'I' && d[2] == 'F' && d[3] == '8')
        return ok(le16(d + 6), le16(d + 8), w, h);
    /* PNG: the IHDR chunk comes first */
    if (len >= 24 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G' &&
        d[12] == 'I' && d[13] == 'H' && d[14] == 'D' && d[15] == 'R')
        return ok((long)be32(d + 16), (long)be32(d + 20), w, h);
    /* BMP */
    if (len >= 26 && d[0] == 'B' && d[1] == 'M') {
        long bw = (long)(d[18] | (d[19] << 8) | ((unsigned long)d[20] << 16) | ((unsigned long)d[21] << 24));
        long bh = (long)(d[22] | (d[23] << 8) | ((unsigned long)d[24] << 16) | ((unsigned long)d[25] << 24));
        if (bh & 0x80000000L)
            bh = 0x100000000LL - (long long)(unsigned long)bh > 16384 ? 0 :
                 (long)(0x100000000LL - (long long)(unsigned long)bh);   /* negative: top-down */
        return ok(bw, bh, w, h);
    }
    /* IFF ILBM: BMHD w,h */
    if (len >= 24 && d[0] == 'F' && d[1] == 'O' && d[2] == 'R' && d[3] == 'M' &&
        d[8] == 'I' && d[9] == 'L' && d[10] == 'B' && d[11] == 'M') {
        for (i = 12; i + 12 <= len; ) {
            unsigned long sz = be32(d + i + 4);
            if (d[i] == 'B' && d[i + 1] == 'M' && d[i + 2] == 'H' && d[i + 3] == 'D')
                return ok(be16(d + i + 8), be16(d + i + 10), w, h);
            if (sz > (unsigned long)len)
                break;
            i += 8 + (long)sz + (long)(sz & 1);
        }
        return 0;
    }
    /* JPEG: walk the segments to a start-of-frame */
    if (d[0] == 0xFF && d[1] == 0xD8) {
        i = 2;
        while (i + 9 < len) {
            unsigned m, sl;
            if (d[i] != 0xFF) {
                i++;                           /* not a marker: resync */
                continue;
            }
            m = d[i + 1];
            if (m == 0xFF) {                   /* fill byte */
                i++;
                continue;
            }
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
                i += 2;                        /* markers without a length */
                continue;
            }
            if (m == 0xD9 || m == 0xDA)        /* end of image / start of scan */
                return 0;
            sl = be16(d + i + 2);
            if ((m >= 0xC0 && m <= 0xCF) && m != 0xC4 && m != 0xC8 && m != 0xCC)
                return ok(be16(d + i + 7), be16(d + i + 5), w, h);
            if (sl < 2)
                return 0;
            i += 2 + (long)sl;
        }
    }
    return 0;
}
