# Platform selection. Override to cross-compile, e.g. for Windows:
#   make OS=Windows CC=x86_64-w64-mingw32-gcc
# (Native Windows shells already set OS=Windows_NT.)
OS?=$(shell uname -s)

CFLAGS?=-Wall -Wextra -O2
HEADERS=lucidosd.h lucidosd_internal.h
CLANG_FORMAT?=clang-format
EXE=

ifeq ($(OS),Darwin)
PLATFORM_SRC=lucidosd_cocoa.m
LFLAGS=-framework Cocoa -framework QuartzCore -framework CoreText
endif

ifeq ($(OS),Linux)
PLATFORM_SRC=lucidosd_x11.c
PKG_CONFIG?=pkg-config
X11_PKGS=x11 xext xrandr xrender xft fontconfig
CFLAGS+=-pthread $(shell $(PKG_CONFIG) --cflags $(X11_PKGS))
LFLAGS=-pthread $(shell $(PKG_CONFIG) --libs $(X11_PKGS))
endif

ifneq ($(filter Windows Windows_NT,$(OS)),)
PLATFORM_SRC=lucidosd_win32.c
LFLAGS=-static -pthread -lgdi32 -luser32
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
	$(CC) -o $@ $^ $(LFLAGS)

%.o: %.m $(HEADERS)
	$(CC) -fobjc-arc -c -o $@ $< $(CFLAGS)

%.o: %.c $(HEADERS)
	$(CC) -I. -c -o $@ $< $(CFLAGS)

format:
	$(CLANG_FORMAT) -i *.c *.m $(HEADERS) tests/*.c

clean:
	rm -f example example.exe *.o tests/*.o \
		$(patsubst %$(EXE),%,$(TESTS)) $(patsubst %$(EXE),%.exe,$(TESTS)) \
		$(LIB)

.PHONY: all tests check clean format
