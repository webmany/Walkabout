#!/usr/bin/env python3
"""Build an AmigaOS 3.2.2 system folder for testing Walkabout in WinUAE.

    make_testsys.py --adf32 DIR --update322 DIR --dest DIR

--adf32      folder with the AmigaOS 3.2 ADFs (Workbench3.2.adf, ...)
--update322  the unpacked Update3.2.2 folder (has ADFs/ and ROMs/)
--dest       folder to create; it becomes the emulator's boot drive (DH0:)

The result is close to what the 3.2 installer plus the 3.2.2 update produce
on a hard drive, plus test conveniences: a Shell on the serial port (AUX:),
a 640x512 Workbench, and the 68040 support libraries.
You need your own AmigaOS 3.2 and 3.2.2 files; none are included here.
"""

import argparse
import gzip
import importlib.util
import glob
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("adf_extract", os.path.join(HERE, "adf_extract.py"))
adf_extract = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(adf_extract)


def ci_path(root, rel):
    """Resolve rel under root, matching existing names case-insensitively
    (AmigaDOS ignores case, Linux does not). Missing parts keep their case."""
    path = root
    for part in rel.replace("\\", "/").split("/"):
        if not part:
            continue
        match = None
        if os.path.isdir(path):
            low = part.lower()
            for name in os.listdir(path):
                if name.lower() == low:
                    match = name
                    break
        path = os.path.join(path, match or part)
    return path


def merge_tree(src, dest, skip=(), decompress=False):
    """Copy src into dest, merging folders case-insensitively. With
    decompress, NAME.Z files are unpacked to NAME. Returns files copied."""
    count = 0
    for dirpath, dirnames, filenames in os.walk(src):
        rel_dir = os.path.relpath(dirpath, src)
        dirnames[:] = [d for d in dirnames if os.path.normpath(os.path.join(rel_dir, d)) not in skip]
        for d in dirnames:                       # keep empty drawers too
            os.makedirs(ci_path(dest, os.path.join(rel_dir, d)), exist_ok=True)
        for fn in filenames:
            rel = os.path.normpath(os.path.join(rel_dir, fn))
            if rel in skip or fn.lower() == "disk.info" or fn.lower() == "disk.info.uaem":
                continue
            src_file = os.path.join(dirpath, fn)
            if decompress and fn.endswith(".Z"):
                target = ci_path(dest, rel[:-2])
                os.makedirs(os.path.dirname(target), exist_ok=True)
                unpack_z(src_file, target)
            elif decompress and fn.endswith(".Z.uaem"):
                target = ci_path(dest, rel[:-7]) + ".uaem"
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copy2(src_file, target)
            else:
                target = ci_path(dest, rel)
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copy2(src_file, target)
            count += 1
    return count


def unpack_z(src, dest):
    """Unpack a Unix 'compress' (.Z) file; gzip -d understands the format."""
    import subprocess
    with open(dest, "wb") as out:
        subprocess.run(["gzip", "-dc", src], stdout=out, check=True)
    st = os.stat(src)
    os.utime(dest, (st.st_atime, st.st_mtime))


def extract(adf, dest):
    a = adf_extract.Adf(adf)
    stats = {"files": 0, "dirs": 0, "bytes": 0, "skipped": []}
    adf_extract.extract_dir(a, a.root, dest, True, stats)
    print(f"  {os.path.basename(adf)}: {stats['files']} files")
    for s in stats["skipped"]:
        print("    skipped", s)


def screenmode_prefs(display_id, width, height, depth):
    """IFF PREF file for ENVARC:Sys/screenmode.prefs."""
    prhd = struct.pack(">BBL", 0, 0, 0)
    scrm = struct.pack(">4LLHHHH", 0, 0, 0, 0, display_id, width, height, depth, 1)  # SMF_AUTOSCROLL
    body = b"PREF" + b"PRHD" + struct.pack(">L", len(prhd)) + prhd \
                   + b"SCRM" + struct.pack(">L", len(scrm)) + scrm
    return b"FORM" + struct.pack(">L", len(body)) + body


USER_STARTUP = """\
; Walkabout test machine additions (written by make_testsys.py)
; WA: is the Walkabout repository, mounted by WinUAE as a drive.
FailAt 21
Path WA: ADD
; A Shell on the serial port, so the host can drive this machine over TCP
Run >NIL: NewShell AUX: FROM S:AUX-Startup
"""

AMISSL_STARTUP = """\
;BEGIN AmiSSL
Assign AmiSSL: "DEVS:AmiSSL"
If Exists AmiSSL:Libs
  Assign LIBS: AmiSSL:Libs ADD
EndIf
;END AmiSSL
"""

AUX_STARTUP = """\
; Startup for the serial-port Shell
Prompt "AUX %N> "
Echo "Walkabout test machine ready"
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--adf32", required=True)
    ap.add_argument("--update322", required=True)
    ap.add_argument("--dest", required=True)
    ap.add_argument("--force", action="store_true", help="replace an existing dest folder")
    ap.add_argument("--amissl", default=os.path.expanduser("~/Amiga/AmiSSL/os3/AmiSSL"),
                    help="unpacked AmiSSL-OS3 archive's AmiSSL drawer, installed if present (for https)")
    args = ap.parse_args()

    sys_dir = os.path.abspath(args.dest)
    if os.path.exists(sys_dir):
        if not args.force:
            sys.exit(f"{sys_dir} exists; pass --force to rebuild it")
        shutil.rmtree(sys_dir)
    work = sys_dir + ".work"
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)

    adf = lambda name: os.path.join(args.adf32, name)
    upd = lambda name: os.path.join(args.update322, "ADFs", name)

    print("Unpacking AmigaOS 3.2 disks")
    for name in ["Workbench3.2", "Extras3.2", "Classes3.2", "Fonts", "Locale",
                 "Storage3.2", "MMULibs", "Install3.2"]:
        extract(adf(name + ".adf"), os.path.join(work, name))
    print("Unpacking AmigaOS 3.2.2 update disks")
    extract(upd("Update3.2.2.adf"), os.path.join(work, "Update322"))
    extract(upd("Classes3.2.2.adf"), os.path.join(work, "Classes322"))

    print("Assembling System:")
    os.makedirs(sys_dir)
    merge_tree(os.path.join(work, "Workbench3.2"), sys_dir)
    for fn in ["Disk.info", "Disk.info.uaem"]:   # the boot drive's own icon
        src = os.path.join(work, "Workbench3.2", fn)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(sys_dir, fn))
    merge_tree(os.path.join(work, "Extras3.2"), sys_dir)
    merge_tree(os.path.join(work, "Classes3.2"), sys_dir)
    merge_tree(os.path.join(work, "Fonts"), ci_path(sys_dir, "Fonts"))
    locale_src = os.path.join(work, "Locale")
    inner = ci_path(locale_src, "Locale")
    merge_tree(inner if os.path.isdir(inner) else locale_src, ci_path(sys_dir, "Locale"))
    merge_tree(os.path.join(work, "Storage3.2"), ci_path(sys_dir, "Storage"))
    # Like the installer: Storage commands (LoadMonDrvs etc.) and libraries
    # go into C: and LIBS:, and the PAL monitors into DEVS:Monitors.
    merge_tree(ci_path(work, "Storage3.2/C"), ci_path(sys_dir, "C"))
    merge_tree(ci_path(work, "Storage3.2/LIBS"), ci_path(sys_dir, "Libs"))
    monitors = ci_path(sys_dir, "Devs/Monitors")
    os.makedirs(monitors, exist_ok=True)
    for mon in ["PAL", "DblPAL"]:
        for suffix in ["", ".info", ".uaem", ".info.uaem"]:
            src = ci_path(work, "Storage3.2/Monitors/" + mon + suffix)
            if os.path.isfile(src):
                shutil.copy2(src, os.path.join(monitors, mon + suffix))

    # Mount AUX: at boot (for the serial Shell).
    dosdrivers = ci_path(work, "Storage3.2/DOSDrivers")
    for fn in os.listdir(dosdrivers):
        if fn.upper().startswith("AUX"):
            os.makedirs(ci_path(sys_dir, "Devs/DOSDrivers"), exist_ok=True)
            shutil.copy2(os.path.join(dosdrivers, fn), ci_path(sys_dir, "Devs/DOSDrivers/" + fn))

    # 68040 support (FPU emulation of instructions the 040 lacks).
    for lib in ["68040.library", "680x0.library", "mmu.library"]:
        shutil.copy2(ci_path(work, "MMULibs/Libs/" + lib), ci_path(sys_dir, "Libs/" + lib))

    # The Installer itself, so the real installers can be run later if wanted.
    for rel in ["C/Installer", "Installer"]:
        src = ci_path(work, "Install3.2/" + rel)
        if os.path.isfile(src):
            shutil.copy2(src, ci_path(sys_dir, "C/Installer"))
            break

    print("Applying 3.2.2 update")
    n = merge_tree(os.path.join(work, "Update322"), sys_dir, decompress=True,
                   skip={"Patch", "Install", "Installer", "Update", "T"})
    n += merge_tree(os.path.join(work, "Classes322"), sys_dir, decompress=True)
    print(f"  {n} files updated")

    # Hard-drive Startup-Sequence (3.2.2 version if present).
    for cand in ["Update322/Update/Startup-HardDrive", "Install3.2/Update/Startup-HardDrive"]:
        src = ci_path(work, cand)
        if os.path.isfile(src):
            shutil.copy2(src, ci_path(sys_dir, "S/Startup-Sequence"))
            print(f"  Startup-Sequence from {cand}")
            break

    user_startup = USER_STARTUP

    # AmiSSL, laid out as its installer does: DEVS:AmiSSL with the master
    # library, the 68020-40 library and the root certificates.
    if os.path.isdir(args.amissl):
        lib3 = os.path.join(args.amissl, "Libs", "AmigaOS3")
        dest = ci_path(sys_dir, "Devs/AmiSSL")
        os.makedirs(os.path.join(dest, "Libs", "AmiSSL"), exist_ok=True)
        shutil.copy2(os.path.join(lib3, "amisslmaster.library"), os.path.join(dest, "Libs"))
        for lib in glob.glob(os.path.join(lib3, "AmiSSL", "68020-40", "*.library")):
            shutil.copy2(lib, os.path.join(dest, "Libs", "AmiSSL"))
        shutil.copytree(os.path.join(args.amissl, "Certs"), os.path.join(dest, "Certs"), dirs_exist_ok=True)
        user_startup += AMISSL_STARTUP
        print("  AmiSSL installed in DEVS:AmiSSL")

    with open(ci_path(sys_dir, "S/User-Startup"), "w") as f:
        f.write(user_startup)
    with open(ci_path(sys_dir, "S/AUX-Startup"), "w") as f:
        f.write(AUX_STARTUP)

    # Workbench on PAL high-res interlaced 640x512, 256 colours (AGA), so web
    # pictures can be shown in reasonable colour.
    envarc_sys = ci_path(sys_dir, "Prefs/Env-Archive/Sys")
    os.makedirs(envarc_sys, exist_ok=True)
    with open(os.path.join(envarc_sys, "screenmode.prefs"), "wb") as f:
        f.write(screenmode_prefs(0x00029004, 640, 512, 8))

    shutil.rmtree(work)
    print(f"Done: {sys_dir}")


if __name__ == "__main__":
    main()
