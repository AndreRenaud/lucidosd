SOURCES=window.m example.c
OBJECTS=window.o example.o
HEADERS=AppDelegate.h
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
