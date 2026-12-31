/* A small inflate (DEFLATE decoder) for gzip-compressed pages. See inflate.h.

   Huffman codes are decoded through a 9-bit lookup table, falling back to
   walking the canonical code a bit at a time for the few longer codes. */

#include <stdlib.h>
#include <string.h>

#include "inflate.h"

#define MAXBITS  15
#define FASTBITS 9

typedef struct {
    short count[MAXBITS + 1];     /* codes of each length */
    short symbol[320];            /* symbols in canonical order */
    short fast[1 << FASTBITS];    /* (symbol << 4) | length, or -1 */
} Huff;

typedef struct {
    const unsigned char *in;
    long inlen, pos;
    unsigned long bitbuf;
    int bitcnt;
    unsigned char *out;
    long outlen, outcap, maxout;
    int err;                      /* 1 ran out of input, 2 bad data, 3 no memory */
} St;

static int getbits(St *s, int need)
{
    unsigned long val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->pos >= s->inlen) {
            s->err = s->err ? s->err : 1;
            return 0;
        }
        val |= (unsigned long)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1UL << need) - 1));
}

static int room(St *s, long more)
{
    if (s->outlen + more <= s->outcap)
        return 1;
    {
        long cap = s->outcap ? s->outcap : 16384;
        unsigned char *n;
        while (cap < s->outlen + more)
            cap *= 2;
        if (cap > s->maxout)
            cap = s->maxout;
        if (s->outlen + more > cap) {
            s->err = 3;
            return 0;
        }
        if (!(n = realloc(s->out, (size_t)cap + 1))) {
            s->err = 3;
            return 0;
        }
        s->out = n;
        s->outcap = cap;
    }
    return 1;
}

/* Build a code from lengths. Returns 0, or -1 if over-subscribed. */
static int build(Huff *h, const short *length, int n)
{
    short offs[MAXBITS + 2];
    int sym, len, left = 1, code, k;

    memset(h->count, 0, sizeof(h->count));
    for (sym = 0; sym < n; sym++)
        h->count[length[sym]]++;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return -1;
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++)
        offs[len + 1] = offs[len] + h->count[len];
    for (sym = 0; sym < n; sym++)
        if (length[sym])
            h->symbol[offs[length[sym]]++] = (short)sym;

    /* the lookup table: deflate sends codes most significant bit first,
       but bits are taken from the low end, so index by the reversed code */
    for (k = 0; k < (1 << FASTBITS); k++)
        h->fast[k] = -1;
    code = 0;
    k = 0;                                   /* index into symbol[] */
    for (len = 1; len <= FASTBITS; len++) {
        int i;
        for (i = 0; i < h->count[len]; i++, code++, k++) {
            int rev = 0, b, fill;
            for (b = 0; b < len; b++)
                if (code & (1 << b))
                    rev |= 1 << (len - 1 - b);
            for (fill = rev; fill < (1 << FASTBITS); fill += 1 << len)
                h->fast[fill] = (short)((h->symbol[k] << 4) | len);
        }
        code <<= 1;
    }
    return 0;
}

static int decode(St *s, const Huff *h)
{
    int code = 0, first = 0, index = 0, len;

    while (s->bitcnt <= 24 - 8 && s->pos < s->inlen) {
        s->bitbuf |= (unsigned long)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    if (s->bitcnt >= FASTBITS) {
        int e = h->fast[s->bitbuf & ((1 << FASTBITS) - 1)];
        if (e >= 0) {
            s->bitbuf >>= e & 15;
            s->bitcnt -= e & 15;
            return e >> 4;
        }
    }
    for (len = 1; len <= MAXBITS; len++) {
        int count;
        code |= getbits(s, 1);
        if (s->err)
            return -1;
        count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->err = 2;
    return -1;
}

static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                          257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                          8193, 12289, 16385, 24577 };
static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int codes(St *s, const Huff *lc, const Huff *dc)
{
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0)
            return -1;
        if (sym < 256) {
            if (!room(s, 1))
                return -1;
            s->out[s->outlen++] = (unsigned char)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            long len, dist;
            unsigned char *from, *to;
            sym -= 257;
            if (sym >= 29) {
                s->err = 2;
                return -1;
            }
            len = lbase[sym] + getbits(s, lext[sym]);
            sym = decode(s, dc);
            if (sym < 0 || sym >= 30) {
                s->err = s->err ? s->err : 2;
                return -1;
            }
            dist = dbase[sym] + getbits(s, dext[sym]);
            if (s->err)
                return -1;
            if (dist > s->outlen) {
                s->err = 2;
                return -1;
            }
            if (!room(s, len))
                return -1;
            to = s->out + s->outlen;
            from = to - dist;
            s->outlen += len;
            while (len--)
                *to++ = *from++;            /* may overlap: byte by byte */
        }
    }
}

static int stored(St *s)
{
    unsigned len, nlen;
    /* to a byte boundary, giving back whole bytes already read ahead */
    s->pos -= s->bitcnt / 8;
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->pos + 4 > s->inlen) {
        s->err = 1;
        return -1;
    }
    len = s->in[s->pos] | (s->in[s->pos + 1] << 8);
    nlen = s->in[s->pos + 2] | (s->in[s->pos + 3] << 8);
    s->pos += 4;
    if (len != (~nlen & 0xFFFF)) {
        s->err = 2;
        return -1;
    }
    if (s->pos + (long)len > s->inlen) {
        len = (unsigned)(s->inlen - s->pos);       /* keep what there is */
        s->err = 1;
    }
    if (!room(s, len))
        return -1;
    memcpy(s->out + s->outlen, s->in + s->pos, len);
    s->outlen += len;
    s->pos += len;
    return s->err ? -1 : 0;
}

static Huff fixed_l, fixed_d;
static int fixed_built;

static int fixed(St *s)
{
    if (!fixed_built) {
        short l[288];
        int i;
        for (i = 0; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        build(&fixed_l, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        build(&fixed_d, l, 30);
        fixed_built = 1;
    }
    return codes(s, &fixed_l, &fixed_d);
}

static int dynamic(St *s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[320];
    Huff *lc, *dc;
    int nlen, ndist, ncode, index, rc = -1;

    nlen = getbits(s, 5) + 257;
    ndist = getbits(s, 5) + 1;
    ncode = getbits(s, 4) + 4;
    if (s->err)
        return -1;
    if (nlen > 286 || ndist > 30) {
        s->err = 2;
        return -1;
    }
    if (!(lc = malloc(sizeof(Huff) * 2))) {
        s->err = 3;
        return -1;
    }
    dc = lc + 1;
    for (index = 0; index < ncode; index++)
        lengths[order[index]] = (short)getbits(s, 3);
    for (; index < 19; index++)
        lengths[order[index]] = 0;
    if (s->err || build(lc, lengths, 19) != 0)
        goto out;
    index = 0;
    while (index < nlen + ndist) {
        int sym = decode(s, lc), len = 0, rep;
        if (sym < 0)
            goto out;
        if (sym < 16) {
            lengths[index++] = (short)sym;
            continue;
        }
        if (sym == 16) {
            if (index == 0)
                goto bad;
            len = lengths[index - 1];
            rep = 3 + getbits(s, 2);
        } else if (sym == 17) {
            rep = 3 + getbits(s, 3);
        } else {
            rep = 11 + getbits(s, 7);
        }
        if (s->err)
            goto out;
        if (index + rep > nlen + ndist)
            goto bad;
        while (rep--)
            lengths[index++] = (short)len;
    }
    if (lengths[256] == 0)
        goto bad;
    if (build(lc, lengths, nlen) != 0 || build(dc, lengths + nlen, ndist) != 0)
        goto bad;
    rc = codes(s, lc, dc);
    goto out;
bad:
    s->err = 2;
out:
    free(lc);
    return rc;
}

static unsigned long crc32_of(const unsigned char *p, long n)
{
    static unsigned long table[256];
    static int built;
    unsigned long c = 0xFFFFFFFFUL;
    if (!built) {
        unsigned long k, v;
        int b;
        for (k = 0; k < 256; k++) {
            v = k;
            for (b = 0; b < 8; b++)
                v = (v & 1) ? 0xEDB88320UL ^ (v >> 1) : v >> 1;
            table[k] = v;
        }
        built = 1;
    }
    while (n--)
        c = table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFUL;
}

int inflate_data(const unsigned char *in, long inlen, int format, long max_out, char **out, long *outlen)
{
    St s;
    int last, rc, zlib = 0;

    *out = NULL;
    *outlen = 0;
    memset(&s, 0, sizeof(s));
    s.in = in;
    s.inlen = inlen;
    s.maxout = max_out;

    if (format == INFLATE_GZIP) {
        int flags;
        if (inlen < 10 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8)
            return INFLATE_BAD;
        flags = in[3];
        s.pos = 10;
        if (flags & 4) {                               /* FEXTRA */
            if (s.pos + 2 > inlen)
                return INFLATE_BAD;
            s.pos += 2 + (in[s.pos] | (in[s.pos + 1] << 8));
        }
        if (flags & 8)                                 /* FNAME */
            while (s.pos < inlen && in[s.pos++])
                ;
        if (flags & 16)                                /* FCOMMENT */
            while (s.pos < inlen && in[s.pos++])
                ;
        if (flags & 2)                                 /* FHCRC */
            s.pos += 2;
        if (s.pos > inlen)
            return INFLATE_BAD;
    } else if (inlen >= 2 && (in[0] & 0x0F) == 8 && (in[0] >> 4) <= 7 && ((in[0] << 8) | in[1]) % 31 == 0) {
        if (in[1] & 0x20)
            return INFLATE_BAD;                        /* preset dictionary: not for web pages */
        s.pos = 2;
        zlib = 1;
    }                                                  /* else raw deflate */

    if (!room(&s, 1))
        return INFLATE_NOMEM;
    do {
        int type;
        last = getbits(&s, 1);
        type = getbits(&s, 2);
        if (s.err)
            break;
        if (type == 0)
            rc = stored(&s);
        else if (type == 1)
            rc = fixed(&s);
        else if (type == 2)
            rc = dynamic(&s);
        else {
            s.err = 2;
            rc = -1;
        }
        if (rc)
            break;
    } while (!last);

    if (!s.err && zlib) {
        long at = s.pos - s.bitcnt / 8;
        if (at + 4 <= inlen) {
            unsigned long a = 1, b = 0, sum;
            long k;
            for (k = 0; k < s.outlen; k++) {
                a += s.out[k];
                if (a >= 65521)
                    a -= 65521;
                b += a;
                if (b >= 65521)
                    b -= 65521;
            }
            sum = ((unsigned long)in[at] << 24) | ((unsigned long)in[at + 1] << 16) | ((unsigned long)in[at + 2] << 8) |
                  in[at + 3];
            if (sum != ((b << 16) | a))
                s.err = 2;
        }
    }
    if (!s.err && format == INFLATE_GZIP) {
        long at = s.pos - s.bitcnt / 8;                /* trailer starts after the last whole byte */
        if (at + 8 <= inlen) {
            unsigned long crc = in[at] | ((unsigned long)in[at + 1] << 8) | ((unsigned long)in[at + 2] << 16) |
                                ((unsigned long)in[at + 3] << 24);
            if (crc != crc32_of(s.out, s.outlen))
                s.err = 2;
        }
    }

    if (s.err == 3) {
        free(s.out);
        return INFLATE_NOMEM;
    }
    if (s.err == 2 && s.outlen == 0) {
        free(s.out);
        return INFLATE_BAD;
    }
    s.out[s.outlen] = '\0';
    *out = (char *)s.out;
    *outlen = s.outlen;
    /* damaged part way through: show what came out, as for a short page */
    return s.err ? INFLATE_PARTIAL : INFLATE_OK;
}

int inflate_encoding(const char *ce)
{
    char w[16];
    int i = 0;
    while (*ce == ' ')
        ce++;
    while (ce[i] && ce[i] != ' ' && ce[i] != ',' && ce[i] != ';' && i < 15) {
        w[i] = (ce[i] >= 'A' && ce[i] <= 'Z') ? (char)(ce[i] + 32) : ce[i];
        i++;
    }
    w[i] = '\0';
    if (!strcmp(w, "gzip") || !strcmp(w, "x-gzip"))
        return INFLATE_GZIP;
    if (!strcmp(w, "deflate"))
        return INFLATE_ZLIB;
    return 0;
}
