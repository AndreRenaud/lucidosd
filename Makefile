# Platform selection (Darwin or Linux)
OS?=$(shell uname -s)

CFLAGS?=-Wall -Wextra -O2
HEADERS=lucidosd.h lucidosd_internal.h
CLANG_FORMAT?=clang-format

ifeq ($(OS),Darwin)
PLATFORM_SRC=lucidosd_cocoa.m
LFLAGS=-framework Cocoa -framework QuartzCore -framework CoreText
endif

ifeq ($(OS),Linux)
PLATFORM_SRC=lucidosd_x11.c
PKG_CONFIG?=pkg-config
X11_PKGS=x11 xext xft fontconfig
CFLAGS+=$(shell $(PKG_CONFIG) --cflags $(X11_PKGS))
LFLAGS=$(shell $(PKG_CONFIG) --libs $(X11_PKGS))
endif

ifeq ($(PLATFORM_SRC),)
$(error Unsupported platform '$(OS)' - set OS=Darwin or Linux)
endif

PLATFORM_OBJ=$(patsubst %.c,%.o,$(PLATFORM_SRC:.m=.o))
LIB=liblucidosd.a
PROGRAMS=example
TESTS=tests/test_api tests/osd_show

all: $(LIB) $(PROGRAMS)

tests: $(TESTS)

# Runs the API test suite (needs a display)
check: tests
	./tests/test_api

# Start from an empty archive so objects from another platform never linger
$(LIB): $(PLATFORM_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

example: example.o $(LIB)
	$(CC) -o $@ $^ $(LFLAGS)

tests/%: tests/%.o $(LIB)
	$(CC) -o $@ $^ $(LFLAGS)

%.o: %.m $(HEADERS)
	$(CC) -c -o $@ $< $(CFLAGS)

%.o: %.c $(HEADERS)
	$(CC) -I. -c -o $@ $< $(CFLAGS)

format:
	$(CLANG_FORMAT) -i *.c *.m $(HEADERS) tests/*.c

clean:
	rm -f example *.o tests/*.o $(TESTS) $(LIB)

.PHONY: all tests check clean format
