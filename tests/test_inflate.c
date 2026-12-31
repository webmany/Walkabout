/* inflate.c against the host's zlib: every compression level and format,
   text, random and repetitive data, damaged and truncated input. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "inflate.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* windowBits: 15+16 gzip, 15 zlib, -15 raw */
static unsigned char *pack(const unsigned char *in, long n, int level, int wbits, int strategy, long *outn)
{
    z_stream z;
    unsigned char *out = malloc((size_t)n + n / 100 + 1024);
    memset(&z, 0, sizeof(z));
    deflateInit2(&z, level, Z_DEFLATED, wbits, 8, strategy);
    z.next_in = (unsigned char *)in;
    z.avail_in = (unsigned)n;
    z.next_out = out;
    z.avail_out = (unsigned)(n + n / 100 + 1024);
    deflate(&z, Z_FINISH);
    *outn = (long)z.total_out;
    deflateEnd(&z);
    return out;
}

static void roundtrip(const char *what, const unsigned char *data, long n)
{
    static const int wbits[3] = { 15 + 16, 15, -15 };
    static const int fmt[3] = { INFLATE_GZIP, INFLATE_ZLIB, INFLATE_ZLIB };
    int level, w, strat;
    for (w = 0; w < 3; w++)
        for (level = 0; level <= 9; level += 3)
            for (strat = 0; strat < 3; strat++) {
                static const int strategies[3] = { Z_DEFAULT_STRATEGY, Z_FIXED, Z_HUFFMAN_ONLY };
                long cn, on = -1;
                char *o = NULL;
                unsigned char *c = pack(data, n, level, wbits[w], strategies[strat], &cn);
                int rc = inflate_data(c, cn, fmt[w], 64L << 20, &o, &on);
                checks++;
                if (rc != INFLATE_OK || on != n || memcmp(o, data, (size_t)n) != 0) {
                    failures++;
                    printf("FAIL %s: format %d level %d strategy %d: rc %d, %ld of %ld bytes\n", what, w, level,
                           strat, rc, on, n);
                }
                free(o);
                free(c);
            }
}

int main(void)
{
    long n = 300000, i, cn, on;
    unsigned char *text = malloc((size_t)n), *rnd = malloc((size_t)n), *rep = malloc((size_t)n), *c;
    char *o;
    unsigned long seed = 12345;
    const char *words[] = { "the ", "Amiga ", "web ", "<p>", "browser ", "</a>\n", "Walkabout ", "colour " };

    for (i = 0; i < n; i++) {
        seed = seed * 1103515245UL + 12345;
        rnd[i] = (unsigned char)(seed >> 16);
        rep[i] = (unsigned char)("abcabcabd"[i % 9]);
    }
    for (i = 0; i < n;) {
        const char *wd;
        seed = seed * 1103515245UL + 12345;
        wd = words[(seed >> 16) & 7];
        while (*wd && i < n)
            text[i++] = (unsigned char)*wd++;
    }
    roundtrip("text", text, n);
    roundtrip("random", rnd, 70000);
    roundtrip("repeats", rep, n);
    roundtrip("one byte", (const unsigned char *)"x", 1);
    roundtrip("empty", (const unsigned char *)"", 0);

    /* truncated: partial, with a prefix of the page */
    c = pack(text, n, 6, 15 + 16, Z_DEFAULT_STRATEGY, &cn);
    CHECK(inflate_data(c, cn / 2, INFLATE_GZIP, 64L << 20, &o, &on) == INFLATE_PARTIAL);
    CHECK(o && on > 1000 && on < n && memcmp(o, text, (size_t)on) == 0);
    free(o);
    /* bad CRC in the trailer */
    c[cn - 6] ^= 0x55;
    CHECK(inflate_data(c, cn, INFLATE_GZIP, 64L << 20, &o, &on) == INFLATE_PARTIAL);
    free(o);
    c[cn - 6] ^= 0x55;
    /* too big for max_out */
    CHECK(inflate_data(c, cn, INFLATE_GZIP, 1000, &o, &on) == INFLATE_NOMEM && o == NULL);
    /* gzip header with a file name */
    {
        unsigned char g[64] = { 0x1f, 0x8b, 8, 8, 0, 0, 0, 0, 0, 3, 'a', '.', 'h', 't', 'm', 0 };
        long hn;
        unsigned char *raw = pack((const unsigned char *)"<p>hello", 8, 9, -15, Z_DEFAULT_STRATEGY, &hn);
        unsigned long crc = crc32(0, (const unsigned char *)"<p>hello", 8);
        memcpy(g + 16, raw, (size_t)hn);
        g[16 + hn] = (unsigned char)crc; g[17 + hn] = (unsigned char)(crc >> 8);
        g[18 + hn] = (unsigned char)(crc >> 16); g[19 + hn] = (unsigned char)(crc >> 24);
        g[20 + hn] = 8; g[21 + hn] = g[22 + hn] = g[23 + hn] = 0;
        CHECK(inflate_data(g, 24 + hn, INFLATE_GZIP, 1 << 20, &o, &on) == INFLATE_OK && on == 8 &&
              strcmp(o, "<p>hello") == 0);
        free(o);
        free(raw);
    }
    free(c);
    /* not compressed at all */
    CHECK(inflate_data((const unsigned char *)"<html>plain</html>", 18, INFLATE_GZIP, 1 << 20, &o, &on) ==
          INFLATE_BAD && o == NULL);
    /* random bytes may even be valid raw deflate: only mustn't crash (ASan) */
    inflate_data(rnd, 5000, INFLATE_ZLIB, 1 << 20, &o, &on);
    free(o);
    /* zlib with a bad Adler-32 */
    c = pack(text, 5000, 6, 15, Z_DEFAULT_STRATEGY, &cn);
    c[cn - 1] ^= 1;
    CHECK(inflate_data(c, cn, INFLATE_ZLIB, 1 << 20, &o, &on) == INFLATE_PARTIAL);
    free(o);
    free(c);

    CHECK(inflate_encoding("gzip") == INFLATE_GZIP);
    CHECK(inflate_encoding(" X-GZIP") == INFLATE_GZIP);
    CHECK(inflate_encoding("deflate") == INFLATE_ZLIB);
    CHECK(inflate_encoding("identity") == 0);
    CHECK(inflate_encoding("br") == 0);

    printf("inflate: %d checks, %d failed\n", checks, failures);
    free(text);
    free(rnd);
    free(rep);
    return failures ? 1 : 0;
}
