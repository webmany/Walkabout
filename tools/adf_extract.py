#!/usr/bin/env python3
"""Extract an Amiga ADF floppy image (OFS or FFS) into a host directory.

Writes .uaem sidecar files (the FS-UAE/Amiberry/WinUAE directory-drive
format) so Amiga protection bits, dates and comments survive.

    adf_extract.py disk.adf destdir [--merge]

Without --merge an existing file is an error; with it, files are overwritten
(used to merge several disks into one system folder).
"""

import os
import struct
import sys
import datetime

BSIZE = 512
ST_ROOT, ST_USERDIR, ST_FILE, ST_SOFTLINK = 1, 2, -3, 3
ST_LINKDIR, ST_LINKFILE = 4, -4
AMIGA_EPOCH = datetime.datetime(1978, 1, 1)

# Protection bits: h s p a are "set means set"; r w e d are inverted on disk.
FLAG_LETTERS = "hsparwed"


def long_at(block, off):
    return struct.unpack_from(">l", block, off)[0]


def ulong_at(block, off):
    return struct.unpack_from(">L", block, off)[0]


class Adf:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        if self.data[:3] != b"DOS":
            raise SystemExit(f"{path}: not an AmigaDOS disk")
        self.dostype = self.data[3]
        self.ffs = bool(self.dostype & 1)
        self.nblocks = len(self.data) // BSIZE
        self.root = self.nblocks // 2

    def block(self, n):
        if not 0 < n < self.nblocks:
            raise ValueError(f"bad block number {n}")
        return self.data[n * BSIZE:(n + 1) * BSIZE]

    @staticmethod
    def name(block, off=BSIZE - 80, maxlen=30):
        n = min(block[off], maxlen)
        return block[off + 1:off + 1 + n].decode("latin-1")

    def volume_name(self):
        return self.name(self.block(self.root))

    def entries(self, dirblock):
        """Yield header blocks of a directory's entries."""
        b = self.block(dirblock)
        seen = set()
        for i in range(72):
            n = ulong_at(b, 24 + i * 4)
            while n and n not in seen:
                seen.add(n)
                hb = self.block(n)
                yield n, hb
                n = ulong_at(hb, BSIZE - 16)

    def file_data(self, hb):
        size = ulong_at(hb, BSIZE - 188)
        out = bytearray()
        blocks = []
        cur = hb
        while True:
            count = ulong_at(cur, 8)
            # Pointers are stored from the end of the table backwards.
            for i in range(count):
                blocks.append(ulong_at(cur, 24 + (71 - i) * 4))
            ext = ulong_at(cur, BSIZE - 8)
            if not ext:
                break
            cur = self.block(ext)
        for n in blocks:
            db = self.block(n)
            out += db if self.ffs else db[24:24 + ulong_at(db, 12)]
        return bytes(out[:size])


def uaem_line(hb):
    prot = ulong_at(hb, BSIZE - 192)
    flags = ""
    for i, letter in enumerate(FLAG_LETTERS):
        bit = 7 - i
        is_set = bool(prot & (1 << bit))
        if letter in "rwed":
            is_set = not is_set
        flags += letter if is_set else "-"
    days, mins, ticks = (ulong_at(hb, BSIZE - 92 + 4 * k) for k in range(3))
    when = AMIGA_EPOCH + datetime.timedelta(days=days, minutes=mins, seconds=ticks / 50)
    comment = Adf.name(hb, BSIZE - 184, 79)
    stamp = when.strftime("%Y-%m-%d %H:%M:%S") + f".{when.microsecond // 10000:02d}"
    return f"{flags} {stamp} {comment}\n", when


def host_name(amiga_name):
    # Same escaping WinUAE's Unix port uses for characters a host can't hold.
    out = ""
    for ch in amiga_name:
        if ch in "%\\" or ord(ch) < 32:
            out += "%%%02x" % ord(ch)
        else:
            out += ch
    return out


def extract_dir(adf, dirblock, dest, merge, stats):
    os.makedirs(dest, exist_ok=True)
    for n, hb in adf.entries(dirblock):
        st = long_at(hb, BSIZE - 4)
        name = host_name(adf.name(hb))
        path = os.path.join(dest, name)
        meta, when = uaem_line(hb)
        if st == ST_USERDIR:
            extract_dir(adf, n, path, merge, stats)
            stats["dirs"] += 1
        elif st == ST_FILE:
            if os.path.exists(path) and not merge:
                raise SystemExit(f"{path} already exists (use --merge)")
            with open(path, "wb") as f:
                f.write(adf.file_data(hb))
            stats["files"] += 1
            stats["bytes"] += ulong_at(hb, BSIZE - 188)
        else:
            stats["skipped"].append(f"{path} (link type {st})")
            continue
        # Only write a sidecar when it says more than the default.
        if not meta.startswith("----rwed") or meta.split(" ", 3)[3].strip():
            with open(path + ".uaem", "w", encoding="latin-1") as f:
                f.write(meta)
        ts = when.timestamp()
        os.utime(path, (ts, ts))


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    merge = "--merge" in argv
    if len(args) != 2:
        print(__doc__)
        return 2
    adf = Adf(args[0])
    stats = {"files": 0, "dirs": 0, "bytes": 0, "skipped": []}
    extract_dir(adf, adf.root, args[1], merge, stats)
    print(f"{os.path.basename(args[0])} ({adf.volume_name()}): "
          f"{stats['files']} files, {stats['dirs']} folders, {stats['bytes'] // 1024} KB")
    for s in stats["skipped"]:
        print("  skipped", s)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
