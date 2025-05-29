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
	rm -f example test_auto_events *.o

test_auto_events: lucidosd_cocoa.o test_auto_events.o
	clang -o $@ lucidosd_cocoa.o test_auto_events.o -framework Cocoa -framework QuartzCore -framework CoreText

.PHONY: clean format
