# Walkabout

A web browser for the classic Amiga, written from scratch in C for **AmigaOS 3.2**,
aimed at fast 68k machines such as **PiStorm with Emu68**.

Its look follows mid-90s browsers: an icon toolbar, a Location bar, a
Bookmarks menu and a status bar with a progress meter. In the top-right
corner, the **pulser** (a gold W against a night sky, with meteors streaking
behind it) animates while pages load. All the artwork is drawn by Walkabout
itself.

## Status: version 0.11 (early)

Works now:
- ReAction window with an icon toolbar, Location bar, menus and status bar
- Animated W-and-meteors pulser, drawn from code (no bitmaps)
- Plain `http://` loading over `bsdsocket.library`: redirects, progress meter, Stop (or Ctrl-C)
- **HTML rendering** in Times and Courier: headings, paragraphs, bold, italic,
  underline, lists, definition lists, block quotes, preformatted text, rules,
  centring, font colours and page colours
- **Tables** laid out the way Netscape 3 did: columns sized to their
  contents, borders, cell padding and spacing, `width` in pixels or
  percent, `colspan`/`rowspan`, cell and row colours, `align`/`valign`,
  `nowrap`, captions and tables inside tables
- **Links**: click to follow; the status bar shows where a link goes
- **Pictures** through `datatypes.library` (GIF, JPEG, PNG, ...), loaded after
  the text: transparency, scaling to `width`/`height`, borders on linked
  pictures, alt text for missing ones. Options > Auto Load Images and the
  Images button control loading.
- The window stays usable while loading; clicking a link stops and goes there
- **Preferences** modelled on Netscape 3 (Options > General / Network
  Preferences): toolbar as Pictures, Text or both; start page and home page;
  underlined links; proportional and fixed fonts and sizes; text, background,
  link and followed-link colours; "always use my colours"; auto load images;
  HTTP proxy, secure proxy and no-proxy list. Use writes
  `ENV:Walkabout.prefs`, Save also `ENVARC:`; Options > Save Options saves
  menu changes.
- Helvetica by default (easier to read than Times on Amiga screens)
- Followed links shown in their own colour
- **`https://`** through AmiSSL 6 (`src/tls.c`): TLS 1.2 or later, SNI,
  certificates checked against `AmiSSL:Certs` and the host name; failures
  explained on the error page; the status line names the connection.
  AmiSSL is opened only when needed, so Walkabout runs without it. A
  secure proxy (one that accepts `GET https://...` over plain HTTP, such
  as WebOne or Squid), if set, is used instead.
- **Cache**, as in Netscape: a memory cache for instant Back and Forward and
  a disk cache (`PROGDIR:Cache` by default) that lasts between sessions.
  Pages are checked with the server once per session, every time or never
  (If-Modified-Since / ETag, so unchanged pages aren't downloaded again);
  Reload always checks. Sizes, folder and Clear buttons are on the Cache tab.
- **Print** (File > Print or the toolbar) through `printer.device` and the
  printer chosen in Prefs/Printer: black text on white, split across sheets
  between lines of text
- **Find** (Edit > Find, Find Again, or the toolbar): case-insensitive or
  Match case, matches shown selected and scrolled into view
- **Forms**: text and password fields, check boxes, radio buttons, pop-up
  menus (including lists where several can be chosen), text areas that wrap,
  picture buttons, submit and reset buttons; sent with GET or POST
  (URL-encoded, UTF-8 unless the page is Latin-1), so search sites such as
  FrogFind work. Clicking a field puts the cursor there; Tab moves between
  fields, Esc leaves one, and the up and down keys move through a text area.
- **Bookmarks** menu: Add Bookmark, View Bookmarks (reorder and remove),
  kept in `PROGDIR:Bookmarks.html` in Netscape's bookmark file format, so
  bookmarks from Netscape or other browsers can be copied in
- **Basic CSS**: linked style sheets (with one level of `@import`),
  `<style>` and `style=`; `@media` by window width. Type, id, class,
  descendant and child selectors with specificity and `!important`;
  `color`, `background`, `font-*`, `text-align`, `text-decoration`,
  `white-space`, `width` and `display: none/block/inline`; block
  backgrounds. Can be turned off (Preferences > Colours).
- **Frames**, the way w3m does them: each frame's page is read with its own
  style sheets and base address, and the frameset is shown as a table of
  them in one scrolling view. Links and forms with `target=` load into
  their frame; `_top`, `_blank` and unknown names use the whole window.
- **Cookies**: stored per RFC 6265 (domain, path, expiry, secure,
  host-only), sent with every request and kept between sessions in
  `PROGDIR:Cookies.txt` (Netscape cookies.txt format). Network Preferences:
  accept all, only from the site you're on, or never; remove all.
- **Meta refresh** (`<meta http-equiv=refresh>` and the `Refresh` header),
  timed with timer.device
- **Downloads**: anything Walkabout can't show goes straight to disk as it
  arrives (no size limit), after a file requester; Stop removes the
  unfinished file. Shift-click saves any link; File > Save As saves the
  page. A link straight to a picture shows the picture.
- **Image maps**: client-side (`<map>`/`<area>`: rect, circle, poly,
  default) and server-side (`ismap`, sending `?x,y`)
- **FTP**: `ftp://` directory listings (Unix and DOS style) and files,
  passive mode, anonymous or `user:password@`; through the HTTP proxy if
  one is set
- **mailto:** starts your mail program, chosen with a file requester the
  first time (or Options > Choose Mail Program, or Preferences > Apps,
  where `%s` is the address); YAM and SimpleMail get their `MAILTO`
  argument automatically. File > Send Mail starts it with no address.
- **Gopher**: `gopher://` menus as pages, text, pictures, searches (type
  7) and downloads; `gopher.` addresses need no scheme
- **Helpers** (Preferences > Helpers): per extension or MIME type, let
  Walkabout handle a file, save it, or open it in a program (saved in T:
  first, `%s` is the file). Starts with tracker modules, sounds and
  AmigaGuide (MultiView), LhA archives and PDFs.
- View > Frame Source
- Back, Forward, Home, Reload; built-in `about:` pages
- View > Document Source
- **Character sets**: the server's charset, else `<meta charset>`, else a
  UTF-8/Windows-1252 guess. UTF-8 plus 21 single-byte sets (Windows-1250
  to 1257, most ISO-8859 parts, KOI8-R/U, IBM 437/850, Mac Roman), shown
  in Latin-1. Missing letters get readable substitutes (accents dropped,
  Cyrillic and Greek transliterated, "..." , EUR, box lines as `-|+`),
  from tables made by `tools/gen_charsets.py`
- **gzip/deflate** pages (`src/inflate.c`, tested against zlib); downloads
  that arrive packed are saved unpacked, `.gz` files are left alone
- Scrolling with the scroller, cursor keys, Space and Backspace
- **Text first**: the text appears at once with room kept for pictures,
  whose sizes come from a short Range request for their first bytes
  (`src/imgsize.c`); the pictures fill in as they arrive
- **Animated GIFs** (`src/gifanim.c`): every frame decoded and timed;
  Options > Animate Images turns them off
- **Background downloads**: a saved file is fetched by a second copy of
  Walkabout (`Walkabout DOWNLOAD url file`) in a small progress window
  whose close gadget cancels; browsing goes on meanwhile
- **Layout**: `align=left/right` pictures and tables and CSS `float` /
  `clear` with text flowing beside them; flexbox rows; `list-style: none`;
  attribute selectors (`[a]`, `=`, `~=`, `^=`, `$=`, `*=`, `|=`);
  `<iframe>` shown as a link to its page
- **Text selection**: drag to select, Edit > Copy (to the clipboard),
  Edit > Select All
- File > New Window; Go > History...
- **Logins** (Basic authentication, kept until quit) and **file uploads**
  (`multipart/form-data`)
- **Connection reuse** (keep-alive), up to 1-4 connections at once
  (Network Preferences)
- **ARexx** port `WALKABOUT.1` (`.2`, ... for more copies): OPEN, GETURL,
  GETTITLE, BACK, FORWARD, HOME, RELOAD, STOP, NEWWINDOW, TOFRONT, QUIT
- Icons dropped on the window open; `file:` addresses
- Certificate problems can be overridden with Open Anyway, after asking

Planned, roughly in order:
1. JavaScript, with a popup blocker on by default

## Requirements

- AmigaOS 3.2 (uses the ReAction classes that come with it)
- A 68040-class CPU or faster. PiStorm/Emu68 is the main target.
- A TCP/IP stack such as Roadshow for anything beyond the built-in pages
- AmiSSL 6 for `https://` (optional)

## Building

Walkabout cross-compiles on Linux with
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

That produces `Walkabout`, an Amiga executable. Copy it to your Amiga (or to a
folder that FS-UAE/WinUAE mounts as a drive) and run it from Workbench or the
Shell. You can pass an address: `Walkabout http://aminet.net/`.

The toolchain location can be changed with `make PREFIX=/opt/amiga`.

The portable parts (URL handling, text clean-up, the HTML parser and the
layout engine) have host-side tests:

```bash
make test
```

The inflate test needs the host's zlib (`zlib.h`, `-lz`) to make its test data.

### AmiSSL (for https://)

`https://` support needs the AmiSSL SDK at build time. Unpack
`AmiSSL-6.x-SDK.lha` (from https://github.com/jens-maus/amissl/releases)
so that `~/Amiga/AmiSSL/sdk/AmiSSL/Developer/include` exists, or point
`make AMISSL=/path/to/AmiSSL/Developer` at it. Without the SDK, Walkabout
builds without https (secure proxies still work). The SDK stays out of
this repository. `tools/make_testsys.py` installs AmiSSL on the test
machine too when `~/Amiga/AmiSSL/os3/AmiSSL` (the unpacked
`AmiSSL-6.x-OS3.lha`) is there.

### The installable package

```bash
make package
```

This builds a second copy for the 68020/030 (in `build/020`) and writes
`build/Walkabout-<version>.lha`, plus the same files unpacked in
`build/package`. The archive holds a Walkabout drawer with both
programs, their icons, a user ReadMe and an Installer script that picks
the right program for the CPU and copies it into a drawer you choose
(keeping existing bookmarks, cookies and settings). The icons are drawn
by `tools/make_package.py`; the archive uses LhA's stored method, which
any LhA or LZX unpacker reads. No AmigaOS files go into it.

## Testing in WinUAE

The `tools/` folder sets up an emulated test machine for the native Linux
WinUAE port: an A1200 with a 68040, Kickstart 3.2.2 and AmigaOS 3.2.2. It
needs your own AmigaOS 3.2 ADFs and the 3.2.2 update; nothing from them is
included in this repository.

1. Build the system folder (unpacks the ADFs on Linux, applies 3.2.2, adds a
   serial Shell):

   The test Workbench uses 256 colours so pictures look reasonable.

   ```bash
   tools/make_testsys.py --adf32 PATH/TO/3.2/ADF --update322 PATH/TO/Update3.2.2 --dest ~/Amiga/BoingTest/System
   ```

2. Start the emulator. This repository appears on the Amiga as `WA:`, so each
   `make` is instantly available there:

   ```bash
   tools/walktest.sh
   ```

   Set `WA_KICKSTART` if your Kickstart 3.2.2 A1200 ROM is somewhere other than
   `~/Downloads/Amiga/AmigaOS 3.2.2/Update3.2.2/ROMs/A1200.47.111.rom`.

3. Run AmigaDOS commands from Linux over the emulated serial port:

   ```bash
   tools/amiga_shell.py --wait "Run >NIL: WA:Walkabout http://68k.news/"
   ```

4. Move the Amiga pointer and click, for testing links and buttons. Build it
   with `make tools/amiga/Ptr`, then:

   ```bash
   tools/amiga_shell.py "WA:tools/amiga/Ptr 172 150 CLICK"
   ```

   Coordinates are Amiga screen pixels; `RDOWN` and `RUP` press and release
   the menu button. (WinUAE ignores pointer moves sent by tools such as
   xdotool unless it has grabbed the real mouse.)

5. Pictures: `tests/pages/images.html` exercises transparency, scaling,
   borders and missing pictures. Serve it from Linux and open it on the Amiga
   (the emulated network reaches the host as 127.0.0.1):

   ```bash
   cd tests/pages && python3 -m http.server 8088 --bind 127.0.0.1
   ```

   ```bash
   tools/amiga_shell.py "Run >NIL: WA:Walkabout http://127.0.0.1:8088/images.html"
   ```

   `make tools/amiga/DTest` builds a command that reports each step of
   decoding a picture file with datatypes.

   For forms, `tools/test_server.py` serves the same pages on port 8089 and
   shows what a form sent (GET or POST) at `/echo`; open
   `http://127.0.0.1:8089/forms.html`. `tables.html` covers table layout,
   `css.html` style sheets, `frames.html` frames and `refresh.html` meta
   refresh. `/cookies?name=a&value=1&keep=1` sets a cookie (keep: a lasting
   one), `/cookies?remove=a` removes it, `/cookies` shows what was sent, and
   a POST to `/login` answers 303 with a session cookie. `maps.html` covers
   image maps, downloads (`/download?size=N&name=F`, slow enough to Stop;
   `inline=1` makes it a slow text page), `mailto:` and FTP.
   `tools/test_ftp.py` is a read-only FTP server for `tests/pages` on port
   2121 (`ftp://127.0.0.1:2121/`).

6. Printing. The emulated parallel port writes to
   `~/Amiga/BoingTest/printer.out`, but WinUAE only flushes that file when
   it quits, so capture on the Amiga with CMD instead. `make
   tools/amiga/SetPrinter` builds a helper that selects the PostScript
   driver (copy `Storage/Printers/PostScript` to `Devs/Printers` first):

   ```bash
   tools/amiga_shell.py "WA:tools/amiga/SetPrinter" "Run >NIL: SYS:Tools/CMD parallel RAM:prt OPT m"
   ```

   After printing, copy `RAM:prt.1` to `WA:build/` and render it with
   Ghostscript (`gs -sDEVICE=png16m -o page%d.png file.ps`, from the `%!PS`
   line on). The 3.2 PostScript driver writes black-and-white pixels as 0
   and 1 in an 8-bit image, which looks all black; put
   `{255 mul dup 1 gt {pop 1} if} settransfer` before each `image` to see
   it properly. `SetEnv Walkabout/PrintDebug 1` also saves each sheet as
   rendered to `T:print<n>.ppm`.

Networking uses WinUAE's built-in bsdsocket emulation, so no TCP/IP stack is
needed inside the emulator.

Don't send Right Amiga key combinations to the emulator with xdotool: they
go out as Super combinations, which WinUAE (Super-Q quits it) or the Linux
desktop may take for themselves. Use menus through `Ptr` instead. Stop Walkabout with `Break` and its process
number (from `Status`) instead.

### A graphics card (RTG)

With Picasso96 on the test disk, `tools/walktest.sh` adds a 32 MB UAEGfx
card (`WA_RTG=0` leaves it out). Picasso96 2.0 is shareware from Aminet
(`driver/video/Picasso96.lha`); it is not in this repository. Install by
hand into the test System folder: `Libs/Picasso96API.library`,
`Libs/Picasso96/` rtg.library, emulation.library and uaegfx.card,
`Devs/Picasso96Settings`, and `Devs/Monitors/UAEGfx` (the Picasso96
monitor) with the tooltype `BOARDTYPE=uaegfx`. Leave out its old
picture.datatype. Then `WA:tools/amiga/Modes` lists the modes and
`WA:tools/amiga/Modes WB 50041100 16` puts Workbench on 800x600 in
16-bit colour from the next boot.

## Source layout

| File | What it does |
|---|---|
| `src/main.c`  | Window, gadgets, menus, event loop, navigation and history |
| `src/net.c`   | HTTP/1.0 client over bsdsocket.library |
| `src/url.c`   | Parsing and resolving addresses |
| `src/text.c`  | Character sets to Latin-1, substitutes, line endings |
| `src/charsets_data.h` | Generated by `tools/gen_charsets.py` |
| `src/inflate.c` | gzip/zlib/deflate decoder for compressed pages |
| `src/html.c`  | Tag-soup HTML parser: turns a page into a list of styled items |
| `src/layout.c`| Line breaking and placement, independent of the Amiga |
| `src/page.c`  | The page area on the Amiga: fonts, colours, pictures, drawing, link hit-testing |
| `src/icons.c` | Toolbar icon image class |
| `src/prefs.c` | Settings: defaults, reading and writing the prefs file |
| `src/prefswin.c` | The Preferences window |
| `src/cache.c` | Memory and disk cache, portable and host-tested |
| `src/print.c` | Printing through printer.device |
| `src/findwin.c` | The Find window |
| `src/bookmarks.c` | Bookmark list and file (portable, host-tested) |
| `src/forms.c` | Form state, typing and URL encoding (portable, host-tested) |
| `src/cookies.c` | Cookie jar, Set-Cookie parsing and cookies.txt (portable, host-tested) |
| `src/css.c` | Style sheet parser and cascade (portable, host-tested) |
| `src/ftp.c` | FTP replies, passive mode answers and directory listings (portable, host-tested) |
| `src/tls.c` | Secure connections through AmiSSL (Amiga only; `NO_AMISSL` without the SDK) |
| `src/helpers.c` | The Helpers table: matching, storing, commands (portable, host-tested) |
| `src/gopher.c` | Gopher requests and menus as pages (portable, host-tested) |
| `src/handoff.c` | Names for saved files and mail program commands (portable, host-tested) |
| `src/icons_data.h` | Toolbar pictures, generated by `tools/gen_icons.py` |
| `src/pulse.c` | The animated pulser (artwork in `src/pulse_art.c`, preview with `make pulse-preview`) |
| `tests/`      | Host-side unit tests |
| `tools/adf_extract.py`  | Unpack an ADF floppy image on Linux |
| `tools/make_testsys.py` | Build the AmigaOS 3.2.2 test system folder |
| `tools/walktest.sh`    | Start the WinUAE test machine |
| `tools/amiga_shell.py`  | Run commands on the test machine's serial Shell |
| `tools/amiga/ptr.c`     | Move the Amiga pointer and click (or Shift-click), for scripted tests |
| `tools/test_server.py`  | Test web server: forms echo, cookies, downloads, ismap, `/packed` gzip |
| `tools/test_ftp.py`     | Read-only test FTP server |
| `tools/test_gopher.py`  | Read-only test gopher server (port 7070) |
| `tools/gen_charsets.py` | Makes `src/charsets_data.h` |
| `tools/make_package.py` | Icons, ReadMe, Installer script and LhA archive for `make package` |
| `tools/amiga/dtest.c`   | Check datatypes picture decoding on the test machine |
| `tests/pages/`          | Test pages: pictures, tables, forms, CSS (`css.html`), frames (`frames.html`), refresh |
| `tools/gen_icons.py`    | Draws the toolbar icons and writes `src/icons_data.h` |

## Licence

Walkabout is free software under the MIT licence: see [LICENSE](LICENSE).
AmiSSL, AmigaOS and other Amiga software it uses are not part of it and
keep their own licences.
