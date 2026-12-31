#!/usr/bin/env python3
"""Generate src/charsets_data.h: character set tables and substitutes.

    python3 -I tools/gen_charsets.py

- For each single-byte character set Walkabout understands, the Unicode
  character of each byte 0x80..0xFF (taken from Python's codecs).
- The names pages use for them (WHATWG-style aliases).
- Substitutes for characters an ISO-8859-1 Amiga font can't show:
  accented letters lose their accents (from Unicode decompositions),
  Cyrillic and Greek are transliterated, punctuation and symbols get
  look-alikes ("..." for an ellipsis, "EUR" for the euro sign).
"""

import os
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'src', 'charsets_data.h')

# (codec, names pages use for it). ISO-8859-1 and ASCII mean Windows-1252,
# as in browsers; ISO-8859-9 means Windows-1254.
CHARSETS = [
    ('cp1252', ['windows-1252', 'cp1252', 'x-cp1252', 'iso-8859-1', 'iso8859-1', 'iso_8859-1', 'latin1',
                'l1', 'us-ascii', 'ascii', 'iso-ir-100', 'cp819', 'ibm819']),
    ('iso8859_2', ['iso-8859-2', 'iso8859-2', 'iso_8859-2', 'latin2', 'l2']),
    ('iso8859_3', ['iso-8859-3', 'iso8859-3', 'latin3', 'l3']),
    ('iso8859_4', ['iso-8859-4', 'iso8859-4', 'latin4', 'l4']),
    ('iso8859_5', ['iso-8859-5', 'iso8859-5', 'cyrillic']),
    ('iso8859_7', ['iso-8859-7', 'iso8859-7', 'greek', 'greek8']),
    ('cp1254', ['windows-1254', 'cp1254', 'iso-8859-9', 'iso8859-9', 'latin5', 'l5']),
    ('iso8859_10', ['iso-8859-10', 'iso8859-10', 'latin6', 'l6']),
    ('iso8859_13', ['iso-8859-13', 'iso8859-13']),
    ('iso8859_14', ['iso-8859-14', 'iso8859-14']),
    ('iso8859_15', ['iso-8859-15', 'iso8859-15', 'latin-9', 'latin9', 'l9']),
    ('iso8859_16', ['iso-8859-16', 'iso8859-16']),
    ('cp1250', ['windows-1250', 'cp1250', 'x-cp1250']),
    ('cp1251', ['windows-1251', 'cp1251', 'x-cp1251']),
    ('cp1253', ['windows-1253', 'cp1253']),
    ('cp1257', ['windows-1257', 'cp1257']),
    ('koi8_r', ['koi8-r', 'koi8', 'koi']),
    ('koi8_u', ['koi8-u', 'koi8-ru']),
    ('cp437', ['ibm437', 'cp437', '437']),
    ('cp850', ['ibm850', 'cp850', '850']),
    ('mac_roman', ['macintosh', 'mac', 'x-mac-roman', 'csmacintosh']),
]

CYRILLIC = {
    'А': 'A', 'Б': 'B', 'В': 'V', 'Г': 'G', 'Д': 'D', 'Е': 'E', 'Ё': 'Yo', 'Ж': 'Zh', 'З': 'Z',
    'И': 'I', 'Й': 'Y', 'К': 'K', 'Л': 'L', 'М': 'M', 'Н': 'N', 'О': 'O', 'П': 'P', 'Р': 'R',
    'С': 'S', 'Т': 'T', 'У': 'U', 'Ф': 'F', 'Х': 'Kh', 'Ц': 'Ts', 'Ч': 'Ch', 'Ш': 'Sh',
    'Щ': 'Shch', 'Ъ': '"', 'Ы': 'Y', 'Ь': "'", 'Э': 'E', 'Ю': 'Yu', 'Я': 'Ya',
    'Є': 'Ye', 'І': 'I', 'Ї': 'Yi', 'Ґ': 'G', 'Ў': 'U', 'Ђ': 'Dj', 'Ј': 'J', 'Љ': 'Lj',
    'Њ': 'Nj', 'Ћ': 'C', 'Џ': 'Dz', 'Ѓ': 'Gj', 'Ќ': 'Kj', 'Ѕ': 'Dz',
}
GREEK = {
    'Α': 'A', 'Β': 'V', 'Γ': 'G', 'Δ': 'D', 'Ε': 'E', 'Ζ': 'Z', 'Η': 'I', 'Θ': 'Th', 'Ι': 'I',
    'Κ': 'K', 'Λ': 'L', 'Μ': 'M', 'Ν': 'N', 'Ξ': 'X', 'Ο': 'O', 'Π': 'P', 'Ρ': 'R', 'Σ': 'S',
    'Τ': 'T', 'Υ': 'Y', 'Φ': 'F', 'Χ': 'Ch', 'Ψ': 'Ps', 'Ω': 'O',
}
SPECIAL = {
    # letters with no decomposition
    'ł': 'l', 'Ł': 'L', 'đ': 'd', 'Đ': 'D', 'ħ': 'h', 'Ħ': 'H', 'ı': 'i', 'ĸ': 'q', 'ŀ': 'l',
    'Ŀ': 'L', 'ŋ': 'ng', 'Ŋ': 'NG', 'œ': 'oe', 'Œ': 'OE', 'ſ': 's', 'ƒ': 'f', 'ŧ': 't', 'Ŧ': 'T',
    'ə': 'e', 'Ə': 'E', 'ǝ': 'e', 'ɛ': 'e', 'ɔ': 'o', 'ʻ': "'", 'ʼ': "'", 'ˆ': '^', '˜': '~',
    'ς': 's',
    # punctuation
    '\u2010': '-', '\u2011': '-', '\u2012': '-', '\u2013': '-', '\u2014': '--', '\u2015': '--',
    '\u2018': "'", '\u2019': "'", '\u201a': ',', '\u201b': "'", '\u201c': '"', '\u201d': '"',
    '\u201e': '"', '\u201f': '"', '\u2020': '+', '\u2021': '+', '\u2022': '\xb7', '\u2023': '>',
    '\u2026': '...', '\u2030': '%o', '\u2032': "'", '\u2033': '"', '\u2039': '<', '\u203a': '>',
    '\u2044': '/', '\u20ac': 'EUR', '\u2122': '(TM)', '\u2116': 'No.', '\u2190': '<-',
    '\u2192': '->', '\u2191': '^', '\u2193': 'v', '\u2194': '<->', '\u21d2': '=>', '\u21d0': '<=',
    '\u2212': '-', '\u2215': '/', '\u2217': '*', '\u221a': 'V', '\u221e': 'oo', '\u2248': '~',
    '\u2260': '!=', '\u2264': '<=', '\u2265': '>=', '\u2261': '=', '\u2219': '\xb7',
    '\u25cf': '*', '\u25cb': 'o', '\u25a0': '#', '\u25a1': '[]', '\u25b6': '>', '\u25c0': '<',
    '\u2713': 'v', '\u2714': 'v', '\u2717': 'x', '\u2718': 'x', '\u2605': '*', '\u2606': '*',
    '\u2665': '<3', '\u00a0': '\xa0',
    '\u200b': '', '\u200c': '', '\u200d': '', '\u2060': '', '\ufeff': '', '\u00ad': '\xad',
}
# box drawing (text art on gopher and BBS pages)
for cp in range(0x2500, 0x2580):
    n = unicodedata.name(chr(cp), '')
    if 'HORIZONTAL' in n and 'VERTICAL' not in n:
        SPECIAL[chr(cp)] = '-' if 'DOUBLE' not in n else '='
    elif 'VERTICAL' in n and 'HORIZONTAL' not in n:
        SPECIAL[chr(cp)] = '|'
    elif n:
        SPECIAL[chr(cp)] = '+'
for cp in range(0x2580, 0x25a0):                   # blocks and shades
    SPECIAL[chr(cp)] = '#'
for cp in list(range(0x2000, 0x200b)) + [0x202f, 0x205f, 0x3000]:
    SPECIAL[chr(cp)] = ' '


def latin1_ok(s):
    return all(ord(c) < 0x100 and not (0x80 <= ord(c) < 0xa0) for c in s)


def substitute(ch):
    """What to show for ch, or None to show '?'."""
    if ch in SPECIAL:
        return SPECIAL[ch]
    up = ch.upper()
    for table in (CYRILLIC, GREEK):
        base = unicodedata.normalize('NFD', ch)[0]
        bu = base.upper()
        if bu in table:
            t = table[bu]
            return t if base == bu else t.lower()
    d = unicodedata.normalize('NFKD', ch)
    kept = ''.join(c for c in d if not unicodedata.combining(c))
    if kept and kept != ch:
        # recompose what Latin-1 has (a + ring -> a-ring), else drop accents
        r = unicodedata.normalize('NFC', kept)
        if latin1_ok(r):
            return r
        parts = [substitute(c) if not latin1_ok(c) else c for c in r]
        if all(p is not None for p in parts):
            return ''.join(parts)
    return None


def main():
    tables = []
    wanted = set()
    for codec, names in CHARSETS:
        row = []
        for b in range(0x80, 0x100):
            try:
                c = bytes([b]).decode(codec)
                row.append(ord(c))
                wanted.add(ord(c))
            except UnicodeDecodeError:
                row.append(0xFFFD)
        tables.append((codec, names, row))

    ranges = [(0x100, 0x250), (0x2b0, 0x300), (0x370, 0x400), (0x400, 0x530), (0x1e00, 0x1f00),
              (0x2000, 0x2200), (0x2200, 0x2300), (0x2500, 0x2600), (0x2600, 0x2720), (0xfb00, 0xfb07),
              (0xff01, 0xff5f), (0x3000, 0x3001), (0xfeff, 0xff00)]
    for a, b in ranges:
        wanted.update(range(a, b))
    subs = []
    for cp in sorted(wanted):
        if cp < 0x100 and not (0x80 <= cp < 0xa0):
            continue                                 # Latin-1 shows it
        if cp == 0xFFFD:
            continue
        s = substitute(chr(cp))
        if s is None or not latin1_ok(s) or len(s) > 4:
            continue
        subs.append((cp, s))

    with open(OUT, 'w', encoding='latin-1') as f:
        f.write('/* Generated by tools/gen_charsets.py: do not edit. */\n\n')
        f.write('#define TEXT_NCHARSETS %d\n\n' % len(tables))
        f.write('static const unsigned short charset_high[TEXT_NCHARSETS][128] = {\n')
        for codec, names, row in tables:
            f.write('    /* %s */ {\n' % codec)
            for i in range(0, 128, 8):
                f.write('        ' + ', '.join('0x%04X' % v for v in row[i:i + 8]) + ',\n')
            f.write('    },\n')
        f.write('};\n\n')
        f.write('static const struct { const char *name; unsigned char set; } charset_names[] = {\n')
        for i, (codec, names, row) in enumerate(tables):
            for n in names:
                f.write('    { "%s", %d },\n' % (n, i + 1))
        f.write('};\n\n')
        f.write('/* Code points (sorted) and what to show for each. */\n')
        f.write('#define TEXT_NSUBS %d\n' % len(subs))
        f.write('static const unsigned short sub_cp[TEXT_NSUBS] = {\n')
        for i in range(0, len(subs), 10):
            f.write('    ' + ', '.join('0x%04X' % cp for cp, s in subs[i:i + 10]) + ',\n')
        f.write('};\n')
        f.write('static const char sub_text[TEXT_NSUBS][5] = {\n')
        for i in range(0, len(subs), 8):
            def lit(s):
                return '"' + ''.join(('\\%03o' % ord(c)) if (ord(c) < 32 or ord(c) > 126 or c in '"\\?')
                                     else c for c in s) + '"'
            f.write('    ' + ', '.join(lit(s) for cp, s in subs[i:i + 8]) + ',\n')
        f.write('};\n')
    print('%s: %d character sets, %d substitutes' % (OUT, len(tables), len(subs)))


if __name__ == '__main__':
    main()
