# Walkabout - a web browser for AmigaOS 3.2 (aimed at PiStorm/Emu68)
#
#   make            build Walkabout (needs bebbo's amiga-gcc)
#   make test       build and run the host-side unit tests (plain gcc)
#   make package    build/Walkabout-<version>.lha with an Installer script,
#                   holding a 68040+ and a 68020/030 build
#   make clean
#
# Toolchain location can be overridden:  make PREFIX=/opt/amiga

PREFIX  ?= $(HOME)/opt/amiga
CC      := $(PREFIX)/bin/m68k-amigaos-gcc
CPU     ?= -m68040
OBJDIR  ?= build
OUT     ?= Walkabout

# AmiSSL SDK (for https://), kept outside the repository. Without it
# Walkabout is built without https (src/tls.c with NO_AMISSL).
AMISSL  ?= $(HOME)/Amiga/AmiSSL/sdk/AmiSSL/Developer
ifneq ($(wildcard $(AMISSL)/include/proto/amissl.h),)
SSLFLAGS := -I$(AMISSL)/include
else
SSLFLAGS := -DNO_AMISSL
endif

# -Wno-pointer-sign: the NDK's ReAction macros mix STRPTR and char *
CFLAGS  := $(CPU) -O2 -noixemul -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-pointer-sign -Isrc
# -u ___stkinit pulls in libnix's stack swap, which honours __stack in main.c
LDFLAGS := $(CPU) -noixemul -Wl,-u,___stkinit

SRCS := src/main.c src/net.c src/url.c src/text.c src/pulse.c src/pulse_art.c src/html.c src/layout.c src/page.c src/icons.c src/prefs.c src/prefswin.c src/cache.c src/print.c src/findwin.c src/bookmarks.c src/forms.c src/cookies.c src/css.c src/ftp.c src/handoff.c src/gopher.c src/helpers.c src/tls.c src/inflate.c src/imgsize.c src/gifanim.c
OBJS := $(SRCS:src/%.c=$(OBJDIR)/%.o)

HOSTCC     ?= cc
HOSTCFLAGS := -std=gnu99 -Wall -Wextra -g -Isrc

all: $(OUT)

$(OUT): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lm

$(OBJDIR)/%.o: src/%.c src/*.h | $(OBJDIR)
	$(CC) $(CFLAGS) -c -o $@ $<

# only tls.c sees the AmiSSL headers
$(OBJDIR)/tls.o: src/tls.c src/tls.h | $(OBJDIR)
	$(CC) $(CFLAGS) $(SSLFLAGS) -c -o $@ $<

$(OBJDIR):
	mkdir -p $@

ifneq ($(OBJDIR),build)
build:
	mkdir -p build
endif

# The package: both builds, icons, ReadMe and Installer script in an LhA archive.
package: Walkabout
	$(MAKE) CPU=-m68020 OBJDIR=build/020 OUT=build/Walkabout.020
	python3 -I tools/make_package.py

# Portable parts (URLs, text clean-up, HTML parsing, layout) are tested on the host.
test: build
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_host tests/test_host.c src/url.c src/text.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_html tests/test_html.c src/html.c src/layout.c src/text.c src/css.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_prefs tests/test_prefs.c src/prefs.c src/helpers.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_cache tests/test_cache.c src/cache.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_bookmarks tests/test_bookmarks.c src/bookmarks.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_forms tests/test_forms.c src/forms.c src/html.c src/text.c src/css.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_cookies tests/test_cookies.c src/cookies.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_ftp tests/test_ftp.c src/ftp.c src/handoff.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_css tests/test_css.c src/css.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_gopher tests/test_gopher.c src/gopher.c src/ftp.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_helpers tests/test_helpers.c src/helpers.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_inflate tests/test_inflate.c src/inflate.c -lz
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_imgsize tests/test_imgsize.c src/imgsize.c
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_gifanim tests/test_gifanim.c src/gifanim.c
	./build/test_host
	./build/test_html
	./build/test_prefs
	./build/test_cache
	./build/test_bookmarks
	./build/test_forms
	./build/test_cookies
	./build/test_ftp
	./build/test_css
	./build/test_gopher
	./build/test_helpers
	./build/test_inflate
	./build/test_imgsize
	./build/test_gifanim

clean:
	rm -rf build Walkabout

.PHONY: package all test clean

# Ptr: moves the Amiga pointer and clicks, for scripted tests in WinUAE.
tools/amiga/Ptr: tools/amiga/ptr.c
	$(CC) $(CPU) -O2 -noixemul -Wall -o $@ $<

# DTLoop: decodes a picture many times through datatypes, to check for leaks.
tools/amiga/DTLoop: tools/amiga/dtloop.c
	$(CC) $(CPU) -O2 -noixemul -Wall -o $@ $<

# Modes: lists screen modes; "Modes WB <id> <depth>" sets Workbench's.
tools/amiga/Modes: tools/amiga/modes.c
	$(CC) $(CPU) -O2 -noixemul -Wall -o $@ $<

# DTest: checks datatypes picture decoding of a file on the test machine.
tools/amiga/DTest: tools/amiga/dtest.c
	$(CC) $(CPU) -O2 -noixemul -Wall -o $@ $<

# Host preview of the pulser artwork: build/pulse.ppm
pulse-preview:
	@mkdir -p build
	$(HOSTCC) -O2 -Wall -Isrc -o build/pulse_preview tools/pulse_preview.c src/pulse_art.c -lm
	./build/pulse_preview

# SetPrinter: picks the PostScript printer driver on the test machine.
tools/amiga/SetPrinter: tools/amiga/setprinter.c
	$(CC) $(CPU) -O2 -noixemul -Wall -o $@ $<
