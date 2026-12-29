# O nome do executável vem da palavra reservada, definida só em script/palavra.h
PALAVRA := $(shell sed -n 's/^.define PALAVRA "\(.*\)"/\1/p' script/palavra.h)
PREFIX  ?= /usr/local
CC      ?= cc
CFLAGS  ?= -O2 -g
AVISOS  := -std=gnu11 -Wall -Wextra

FONTES  := $(wildcard script/*.c) script/linenoise/linenoise.c
OBJETOS := $(FONTES:script/%.c=build/%.o)

$(PALAVRA): $(OBJETOS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

build/%.o: script/%.c $(wildcard script/*.h) script/linenoise/linenoise.h Makefile
	@mkdir -p $(dir $@)
	$(CC) $(AVISOS) $(CFLAGS) -c -o $@ $<

test: $(PALAVRA)
	python3 tests/test_liga.py

install: $(PALAVRA)
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $(PALAVRA) "$(DESTDIR)$(PREFIX)/bin/$(PALAVRA)"

clean:
	rm -rf build $(PALAVRA)

.PHONY: test install clean
