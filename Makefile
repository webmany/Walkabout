# BoingBrowse - a web browser for AmigaOS 3.2 (aimed at PiStorm/Emu68)
#
#   make            build BoingBrowse (needs bebbo's amiga-gcc)
#   make test       build and run the host-side unit tests (plain gcc)
#   make clean
#
# Toolchain location can be overridden:  make PREFIX=/opt/amiga

PREFIX  ?= $(HOME)/opt/amiga
CC      := $(PREFIX)/bin/m68k-amigaos-gcc
CPU     ?= -m68040

CFLAGS  := $(CPU) -O2 -noixemul -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Isrc
# -u ___stkinit pulls in libnix's stack swap, which honours __stack in main.c
LDFLAGS := $(CPU) -noixemul -Wl,-u,___stkinit

SRCS := src/main.c src/net.c src/url.c src/view.c src/text.c src/boing.c
OBJS := $(SRCS:src/%.c=build/%.o)

HOSTCC     ?= cc
HOSTCFLAGS := -std=gnu99 -Wall -Wextra -g -Isrc

all: BoingBrowse

BoingBrowse: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lm

build/%.o: src/%.c src/*.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# Portable parts (URL parsing, text cleanup) are tested on the host.
test: build
	$(HOSTCC) $(HOSTCFLAGS) -o build/test_host tests/test_host.c src/url.c src/text.c
	./build/test_host

clean:
	rm -rf build BoingBrowse

.PHONY: all test clean
