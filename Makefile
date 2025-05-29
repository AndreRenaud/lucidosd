SOURCES=window.m example.m
HEADERS=AppDelegate.h
CLANG_FORMAT?=clang-format
example: $(SOURCES)
	clang -o $@ $(SOURCES) -framework Cocoa -framework QuartzCore -framework CoreText

format:
	$(CLANG_FORMAT) -i $(SOURCES) $(HEADERS)

clean:
	rm -f example *.o

.PHONY: clean format
