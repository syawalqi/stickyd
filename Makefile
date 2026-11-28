CC      := gcc
CFLAGS  := -O2 -Wall -Wextra -std=gnu11 -D_GNU_SOURCE
PKGS    := wayland-client cairo pangocairo xkbcommon
CFLAGS  += $(shell pkg-config --cflags $(PKGS)) -Ibuild -Isrc
LIBS    := $(shell pkg-config --libs $(PKGS)) -lm

XDG_XML := /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
WLR_XML := protocols/wlr-layer-shell-unstable-v1.xml

PROTO_HDRS := build/xdg-shell-client-protocol.h build/wlr-layer-shell-unstable-v1-client-protocol.h
PROTO_SRCS := build/xdg-shell-client-protocol.c build/wlr-layer-shell-unstable-v1-client-protocol.c

SRCS := src/main.c src/notes.c src/render.c $(PROTO_SRCS)
OBJS := $(patsubst %.c,build/%.o,$(notdir $(SRCS)))

.PHONY: all clean install

all: build/stickyd

build:
	mkdir -p build

build/xdg-shell-client-protocol.h: $(XDG_XML) | build
	wayland-scanner client-header $< $@

build/xdg-shell-client-protocol.c: $(XDG_XML) | build
	wayland-scanner private-code $< $@

build/wlr-layer-shell-unstable-v1-client-protocol.h: $(WLR_XML) | build
	wayland-scanner client-header $< $@

build/wlr-layer-shell-unstable-v1-client-protocol.c: $(WLR_XML) | build
	wayland-scanner private-code $< $@

build/stickyd: $(PROTO_HDRS) $(PROTO_SRCS) src/main.c src/notes.c src/render.c src/notes.h src/render.h
	$(CC) $(CFLAGS) src/main.c src/notes.c src/render.c $(PROTO_SRCS) -o $@ $(LIBS)

install: build/stickyd
	install -Dm755 build/stickyd $(HOME)/.local/bin/stickyd

clean:
	rm -rf build
