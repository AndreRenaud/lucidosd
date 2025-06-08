OS?=$(shell uname -s)

SOURCES=example.c
OBJECTS=example.o
ifeq ($(OS),Darwin)
SOURCES += lucidosd_cocoa.m
OBJECTS += lucidosd_cocoa.o
LFLAGS=-framework Cocoa -framework QuartzCore -framework CoreText
endif

HEADERS=lucidosd.h
CLANG_FORMAT?=clang-format

example: $(OBJECTS)
	$(CC) -o $@ $(OBJECTS) $(LFLAGS)

%.o: %.m
	$(CC) -c -o $@ $< $(CFLAGS)

%.o: %.c
	$(CC) -c -o $@ $< $(CFLAGS)

format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS)

clean:
	rm -f example *.o

.PHONY: clean format
