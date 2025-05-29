SOURCES=lucidosd_cocoa.m example.c
OBJECTS=lucidosd_cocoa.o example.o
HEADERS=lucidosd_cocoa.h
CLANG_FORMAT?=clang-format

example: $(OBJECTS)
	clang -o $@ $(OBJECTS) -framework Cocoa -framework QuartzCore -framework CoreText

%.o: %.m
	clang -c -o $@ $< $(CFLAGS)

%.o: %.c
	clang -c -o $@ $< $(CFLAGS)

format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS)

clean:
	rm -f example *.o

.PHONY: clean format
