/* test_imgsize.c - picture sizes from their first bytes */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/imgsize.h"

static int checks, failed;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failed++;
        printf("FAIL: %s\n", what);
    }
}

/* the first n bytes of a test picture */
static long head(const char *name, unsigned char *buf, long n)
{
    char path[200];
    FILE *f;
    long got;
    snprintf(path, sizeof(path), "tests/pages/%s", name);
    if (!(f = fopen(path, "rb")))
        return 0;
    got = (long)fread(buf, 1, (size_t)n, f);
    fclose(f);
    return got;
}

static void file_is(const char *name, int ew, int eh)
{
    static unsigned char buf[IMGSIZE_PROBE];
    char what[120];
    int w = 0, h = 0;
    long n = head(name, buf, sizeof(buf));
    snprintf(what, sizeof(what), "%s is %dx%d (got %dx%d)", name, ew, eh, w, h);
    check(n > 0 && image_dims(buf, n, &w, &h) == 1 && w == ew && h == eh, what);
}

int main(void)
{
    unsigned char b[64];
    int w, h;

    file_is("map.gif", 240, 120);
    file_is("button.gif", 88, 31);
    file_is("swirl.jpg", 160, 100);
    file_is("plasma.png", 200, 120);

    /* a JPEG with a big APP1 (EXIF) block before the frame header */
    {
        static unsigned char j[3000];
        memset(j, 0, sizeof(j));
        j[0] = 0xFF; j[1] = 0xD8;
        j[2] = 0xFF; j[3] = 0xE1; j[4] = 0x0A; j[5] = 0x00;          /* 2560-byte segment */
        j[2 + 2 + 2560] = 0xFF; j[2 + 2 + 2560 + 1] = 0xC2;          /* progressive SOF */
        j[2 + 2 + 2560 + 2] = 0; j[2 + 2 + 2560 + 3] = 17;
        j[2 + 2 + 2560 + 4] = 8;
        j[2 + 2 + 2560 + 5] = 0x01; j[2 + 2 + 2560 + 6] = 0xE0;      /* height 480 */
        j[2 + 2 + 2560 + 7] = 0x02; j[2 + 2 + 2560 + 8] = 0x80;      /* width 640 */
        check(image_dims(j, sizeof(j), &w, &h) == 1 && w == 640 && h == 480, "JPEG past EXIF");
        check(image_dims(j, 2000, &w, &h) == 0, "JPEG frame header not in the bytes yet");
    }
    /* a BMP stored top-down (negative height) */
    memset(b, 0, sizeof(b));
    b[0] = 'B'; b[1] = 'M'; b[18] = 100; b[22] = 0xCE; b[23] = 0xFF; b[24] = 0xFF; b[25] = 0xFF;
    check(image_dims(b, 54, &w, &h) == 1 && w == 100 && h == 50, "BMP top-down");
    /* IFF ILBM */
    memset(b, 0, sizeof(b));
    memcpy(b, "FORM\0\0\0\x30ILBMBMHD\0\0\0\x14\x01\x40\x00\xC8", 24);
    check(image_dims(b, 40, &w, &h) == 1 && w == 320 && h == 200, "ILBM BMHD");
    /* not a picture, too short, absurd sizes */
    check(image_dims("<html><body>hello</body>", 24, &w, &h) == 0, "HTML is not a picture");
    check(image_dims("GIF8", 4, &w, &h) == 0, "too short");
    memset(b, 0, sizeof(b));
    memcpy(b, "GIF89a\0\0\0\0", 10);
    check(image_dims(b, 10, &w, &h) == 0, "zero size refused");
    {
        unsigned char k[12] = { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x01, 0, 0, 0, 0, 0, 0 };
        check(image_dims(k, sizeof(k), &w, &h) == 0, "broken JPEG segment length");
    }
    printf("imgsize: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
