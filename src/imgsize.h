/* imgsize.h - a picture's width and height from its first bytes */
#ifndef IMGSIZE_H
#define IMGSIZE_H

/* GIF, PNG, JPEG, BMP and IFF ILBM. Returns 1 and sets *w and *h when the
   size is in the first len bytes, else 0. */
int image_dims(const void *data, long len, int *w, int *h);

/* How many bytes to ask for: enough for nearly every picture's size,
   including JPEGs with a big EXIF block before the frame header. */
#define IMGSIZE_PROBE 4096

#endif
