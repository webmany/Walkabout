#ifndef BB_TEXT_H
#define BB_TEXT_H

/* Clean up fetched text in place so it can be drawn with an ISO-8859-1
   Amiga font:
     - CR and CRLF line endings become LF
     - control characters other than tab and newline become spaces
     - valid UTF-8 sequences are converted to Latin-1 ('?' if not representable)
     - stray bytes that are not valid UTF-8 are kept as Latin-1
   Returns the new length (never longer than len). The result is NUL-terminated,
   so buf must have room for len + 1 bytes. */
long text_normalize(char *buf, long len);

/* Latin-1 character for a Unicode code point ('?' or a look-alike if none). */
unsigned char text_latin1_for(unsigned long cp);

/* Unicode code point for a Windows-1252 byte in 0x80..0x9F (others unchanged). */
unsigned long text_cp1252(unsigned long c);

#endif
