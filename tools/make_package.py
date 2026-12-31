#!/usr/bin/env python3
"""Build the Walkabout package: build/Walkabout-<version>.lha

    python3 -I tools/make_package.py      (run by "make package")

The archive holds a Walkabout drawer (with its icon) containing:

    Walkabout            the 68040/060 build (also right for PiStorm/Emu68)
    Walkabout.020        the 68020/030 build
    Walkabout.info       the program's icon
    ReadMe, ReadMe.info  what it needs and how to install it (MultiView)
    Install Walkabout    an Installer script, with its icon

Icons are drawn here (original artwork, Workbench's four colours) and
written as classic .info files. The archive uses LhA's "stored" method
(-lh0-) with level 2 headers, which every LhA/LZX unpacker reads.
Nothing from AmigaOS itself goes into the package.
"""

import os
import re
import struct
import sys
import time

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.realpath(os.path.join(HERE, '..'))
BUILD = os.path.join(TOP, 'build')

GREY, BLACK, WHITE, BLUE = 0, 1, 2, 3          # Workbench's pens

# ---------------------------------------------------------------- icons


def canvas(w, h):
    im = Image.new('P', (w, h), GREY)
    im.putpalette([170, 170, 170, 0, 0, 0, 255, 255, 255, 102, 136, 187] + [0] * 756)
    return im, ImageDraw.Draw(im)


def walkabout_art(w=54, h=34):
    """A night sky with meteors and a big W: the pulser's idea, as an icon."""
    im, d = canvas(w, h)
    d.rounded_rectangle([0, 0, w - 1, h - 1], radius=5, fill=BLUE, outline=BLACK)
    # stars: single dots, and a few small crosses
    for x, y in ((6, 4), (21, 3), (40, 13), (49, 28), (5, 25), (33, 6), (24, 30), (47, 4)):
        d.point((x, y), fill=WHITE)
    for x, y in ((14, 5), (51, 22)):
        d.point([(x, y), (x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)], fill=WHITE)
    # shooting stars: straight streaks, solid near the head and broken
    # towards the tail, all falling the same way
    for hx, hy, n in ((50, 3, 12), (36, 2, 8)):
        for i in range(n):
            if i < n * 2 // 3 or i % 2 == 0:
                d.point((hx - i, hy + i // 2), fill=WHITE)
        d.point([(hx + 1, hy), (hx, hy - 1), (hx + 1, hy - 1)], fill=WHITE)
    # the W, white with a black edge
    pts = [(9, 10), (17, 29), (27, 15), (37, 29), (45, 10)]
    for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1), (1, 1)):
        d.line([(x + dx, y + dy) for x, y in pts], fill=BLACK, width=4)
    d.line(pts, fill=WHITE, width=3)
    return im


def drawer_art(w=50, h=30):
    im, d = canvas(w, h)
    # the top, in perspective, then the front with a handle and a small W
    d.polygon([(4, 7), (10, 1), (w - 1, 1), (w - 7, 7)], fill=WHITE, outline=BLACK)
    d.polygon([(w - 7, 7), (w - 1, 1), (w - 1, h - 7), (w - 7, h - 1)], fill=GREY, outline=BLACK)
    d.rectangle([4, 7, w - 7, h - 1], fill=GREY, outline=BLACK)
    d.rectangle([5, 8, w - 8, 9], fill=WHITE)
    d.rectangle([17, 13, 31, 17], fill=BLUE, outline=BLACK)
    d.line([(9, 21), (12, 26), (15, 22), (18, 26), (21, 21)], fill=BLACK, width=1)
    return im


def page_art(kind, w=34, h=36):
    im, d = canvas(w, h)
    f = 8                                          # folded corner
    d.polygon([(2, 0), (w - 1 - f, 0), (w - 1, f), (w - 1, h - 1), (2, h - 1)], fill=WHITE, outline=BLACK)
    d.polygon([(w - 1 - f, 0), (w - 1 - f, f), (w - 1, f)], fill=GREY, outline=BLACK)
    if kind == 'text':
        for y in range(8, h - 4, 4):
            d.line([(6, y), (w - 6 - (7 if y % 12 == 0 else 0), y)], fill=BLACK)
    else:                                          # install: an arrow into a box
        d.rectangle([7, 24, w - 7, h - 5], fill=BLUE, outline=BLACK)
        d.polygon([(13, 6), (21, 6), (21, 15), (25, 15), (17, 23), (9, 15), (13, 15)],
                  fill=BLUE, outline=BLACK)
    return im


def planes(im, depth=2):
    w, h = im.size
    row = (w + 15) // 16 * 2
    px = im.load()
    out = bytearray()
    for p in range(depth):
        for y in range(h):
            line = bytearray(row)
            for x in range(w):
                if (px[x, y] >> p) & 1:
                    line[x >> 3] |= 0x80 >> (x & 7)
            out += line
    return bytes(out)


WBDISK, WBDRAWER, WBTOOL, WBPROJECT = 1, 2, 3, 4
NO_POS = 0x80000000


def info_file(im, kind, default_tool=None, tooltypes=(), stack=0, drawer_box=None):
    """A classic (OS 2.x style) .info: DiskObject, DrawerData, Image, strings."""
    w, h = im.size
    has_dd = kind in (WBDISK, WBDRAWER)
    gadget = struct.pack('>IhhhhHHHIIIIIHI',
                         0, 0, 0, w, h + 1,
                         0x0004,                  # GFLG_GADGIMAGE, complemented when selected
                         0x0003,                  # RELVERIFY | GADGIMMEDIATE
                         0x0001,                  # BOOLGADGET
                         1, 0, 0, 0, 0, 0,
                         1)                       # UserData: OS 2.x icon
    out = struct.pack('>HH', 0xE310, 1) + gadget
    out += struct.pack('>BBIIIIIIi', kind, 0,
                       1 if default_tool else 0, 1 if tooltypes else 0,
                       NO_POS, NO_POS, 1 if has_dd else 0, 0, stack)
    if has_dd:
        x, y, ww, hh = drawer_box or (50, 30, 400, 150)
        out += struct.pack('>hhhhBBIIIIIIIhhHHH', x, y, ww, hh, 255, 255,
                           0, 0, 0, 0, 0, 0, 0, 90, 40, 0xFFFF, 0xFFFF, 1)
        out += struct.pack('>ii', 0, 0)
    out += struct.pack('>hhhhhIBBI', 0, 0, w, h, 2, 1, 3, 0, 0)
    out += planes(im)

    def string(s):
        b = s.encode('latin-1') + b'\0'
        return struct.pack('>I', len(b)) + b

    if default_tool:
        out += string(default_tool)
    if tooltypes:
        out += struct.pack('>I', (len(tooltypes) + 1) * 4)
        for t in tooltypes:
            out += string(t)
    if has_dd:
        out += struct.pack('>IH', 0, 0)           # DrawerData2: show icons, default view
    return out

# ---------------------------------------------------------------- LhA


def crc16(data, crc=0):
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def lha_entry(path, data, mtime, is_dir=False):
    """One level 2 header (and the data, stored)."""
    parts = path.split('/')
    name = b'' if is_dir else parts[-1].encode('latin-1')
    dirs = parts if is_dir else parts[:-1]
    ext = b''

    def ext_hdr(t, payload):
        return bytes([t]) + payload

    exts = [ext_hdr(0x00, b'\0\0')]               # header CRC, filled in below
    if name:
        exts.append(ext_hdr(0x01, name))
    if dirs:
        exts.append(ext_hdr(0x02, b'\xff'.join(d.encode('latin-1') for d in dirs) + b'\xff'))
    # each extended header is followed by the size of the next one
    sizes = [len(e) + 2 for e in exts]
    for i, e in enumerate(exts):
        ext += e + struct.pack('<H', sizes[i + 1] if i + 1 < len(exts) else 0)
    method = b'-lhd-' if is_dir else b'-lh0-'
    body = b'' if is_dir else data
    base = struct.pack('<5sIIIBBHBH', method, len(body), len(body), int(mtime), 0x20, 2,
                       crc16(body), ord('A'), sizes[0])
    total = 2 + len(base) + len(ext)
    hdr = bytearray(struct.pack('<H', total) + base + ext)
    if total % 256 == 0:                          # a size ending in 00 is padded
        hdr += b'\0'
        hdr[0:2] = struct.pack('<H', total + 1)
    c = crc16(bytes(hdr))
    at = 2 + len(base) + 1                        # the CRC inside extended header 0
    hdr[at:at + 2] = struct.pack('<H', c)
    return bytes(hdr) + body


def write_lha(out_path, files):
    now = time.time()
    with open(out_path, 'wb') as f:
        for path, data in files:
            f.write(lha_entry(path, data, now, is_dir=data is None))
        f.write(b'\0')

# ---------------------------------------------------------------- texts


def version():
    src = open(os.path.join(TOP, 'src', 'main.c'), encoding='latin-1').read()
    return re.search(r'#define VERSION_STR "([^"]+)"', src).group(1)


INSTALL_SCRIPT = r'''; Installer script for Walkabout %(v)s
; Copies Walkabout into a drawer you choose. Settings (ENVARC:), bookmarks
; and cookies already there are left alone.

(set @app-name "Walkabout")
(set #src (expandpath (pathonly @icon)))
(set #cpu (database "cpu"))

(if (or (= #cpu "68000") (= #cpu "68010"))
    (abort "Walkabout needs a 68020 or better (or a PiStorm).\n\nThis Amiga has a " #cpu "."))

(set #prog (if (or (= #cpu "68020") (= #cpu "68030")) "Walkabout.020" "Walkabout"))

(welcome "Welcome to the Walkabout %(v)s installer.")

(set #where
    (askdir
        (prompt "Where should Walkabout go?\n\nA drawer called Walkabout will be made (or updated) there.")
        (help @askdir-help)
        (default @default-dest)))
(set #dest (tackon #where "Walkabout"))

(if (= (expandpath #dest) #src)
    (abort "That is the drawer the installer is running from.\n\nUnpack the archive somewhere else, such as RAM:, and install from there."))

(set @default-dest #dest)
(if (<> (exists #dest) 2)
    (makedir #dest (prompt "Making the drawer " #dest) (help @makedir-help)))

(copyfiles
    (prompt "Copying Walkabout (the " (if (= #prog "Walkabout") "68040/060" "68020/030") " version)")
    (help @copyfiles-help)
    (source (tackon #src #prog))
    (dest #dest)
    (newname "Walkabout"))
(copyfiles (source (tackon #src "Walkabout.info")) (dest #dest))
(copyfiles (source (tackon #src "ReadMe")) (dest #dest) (infos))
(if (= (exists (tackon #where "Walkabout.info")) 0)
    (copyfiles (source (tackon (pathonly #src) "Walkabout.info")) (dest #where)))

(exit "Walkabout is installed in " #dest ".\n\nIt needs a TCP/IP stack, such as Roadshow, to be running." (quiet))
'''

README = '''Walkabout %(v)s
=============

A web browser for AmigaOS 3.2, in the style of the mid-90s browsers.
This is an early test version.

What it needs
-------------
- AmigaOS 3.2 (it uses the ReAction gadgets and datatypes that come
  with it).
- A 68020 or better. The 68040/060 version is also the one for a
  PiStorm with Emu68; the installer picks the right one.
- A TCP/IP stack with bsdsocket.library, such as Roadshow, running.
- For secure (https://) pages: AmiSSL 6, free on Aminet. Without it,
  a secure proxy (Options > Network Preferences) can fetch them.
- Memory: a few MB of Fast RAM; more for big pages and pictures.

Installing
----------
1. Unpack the archive somewhere other than where you want Walkabout,
   for example into RAM: (LhA x Walkabout-%(v)s.lha RAM:).
2. Open the Walkabout drawer and double-click "Install Walkabout".
3. Choose where the Walkabout drawer should go. Updating an older copy
   keeps its bookmarks, cookies and settings.

To install by hand, copy Walkabout (or Walkabout.020 renamed to
Walkabout, on a 68020/030) and Walkabout.info into a drawer.

What works
----------
Web pages over http:// with pictures (GIF, JPEG, PNG through datatypes),
secure https:// pages (with AmiSSL), compressed pages, many character
sets, tables, forms (with file uploads and logins), frames, style
sheets with floats and flexbox rows, animated GIFs, cookies, bookmarks,
a cache, history, printing, Find and Copy; downloads in their own
window while you browse, image maps, ftp://, gopher:// and mailto:
links; Helpers for other kinds of file; an ARexx port. Help > About and
Help > What's New in Walkabout itself say more.

Not yet
-------
- JavaScript.

Files
-----
Settings: ENV:Walkabout.prefs and ENVARC:Walkabout.prefs.
Next to the program: Bookmarks.html, Cookies.txt and the Cache drawer.
'''


def main():
    v = version()
    prog = os.path.join(TOP, 'Walkabout')
    prog020 = os.path.join(BUILD, 'Walkabout.020')
    for p in (prog, prog020):
        if not os.path.exists(p):
            sys.exit('%s is missing: run "make package"' % p)

    tool_icon = info_file(walkabout_art(), WBTOOL, stack=65536)
    drawer_icon = info_file(drawer_art(), WBDRAWER, drawer_box=(60, 40, 360, 140))
    readme_icon = info_file(page_art('text'), WBPROJECT, default_tool='SYS:Utilities/MultiView')
    install_icon = info_file(page_art('install'), WBPROJECT, default_tool='C:Installer',
                             tooltypes=('APPNAME=Walkabout', 'MINUSER=AVERAGE', 'DEFUSER=AVERAGE'))

    def text(s):
        return (s % {'v': v}).replace('\r', '').encode('latin-1')

    files = [
        ('Walkabout', None),
        ('Walkabout.info', drawer_icon),
        ('Walkabout/Walkabout', open(prog, 'rb').read()),
        ('Walkabout/Walkabout.020', open(prog020, 'rb').read()),
        ('Walkabout/Walkabout.info', tool_icon),
        ('Walkabout/ReadMe', text(README)),
        ('Walkabout/ReadMe.info', readme_icon),
        ('Walkabout/Install Walkabout', text(INSTALL_SCRIPT)),
        ('Walkabout/Install Walkabout.info', install_icon),
    ]

    # the same tree unpacked, for testing without LhA
    tree = os.path.join(BUILD, 'package')
    for path, data in files:
        full = os.path.join(tree, *path.split('/'))
        if data is None:
            os.makedirs(full, exist_ok=True)
        else:
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, 'wb') as f:
                f.write(data)

    out = os.path.join(BUILD, 'Walkabout-%s.lha' % v)
    write_lha(out, files)
    print('%s (%d KB)' % (out, (os.path.getsize(out) + 1023) // 1024))

    if '--preview' in sys.argv:
        arts = [walkabout_art(), drawer_art(), page_art('text'), page_art('install')]
        sheet = Image.new('RGB', (sum(a.size[0] for a in arts) * 4 + 40, 160), (170, 170, 170))
        x = 8
        for a in arts:
            big = a.convert('RGB').resize((a.size[0] * 4, a.size[1] * 4), Image.NEAREST)
            sheet.paste(big, (x, 8))
            x += big.size[0] + 8
        sheet.save(sys.argv[sys.argv.index('--preview') + 1])


if __name__ == '__main__':
    main()
