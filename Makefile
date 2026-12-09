CC ?= cc
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -pedantic
PREFIX ?= /usr/local

all: asm51 ld51 ar51

asm51: src/asm51.c
	$(CC) $(CFLAGS) -o $@ src/asm51.c

ld51: src/ld51.c
	$(CC) $(CFLAGS) -o $@ src/ld51.c

ar51: src/ar51.c
	$(CC) $(CFLAGS) -o $@ src/ar51.c

wasm: src/asm51.c src/ld51.c src/ar51.c
	emcc -O2 -sNODERAWFS=1 -sEXIT_RUNTIME=1 -o asm51.js src/asm51.c
	emcc -O2 -sNODERAWFS=1 -sEXIT_RUNTIME=1 -o ld51.js src/ld51.c
	emcc -O2 -sNODERAWFS=1 -sEXIT_RUNTIME=1 -o ar51.js src/ar51.c

test: asm51 ld51 ar51
	python3 tests/run_tests.py

install: asm51 ld51 ar51
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/asm51
	install -m 755 asm51 $(DESTDIR)$(PREFIX)/bin/asm51
	install -m 755 ld51 $(DESTDIR)$(PREFIX)/bin/ld51
	install -m 755 ar51 $(DESTDIR)$(PREFIX)/bin/ar51
	install -m 644 include/*.inc $(DESTDIR)$(PREFIX)/share/asm51/

clean:
	rm -f asm51 ld51 ar51 asm51.js asm51.wasm ld51.js ld51.wasm ar51.js ar51.wasm

.PHONY: all wasm test install clean
