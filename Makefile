SOURCES=window.m
CLANG_FORMAT?=clang-format
example: $(SOURCES)
	clang -o $@ $< -framework Cocoa -framework QuartzCore -framework CoreText

format:
	$(CLANG_FORMAT) -i $(SOURCES)

clean:
	rm -f example

.PHONY: clean format
