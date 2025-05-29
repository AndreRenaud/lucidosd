SOURCES=window.m example.m
CLANG_FORMAT?=clang-format
example: $(SOURCES)
	clang -o $@ $(SOURCES) -framework Cocoa -framework QuartzCore -framework CoreText

format:
	$(CLANG_FORMAT) -i $(SOURCES)

clean:
	rm -f example

.PHONY: clean format
