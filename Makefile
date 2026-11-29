# Platform selection. Override to cross-compile, e.g. for Windows:
#   make OS=Windows CC=x86_64-w64-mingw32-gcc
# (Native Windows shells already set OS=Windows_NT.)
OS?=$(shell uname -s)

CFLAGS?=-Wall -Wextra -O2
HEADERS=lucidosd.h lucidosd_internal.h lucidosd_linux.h
CLANG_FORMAT?=clang-format
EXE=
VERSION=0.1.0
PREFIX?=/usr/local

# For each platform:
#   PC_REQUIRES, PC_LIBS  what a program needs to link with the library (in
#                         lucidosd.pc: pkg-config packages and other flags)
#   LIBS                  the same, to link the programs here

ifeq ($(OS),Darwin)
PLATFORM_SRC=lucidosd_cocoa.m
PC_LIBS=-framework Cocoa -framework QuartzCore -framework CoreText
LIBS=$(PC_LIBS)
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
PC_REQUIRES=$(LINUX_PKGS)
PC_LIBS=-pthread
LIBS=-pthread $(shell $(PKG_CONFIG) --libs $(LINUX_PKGS))
endif

ifneq ($(filter Windows Windows_NT,$(OS)),)
PLATFORM_SRC=lucidosd_win32.c
PC_LIBS=-lgdi32 -luser32
# -static: the programs don't need MinGW's DLLs. The tests use pthreads, and
# osd_show CommandLineToArgvW (shell32).
LIBS=-static -pthread $(PC_LIBS)
TEST_LIBS=-lshell32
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

# The programs link with the library as any other program would
example$(EXE): example.o $(LIB)
	$(CC) -o $@ $< -L. -llucidosd $(LIBS)

tests/%$(EXE): tests/%.o $(LIB)
	$(CC) -o $@ $< -L. -llucidosd $(LIBS) $(TEST_LIBS)

# Installs the library, the header and a pkg-config file (written here, so
# that it has this PREFIX)
install: $(LIB)
	install -d $(DESTDIR)$(PREFIX)/lib/pkgconfig $(DESTDIR)$(PREFIX)/include
	install -m 644 $(LIB) $(DESTDIR)$(PREFIX)/lib/
	install -m 644 lucidosd.h $(DESTDIR)$(PREFIX)/include/
	printf '%s\n' 'prefix=$(PREFIX)' 'libdir=$${prefix}/lib' \
		'includedir=$${prefix}/include' '' 'Name: lucidosd' \
		'Description: On-screen display text and bars' \
		'Version: $(VERSION)' 'Requires: $(PC_REQUIRES)' \
		'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -llucidosd $(PC_LIBS)' \
		>$(DESTDIR)$(PREFIX)/lib/pkgconfig/lucidosd.pc

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/lib/$(LIB) \
		$(DESTDIR)$(PREFIX)/include/lucidosd.h \
		$(DESTDIR)$(PREFIX)/lib/pkgconfig/lucidosd.pc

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

.PHONY: all tests check clean format install uninstall
