#include "text.h"

/* Length of a valid UTF-8 sequence starting at s (2..4), or 0 if invalid.
   Stores the decoded code point in *cp. */
static int utf8_seq(const unsigned char *s, long avail, unsigned long *cp)
{
    unsigned char c = s[0];
    int n, i;
    unsigned long v;

    if (c >= 0xC2 && c <= 0xDF)      { n = 2; v = c & 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; v = c & 0x0F; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; v = c & 0x07; }
    else return 0;

    if (avail < n)
        return 0;
    for (i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        v = (v << 6) | (s[i] & 0x3F);
    }
    /* Reject overlong forms and surrogates. */
    if ((n == 3 && v < 0x800) || (n == 4 && v < 0x10000) || (v >= 0xD800 && v <= 0xDFFF) || v > 0x10FFFF)
        return 0;
    *cp = v;
    return n;
}

/* Windows-1252 puts printable characters (smart quotes, dashes, euro) where
   Latin-1 has control codes. */
unsigned long text_cp1252(unsigned long c)
{
    static const unsigned short map[32] = {
        0x20AC, '?', 0x201A, 'f', 0x201E, 0x2026, '+', '+', '^', '%', 'S', '<', 0x152, '?', 'Z', '?',
        '?', 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, '~', 0x2122, 's', '>', 0x153, '?', 'z', 'Y'
    };
    if (c >= 0x80 && c < 0xA0)
        return map[c - 0x80];
    return c;
}

/* Latin-1 for a code point; a few common characters outside Latin-1 get a
   look-alike substitute. */
unsigned char text_latin1_for(unsigned long cp)
{
    if (cp < 0x80 || (cp >= 0xA0 && cp < 0x100))
        return (unsigned char)cp;
    switch (cp) {
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: return '\'';
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: return '"';
    case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2022: return 0xB7;           /* bullet -> middle dot */
    case 0x2026: return '.';            /* ellipsis (one dot; keeps length) */
    case 0x20AC: return 'E';            /* euro */
    case 0x2122: return 'T';
    case 0x152: return 'O';             /* OE ligature */
    case 0x153: return 'o';
    default: return '?';
    }
}

long text_normalize(char *buf, long len)
{
    unsigned char *s = (unsigned char *)buf;
    long in = 0, out = 0;

    while (in < len) {
        unsigned char c = s[in];

        if (c == '\r') {
            s[out++] = '\n';
            in++;
            if (in < len && s[in] == '\n')
                in++;
            continue;
        }
        if (c == '\n') {
            s[out++] = c;
            in++;
            continue;
        }
        if (c == '\t') {
            s[out++] = c;
            in++;
            continue;
        }
        if (c < 0x20 || c == 0x7F) {
            s[out++] = ' ';
            in++;
            continue;
        }
        if (c < 0x80) {
            s[out++] = c;
            in++;
            continue;
        }

        {
            unsigned long cp;
            int n = utf8_seq(s + in, len - in, &cp);
            if (n) {
                s[out++] = text_latin1_for(cp);
                in += n;
                continue;
            }
        }

        /* Not UTF-8: treat as Latin-1, reading 0x80-0x9F (C1 controls in
           Latin-1) as Windows-1252, which is what such pages mean. */
        s[out++] = (c < 0xA0) ? text_latin1_for(text_cp1252(c)) : c;
        in++;
    }
    s[out] = '\0';
    return out;
}
