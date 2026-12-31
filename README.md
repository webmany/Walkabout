# BoingBrowse

A web browser for the classic Amiga, written from scratch in C for **AmigaOS 3.2**,
aimed at fast 68k machines such as **PiStorm with Emu68**.

Its look follows mid-90s browsers: a button toolbar, a Location bar, a row of
directory buttons and a status bar with a progress meter. A spinning
**Boing Ball** sits in the top-right corner while pages load. All the artwork
is drawn by BoingBrowse itself.

## Status: version 0.1 (early)

Works now:
- ReAction window with toolbar, Location bar, directory buttons, menus and status bar
- Boing Ball throbber, drawn from maths (no bitmaps)
- Plain `http://` loading over `bsdsocket.library`: redirects, progress meter, Stop (or Ctrl-C)
- Back, Forward, Home, Reload; built-in `about:` pages
- The page area shows the **HTML source**, word-wrapped, with UTF-8 converted to Latin-1

Planned, roughly in order:
1. HTML parsing and rendering (text, headings, paragraphs, lists, links you can click)
2. Images through `datatypes.library` (GIF, JPEG, PNG)
3. `https://` through AmiSSL 5
4. Toolbar icons, bookmarks, Find, Print
5. Basic CSS, then maybe a small JavaScript engine (QuickJS/Duktape)

## Requirements

- AmigaOS 3.2 (uses the ReAction classes that come with it)
- A 68040-class CPU or faster. PiStorm/Emu68 is the main target.
- A TCP/IP stack such as Roadshow for anything beyond the built-in pages

## Building

BoingBrowse cross-compiles on Linux with
[bebbo's amiga-gcc](https://codeberg.org/bebbo/amiga-gcc) and the NDK 3.2:

```bash
git clone https://codeberg.org/bebbo/amiga-gcc.git
cd amiga-gcc
make update NDK=3.2 PREFIX=$HOME/opt/amiga
make all NDK=3.2 PREFIX=$HOME/opt/amiga -j8
```

Then, in this folder:

```bash
make
```

That produces `BoingBrowse`, an Amiga executable. Copy it to your Amiga (or to a
folder that FS-UAE/WinUAE mounts as a drive) and run it from Workbench or the
Shell. You can pass an address: `BoingBrowse http://aminet.net/`.

The toolchain location can be changed with `make PREFIX=/opt/amiga`.

The portable parts (URL handling and text clean-up) have host-side tests:

```bash
make test
```

## Testing in WinUAE

The `tools/` folder sets up an emulated test machine for the native Linux
WinUAE port: an A1200 with a 68040, Kickstart 3.2.2 and AmigaOS 3.2.2. It
needs your own AmigaOS 3.2 ADFs and the 3.2.2 update; nothing from them is
included in this repository.

1. Build the system folder (unpacks the ADFs on Linux, applies 3.2.2, adds a
   serial Shell):

   ```bash
   tools/make_testsys.py --adf32 PATH/TO/3.2/ADF --update322 PATH/TO/Update3.2.2 --dest ~/Amiga/BoingTest/System
   ```

2. Start the emulator. This repository appears on the Amiga as `BB:`, so each
   `make` is instantly available there:

   ```bash
   tools/boingtest.sh
   ```

   Set `BB_KICKSTART` if your Kickstart 3.2.2 A1200 ROM is somewhere other than
   `~/Downloads/Amiga/AmigaOS 3.2.2/Update3.2.2/ROMs/A1200.47.111.rom`.

3. Run AmigaDOS commands from Linux over the emulated serial port:

   ```bash
   tools/amiga_shell.py --wait "Run >NIL: BB:BoingBrowse http://68k.news/"
   ```

Networking uses WinUAE's built-in bsdsocket emulation, so no TCP/IP stack is
needed inside the emulator.

## Source layout

| File | What it does |
|---|---|
| `src/main.c`  | Window, gadgets, menus, event loop, navigation and history |
| `src/net.c`   | HTTP/1.0 client over bsdsocket.library |
| `src/url.c`   | Parsing and resolving addresses |
| `src/text.c`  | Line endings, control characters, UTF-8 to Latin-1 |
| `src/view.c`  | The page area: word wrap, scrolling, drawing |
| `src/boing.c` | The Boing Ball throbber |
| `tests/`      | Host-side unit tests |
| `tools/adf_extract.py`  | Unpack an ADF floppy image on Linux |
| `tools/make_testsys.py` | Build the AmigaOS 3.2.2 test system folder |
| `tools/boingtest.sh`    | Start the WinUAE test machine |
| `tools/amiga_shell.py`  | Run commands on the test machine's serial Shell |
