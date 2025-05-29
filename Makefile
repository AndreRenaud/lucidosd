SOURCES=window.m
example: $(SOURCES)
	clang -o $@ $< -framework Cocoa -framework QuartzCore

clean:
	rm -f example

.PHONY: clean