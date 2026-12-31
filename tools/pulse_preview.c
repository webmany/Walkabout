/* Host preview of the pulser: writes build/pulse.ppm with every frame,
   enlarged, side by side.  make pulse-preview */
#include <stdio.h>
#include <stdlib.h>
#include "pulse_art.h"
int main(int argc, char **argv)
{
    int size = argc > 1 ? atoi(argv[1]) : 40, n = argc > 2 ? atoi(argv[2]) : 16, zoom = 6;
    int W = size * zoom * n + (n - 1) * 4, H = size * zoom, f, x, y;
    unsigned char *buf = malloc((size_t)size * size);
    FILE *o = fopen("build/pulse.ppm", "wb");
    unsigned char *img = calloc((size_t)W * H, 3);
    for (f = 0; f < n; f++) {
        pulse_render(size, f, n, buf);
        for (y = 0; y < H; y++)
            for (x = 0; x < size * zoom; x++) {
                unsigned long c = pulse_palette[buf[(y / zoom) * size + x / zoom]];
                unsigned char *d = img + ((size_t)y * W + f * (size * zoom + 4) + x) * 3;
                d[0] = c >> 16; d[1] = c >> 8; d[2] = c;
            }
    }
    fprintf(o, "P6 %d %d 255\n", W, H);
    fwrite(img, 3, (size_t)W * H, o);
    fclose(o);
    return 0;
}
