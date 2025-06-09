OS?=$(shell uname -s)

SOURCES=example.c
ifeq ($(OS),Darwin)
SOURCES += lucidosd_cocoa.m
OBJECTS += lucidosd_cocoa.o
LFLAGS=-framework Cocoa -framework QuartzCore -framework CoreText
endif

HEADERS=lucidosd.h
CLANG_FORMAT?=clang-format

example: liblucidosd.a example.o
	$(CC) -o $@ example.o liblucidosd.a $(LFLAGS)

liblucidosd.a: $(OBJECTS)
	ar rcs $@ $^

%.o: %.m
	$(CC) -c -o $@ $< $(CFLAGS)

%.o: %.c
	$(CC) -c -o $@ $< $(CFLAGS)

format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS)

clean:
	rm -f example *.o

.PHONY: clean format
