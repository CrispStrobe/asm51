CC ?= cc
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -pedantic
PREFIX ?= /usr/local

all: asm51

asm51: src/asm51.c
	$(CC) $(CFLAGS) -o $@ src/asm51.c

wasm: src/asm51.c
	emcc -O2 -sNODERAWFS=1 -sEXIT_RUNTIME=1 -o asm51.js src/asm51.c

test: asm51
	python3 tests/run_tests.py

install: asm51
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/asm51
	install -m 755 asm51 $(DESTDIR)$(PREFIX)/bin/asm51
	install -m 644 include/*.inc $(DESTDIR)$(PREFIX)/share/asm51/

clean:
	rm -f asm51 asm51.js asm51.wasm

.PHONY: all wasm test install clean
