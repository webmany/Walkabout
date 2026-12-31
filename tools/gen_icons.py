#!/usr/bin/env python3
"""Generate BoingBrowse's toolbar icons (src/icons_data.h).

The icons are drawn here from simple shapes (original artwork, in the
spirit of mid-90s browser toolbars), outlined in black automatically, and
written out as rows of colour letters:

    .  transparent      k  black        w  white       g  grey
    b  blue             d  dark blue    r  red         y  yellow
    G  green            o  brown        c  light blue

    gen_icons.py [--preview out.png]
"""

import math
import os
import sys

W, H = 22, 18
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "src", "icons_data.h")

PALETTE = {
    "k": (0, 0, 0), "w": (255, 255, 255), "g": (136, 136, 136), "b": (51, 102, 238),
    "d": (17, 34, 136), "r": (221, 34, 34), "y": (255, 221, 0), "G": (34, 170, 68),
    "o": (136, 85, 34), "c": (153, 204, 255),
}


class Canvas:
    def __init__(self):
        self.px = [["." for _ in range(W)] for _ in range(H)]

    def set(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = c

    def rect(self, x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, c)

    def poly(self, pts, c):
        """Fill a polygon (pixel centres inside)."""
        for y in range(H):
            for x in range(W):
                if inside(pts, x + 0.5, y + 0.5):
                    self.set(x, y, c)

    def disc(self, cx, cy, r, c, r_in=0.0, gap=None):
        """Filled disc or ring; gap=(start_deg, end_deg) leaves an opening."""
        for y in range(H):
            for x in range(W):
                dx, dy = x + 0.5 - cx, y + 0.5 - cy
                d = math.hypot(dx, dy)
                if r_in <= d <= r:
                    if gap:
                        a = math.degrees(math.atan2(-dy, dx)) % 360
                        if gap[0] <= a <= gap[1]:
                            continue
                    self.set(x, y, c)

    def outline(self):
        """Black outline around everything drawn (4-neighbour)."""
        add = []
        for y in range(H):
            for x in range(W):
                if self.px[y][x] != ".":
                    continue
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < W and 0 <= ny < H and self.px[ny][nx] not in ".k":
                        add.append((x, y))
                        break
        for x, y in add:
            self.px[y][x] = "k"

    def mirror(self):
        m = Canvas()
        m.px = [list(reversed(row)) for row in self.px]
        return m

    def rows(self):
        return ["".join(r) for r in self.px]


def inside(pts, x, y):
    n, c = len(pts), False
    for i in range(n):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % n]
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            c = not c
    return c


def arrow_left():
    c = Canvas()
    c.poly([(1, 9), (9, 1), (9, 5.5), (19, 5.5), (19, 12.5), (9, 12.5), (9, 17)], "b")
    c.poly([(3, 9), (9, 3), (9, 6.5), (18, 6.5), (18, 7.5), (8, 7.5), (8, 4.5)], "c")  # highlight
    c.outline()
    return c


def home():
    c = Canvas()
    c.rect(5, 9, 16, 16, "w")
    c.rect(14, 2, 15, 6, "o")              # chimney (behind the roof)
    c.poly([(1, 10), (11, 1), (21, 10)], "r")
    c.rect(7, 11, 9, 13, "c")              # window
    c.rect(12, 11, 14, 16, "o")            # door
    c.outline()
    return c


def reload():
    c = Canvas()
    c.disc(10.5, 9.5, 7.5, "G", r_in=4.5, gap=(5, 85))
    # arrow head at the top end of the arc, pointing clockwise (right)
    c.poly([(11, 0), (11, 7.5), (16.5, 3.75)], "G")
    c.outline()
    return c


def images():
    c = Canvas()
    c.rect(2, 2, 19, 15, "c")
    c.disc(15, 6, 2.2, "y")                             # sun
    c.poly([(2, 15), (8, 7), (13, 15)], "G")            # hills
    c.poly([(9, 15), (14, 10), (20, 15)], "G")
    c.outline()
    return c


def folder():
    c = Canvas()
    c.rect(2, 4, 8, 6, "y")                             # tab
    c.rect(2, 6, 18, 16, "y")
    c.poly([(5, 9), (21, 9), (18, 16.5), (2, 16.5)], "o")   # open flap
    c.poly([(5.5, 10), (20, 10), (17.5, 15.5), (3, 15.5)], "y")
    c.outline()
    return c


def printer():
    c = Canvas()
    c.rect(6, 1, 15, 7, "w")                            # paper in
    c.rect(2, 7, 19, 13, "g")                           # body
    c.rect(16, 9, 17, 10, "G")                          # light
    c.rect(5, 12, 16, 16, "w")                          # paper out
    c.rect(7, 14, 14, 14, "g")                          # printed line
    c.outline()
    return c


def find():
    c = Canvas()
    c.poly([(12.5, 11), (14.5, 9), (21, 15.5), (19, 17.5)], "o")   # handle
    c.disc(8.5, 7.5, 6.5, "d", r_in=4.5)
    c.disc(8.5, 7.5, 4.5, "c")
    c.rect(6, 4, 7, 5, "w")                             # glint
    c.outline()
    return c


def stop():
    c = Canvas()
    r, cx, cy = 8.3, 11, 9
    pts = [(cx + r * math.cos(math.radians(22.5 + 45 * i)),
            cy + r * math.sin(math.radians(22.5 + 45 * i))) for i in range(8)]
    c.poly(pts, "r")
    c.rect(6, 8, 16, 10, "w")
    c.outline()
    return c


ICONS = [
    ("BACK", arrow_left()),
    ("FORWARD", arrow_left().mirror()),
    ("HOME", home()),
    ("RELOAD", reload()),
    ("IMAGES", images()),
    ("OPEN", folder()),
    ("PRINT", printer()),
    ("FIND", find()),
    ("STOP", stop()),
]


def write_header():
    with open(OUT, "w") as f:
        f.write("/* Toolbar icons, generated by tools/gen_icons.py - do not edit. */\n\n")
        f.write(f"#define ICON_W {W}\n#define ICON_H {H}\n#define ICON_COUNT {len(ICONS)}\n\n")
        f.write("/* Colour letters: " + " ".join(PALETTE) + "; '.' is transparent. */\n")
        f.write("static const char icon_colours[] = \"" + "".join(PALETTE) + "\";\n")
        f.write("static const unsigned char icon_rgb[][3] = {\n")
        for k, (r, g, b) in PALETTE.items():
            f.write(f"    {{ 0x{r:02X}, 0x{g:02X}, 0x{b:02X} }},  /* {k} */\n")
        f.write("};\n\n")
        for i, (name, _) in enumerate(ICONS):
            f.write(f"#define ICON_{name} {i}\n")
        f.write("\nstatic const char *const icon_rows[ICON_COUNT][ICON_H] = {\n")
        for name, canvas in ICONS:
            f.write(f"    {{ /* {name} */\n")
            for row in canvas.rows():
                f.write(f'        "{row}",\n')
            f.write("    },\n")
        f.write("};\n")


def write_preview(path, scale=6):
    """PPM preview of all icons side by side (converted by the caller)."""
    gap = 4
    width = len(ICONS) * (W + gap) * scale
    height = H * scale
    img = [[(192, 192, 192)] * width for _ in range(height)]
    for n, (_, canvas) in enumerate(ICONS):
        for y, row in enumerate(canvas.rows()):
            for x, ch in enumerate(row):
                if ch == ".":
                    continue
                col = PALETTE[ch]
                for sy in range(scale):
                    for sx in range(scale):
                        img[y * scale + sy][(n * (W + gap) + x) * scale + sx] = col
    with open(path, "wb") as f:
        f.write(f"P6 {width} {height} 255\n".encode())
        for row in img:
            f.write(bytes(v for px in row for v in px))


if __name__ == "__main__":
    write_header()
    print("wrote", os.path.normpath(OUT))
    if "--preview" in sys.argv:
        out = sys.argv[sys.argv.index("--preview") + 1]
        write_preview(out)
        print("preview", out)
