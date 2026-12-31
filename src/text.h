#ifndef BB_TEXT_H
#define BB_TEXT_H

/* Clean up fetched text in place so it can be drawn with an ISO-8859-1
   Amiga font:
     - CR and CRLF line endings become LF
     - tabs and other control characters become spaces
     - valid UTF-8 sequences are converted to Latin-1 ('?' if not representable)
     - stray bytes that are not valid UTF-8 are kept as Latin-1
   Returns the new length (never longer than len). The result is NUL-terminated,
   so buf must have room for len + 1 bytes. */
long text_normalize(char *buf, long len);

#endif
