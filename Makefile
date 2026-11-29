# Platform selection. Override to cross-compile, e.g. for Windows:
#   make OS=Windows CC=x86_64-w64-mingw32-gcc
# (Native Windows shells already set OS=Windows_NT.)
OS?=$(shell uname -s)

CFLAGS?=-Wall -Wextra -O2
HEADERS=lucidosd.h lucidosd_internal.h lucidosd_linux.h
CLANG_FORMAT?=clang-format
EXE=

ifeq ($(OS),Darwin)
PLATFORM_SRC=lucidosd_cocoa.m
LFLAGS=-framework Cocoa -framework QuartzCore -framework CoreText
endif

ifeq ($(OS),Linux)
# X11 is always built; native Wayland (wlr-layer-shell) unless WAYLAND=0
WAYLAND?=1
PKG_CONFIG?=pkg-config
PLATFORM_SRC=lucidosd_linux.c lucidosd_x11.c
LINUX_PKGS=x11 xext xrandr xrender xft fontconfig
ifeq ($(WAYLAND),1)
LINUX_PKGS+=wayland-client freetype2
PLATFORM_SRC+=lucidosd_wayland.c gen/wlr-layer-shell-unstable-v1-protocol.c \
	gen/xdg-shell-protocol.c gen/xdg-output-unstable-v1-protocol.c
CFLAGS+=-DLUCIDOSD_WAYLAND -Igen
WAYLAND_SCANNER?=$(shell $(PKG_CONFIG) --variable=wayland_scanner wayland-scanner)
WAYLAND_PROTOCOLS_DIR?=$(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols)
endif
CFLAGS+=-pthread $(shell $(PKG_CONFIG) --cflags $(LINUX_PKGS))
LFLAGS=-pthread $(shell $(PKG_CONFIG) --libs $(LINUX_PKGS))
endif

ifneq ($(filter Windows Windows_NT,$(OS)),)
PLATFORM_SRC=lucidosd_win32.c
LFLAGS=-static -pthread -lgdi32 -luser32
TEST_LFLAGS=-lshell32 # osd_show: CommandLineToArgvW
EXE=.exe
# Use the archiver matching the (cross-)compiler, e.g. x86_64-w64-mingw32-ar
AR=$(patsubst %gcc,%ar,$(CC))
endif

ifeq ($(PLATFORM_SRC),)
$(error Unsupported platform '$(OS)' - set OS=Darwin, Linux or Windows)
endif

PLATFORM_OBJ=$(patsubst %.c,%.o,$(PLATFORM_SRC:.m=.o))
LIB=liblucidosd.a
PROGRAMS=example$(EXE)
TESTS=tests/test_api$(EXE) tests/osd_show$(EXE)

all: $(LIB) $(PROGRAMS)

tests: $(TESTS)

# Runs the API test suite (needs a display)
check: tests
	./tests/test_api$(EXE)

# Start from an empty archive so objects from another platform never linger
$(LIB): $(PLATFORM_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

example$(EXE): example.o $(LIB)
	$(CC) -o $@ $^ $(LFLAGS)

tests/%$(EXE): tests/%.o $(LIB)
	$(CC) -o $@ $^ $(LFLAGS) $(TEST_LFLAGS)

%.o: %.m $(HEADERS)
	$(CC) -fobjc-arc -c -o $@ $< $(CFLAGS)

%.o: %.c $(HEADERS)
	$(CC) -I. -c -o $@ $< $(CFLAGS)

# Wayland protocol code, generated with wayland-scanner. The layer-shell
# protocol refers to xdg_popup, so xdg-shell's code is needed too.
# xdg-output gives the positions of the outputs.
gen/%-client-protocol.h: protocols/%.xml
	@mkdir -p gen
	$(WAYLAND_SCANNER) client-header $< $@

gen/%-protocol.c: protocols/%.xml
	@mkdir -p gen
	$(WAYLAND_SCANNER) private-code $< $@

gen/xdg-shell-protocol.c: $(WAYLAND_PROTOCOLS_DIR)/stable/xdg-shell/xdg-shell.xml
	@mkdir -p gen
	$(WAYLAND_SCANNER) private-code $< $@

XDG_OUTPUT_XML=$(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml

gen/xdg-output-unstable-v1-protocol.c: $(XDG_OUTPUT_XML)
	@mkdir -p gen
	$(WAYLAND_SCANNER) private-code $< $@

gen/xdg-output-unstable-v1-client-protocol.h: $(XDG_OUTPUT_XML)
	@mkdir -p gen
	$(WAYLAND_SCANNER) client-header $< $@

lucidosd_wayland.o: gen/wlr-layer-shell-unstable-v1-client-protocol.h \
	gen/xdg-output-unstable-v1-client-protocol.h

format:
	$(CLANG_FORMAT) -i lucidosd*.c *.m example.c $(HEADERS) tests/*.c

clean:
	rm -f example example.exe *.o tests/*.o \
		$(patsubst %$(EXE),%,$(TESTS)) $(patsubst %$(EXE),%.exe,$(TESTS)) \
		$(LIB)
	rm -rf gen

.PHONY: all tests check clean format
