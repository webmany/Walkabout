#include <stdlib.h>
#include <string.h>

#include "text.h"
#include "charsets_data.h"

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
    if (c >= 0x80 && c < 0xA0)
        return charset_high[0][c - 0x80];       /* the first table is Windows-1252 */
    return c;
}

int text_charset(const char *name)
{
    char n[32];
    int i = 0, k;
    while (*name == ' ' || *name == '"' || *name == '\'')
        name++;
    while (name[i] && name[i] != '"' && name[i] != '\'' && name[i] != ';' && name[i] != ' ' && i < 31) {
        n[i] = (name[i] >= 'A' && name[i] <= 'Z') ? (char)(name[i] + 32) : name[i];
        n[i] = n[i] == '_' && i > 2 && strncmp(n, "iso", 3) == 0 ? '-' : n[i];
        i++;
    }
    n[i] = '\0';
    if (!strcmp(n, "utf-8") || !strcmp(n, "utf8") || !strcmp(n, "unicode-1-1-utf-8"))
        return TEXT_UTF8;
    for (k = 0; k < (int)(sizeof(charset_names) / sizeof(charset_names[0])); k++)
        if (!strcmp(n, charset_names[k].name))
            return charset_names[k].set;
    return TEXT_AUTO;
}

const char *text_sub(unsigned long cp, char out[5])
{
    int lo = 0, hi = TEXT_NSUBS - 1;

    if (cp >= 0x80 && cp < 0xA0)
        cp = text_cp1252(cp);
    if (cp < 0x80 || (cp >= 0xA0 && cp < 0x100)) {
        out[0] = (char)cp;
        out[1] = '\0';
        return out;
    }
    /* accents and variation selectors written separately: dropped */
    if ((cp >= 0x300 && cp < 0x370) || (cp >= 0xFE00 && cp < 0xFE10) || (cp >= 0x1F3FB && cp < 0x1F400) ||
        (cp >= 0xE0000 && cp < 0xE0080)) {
        out[0] = '\0';
        return out;
    }
    if (cp <= 0xFFFF) {
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (sub_cp[mid] == cp) {
                memcpy(out, sub_text[mid], 5);
                return out;
            }
            if (sub_cp[mid] < cp)
                lo = mid + 1;
            else
                hi = mid - 1;
        }
    }
    out[0] = '?';
    out[1] = '\0';
    return out;
}

unsigned char text_latin1_for(unsigned long cp)
{
    char b[5];
    text_sub(cp, b);
    return b[0] ? (unsigned char)b[0] : ' ';
}

/* One pass of text_decode: counts when out is NULL. */
static long decode_pass(const unsigned char *s, long len, int cs, unsigned char *out)
{
    long in = 0, o = 0;
    char sub[5];

    if (cs != TEXT_AUTO && cs != TEXT_UTF8 && (cs < 1 || cs > TEXT_NCHARSETS))
        cs = TEXT_AUTO;
    if ((cs == TEXT_AUTO || cs == TEXT_UTF8) && len >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF)
        in = 3;                                     /* byte order mark */
    while (in < len) {
        unsigned char c = s[in];
        unsigned long cp;
        const char *t;

        if (c == '\r') {
            if (out)
                out[o] = '\n';
            o++;
            in++;
            if (in < len && s[in] == '\n')
                in++;
            continue;
        }
        if (c < 0x80) {
            if (out)
                out[o] = (c < 0x20 && c != '\n' && c != '\t') || c == 0x7F ? ' ' : c;
            o++;
            in++;
            continue;
        }
        if (cs == TEXT_AUTO || cs == TEXT_UTF8) {
            int n = utf8_seq(s + in, len - in, &cp);
            if (n) {
                in += n;
            } else {
                /* not UTF-8: Latin-1, with 0x80-0x9F read as Windows-1252 */
                cp = c;
                in++;
            }
        } else {
            cp = charset_high[cs - 1][c - 0x80];
            in++;
        }
        for (t = text_sub(cp, sub); *t; t++) {
            if (out)
                out[o] = (unsigned char)*t;
            o++;
        }
    }
    return o;
}

char *text_decode(const char *src, long len, int charset, long *outlen)
{
    long n = decode_pass((const unsigned char *)src, len, charset, NULL);
    char *out = malloc((size_t)n + 1);
    if (!out)
        return NULL;
    decode_pass((const unsigned char *)src, len, charset, (unsigned char *)out);
    out[n] = '\0';
    if (outlen)
        *outlen = n;
    return out;
}

static int ci_eq(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        char c = a[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != b[i])
            return 0;
    }
    return 1;
}

int text_meta_charset(const char *html, long len)
{
    const char *p = html, *end = html + (len > 4096 ? 4096 : len);

    for (; p + 5 < end; p++) {
        const char *gt, *q;
        if (*p != '<' || !ci_eq(p + 1, "meta", 4))
            continue;
        for (gt = p; gt < end && *gt != '>'; gt++)
            ;
        for (q = p + 5; q + 7 < gt; q++) {
            if (ci_eq(q, "charset", 7)) {
                const char *v = q + 7;
                char name[32];
                int i = 0;
                while (v < gt && (*v == ' ' || *v == '='))
                    v++;
                while (v < gt && (*v == '"' || *v == '\''))
                    v++;
                while (v < gt && i < 31 && *v != '"' && *v != '\'' && *v != ' ' && *v != ';' && *v != '/')
                    name[i++] = *v++;
                name[i] = '\0';
                return text_charset(name);
            }
        }
        p = gt;
    }
    return TEXT_AUTO;
}

int text_type_charset(const char *content_type)
{
    const char *p;
    for (p = content_type; *p; p++)
        if (ci_eq(p, "charset", 7)) {
            p += 7;
            while (*p == ' ' || *p == '=')
                p++;
            return text_charset(p);
        }
    return TEXT_AUTO;
}
