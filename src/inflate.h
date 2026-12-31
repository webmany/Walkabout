#ifndef BB_INFLATE_H
#define BB_INFLATE_H

/* Undoing Content-Encoding: gzip (RFC 1952) and deflate (RFC 1950 zlib,
   or raw RFC 1951 data, which some servers send instead). */

#define INFLATE_OK        0
#define INFLATE_PARTIAL   1    /* the data stopped early: out has what there was */
#define INFLATE_BAD      -1    /* not compressed data, or damaged */
#define INFLATE_NOMEM    -2    /* out of memory, or bigger than max_out */

#define INFLATE_GZIP 1
#define INFLATE_ZLIB 2         /* zlib, or raw deflate if there is no zlib header */

/* Decompress in into a new buffer (*out, *outlen; NUL-terminated, free()
   it). max_out caps the size. *out is set (possibly to an empty buffer)
   for INFLATE_OK and INFLATE_PARTIAL, NULL otherwise. */
int inflate_data(const unsigned char *in, long inlen, int format, long max_out, char **out, long *outlen);

/* The INFLATE_ format for a Content-Encoding value, or 0 if it isn't one
   (identity, none, or unknown). */
int inflate_encoding(const char *content_encoding);

#endif
