/* gifanim.h - every frame of an animated GIF, composed */
#ifndef GIFANIM_H
#define GIFANIM_H

typedef struct {
    int w, h;
    int nframes;
    unsigned char **frames;     /* each w*h palette indexes, the whole picture as shown */
    unsigned short *delays;     /* how long each is shown, in 1/100 s */
    unsigned char pal[256 * 3]; /* the colours of every frame's palettes, merged */
    int ncolors;
    int transparent;            /* index of see-through pixels (255) */
} GifAnim;

/* Decode an animated GIF. Returns 0 with two or more frames; -1 for one
   frame, a broken file, more than 255 colours in all, or pictures bigger
   than max_pixels (frames stop being kept past that, total). */
int  gifanim_decode(const void *data, long len, long max_pixels, GifAnim *g);
void gifanim_free(GifAnim *g);

#endif
