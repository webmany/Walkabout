#ifndef WA_PULSE_ART_H
#define WA_PULSE_ART_H

/* The Walkabout "pulser" artwork: a bold W in front of a night sky with
   meteors streaking past behind it. Pure C, no Amiga calls, so it can be
   previewed on the host (tools/pulse_preview.c). */

enum {
    PC_SKY0, PC_SKY1, PC_SKY2, PC_SKY3,      /* night sky, top to bottom */
    PC_STAR_DIM, PC_STAR,
    PC_MET_HEAD, PC_MET_HOT, PC_MET_WARM, PC_MET_COOL,
    PC_W_EDGE, PC_W_FILL, PC_W_LIGHT, PC_W_DARK,
    PC_FRAME,
    PC_COUNT
};

extern const unsigned long pulse_palette[PC_COUNT];   /* 0xRRGGBB */

/* Draw frame number frame (0 .. nframes-1) into out, size*size colour
   indexes (PC_). Frame 0 is the resting picture. */
void pulse_render(int size, int frame, int nframes, unsigned char *out);

#endif
