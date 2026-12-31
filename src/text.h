#ifndef BB_TEXT_H
#define BB_TEXT_H

/* Fetched text, in whatever character set, turned into what an ISO-8859-1
   Amiga font can draw. */

#define TEXT_AUTO 0      /* UTF-8 where valid, else Latin-1/Windows-1252 */
#define TEXT_UTF8 100    /* (decoded as TEXT_AUTO: stray bytes read as Latin-1) */
/* 1..TEXT_NCHARSETS: single-byte sets (Windows-125x, ISO-8859-x, KOI8,
   IBM 437/850, Mac Roman), from text_charset(). */

/* Character set for a name such as "utf-8" or "ISO-8859-2"; TEXT_AUTO if
   it isn't one Walkabout knows. Stops at a quote, ';' or space. */
int text_charset(const char *name);

/* charset= in a Content-Type value, or TEXT_AUTO. */
int text_type_charset(const char *content_type);

/* <meta charset=...> or <meta http-equiv=Content-Type content="...;
   charset=..."> near the start of a page, or TEXT_AUTO. */
int text_meta_charset(const char *html, long len);

/* Decode into a new NUL-terminated Latin-1 buffer (free() it):
     - CR and CRLF line endings become LF
     - control characters other than tab and newline become spaces
     - characters outside Latin-1 get readable substitutes: accents dropped
       (z for z-dot), Cyrillic and Greek spelled in Latin letters, "..."
       for an ellipsis, "EUR" for the euro sign, '-' '|' '+' for box lines;
       '?' when there is nothing better
   NULL if out of memory. */
char *text_decode(const char *src, long len, int charset, long *outlen);

/* What to show for a Unicode code point: up to 4 Latin-1 characters
   (possibly none, for joiners and separate accents). Returns out. */
const char *text_sub(unsigned long cp, char out[5]);

/* First character of text_sub ("." for an ellipsis), for one-byte places. */
unsigned char text_latin1_for(unsigned long cp);

/* Unicode code point for a Windows-1252 byte in 0x80..0x9F (others unchanged). */
unsigned long text_cp1252(unsigned long c);

#endif
