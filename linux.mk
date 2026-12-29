DEPS ?= ..
FONT ?= $(DEPS)/02-libfont
ZICON ?= $(DEPS)/05-zicon
ZINC ?= ../../include

SRCS = $(wildcard harp_*.c) $(FONT)/libfont.c $(ZICON)/zicon.c

harp-linux: $(SRCS) $(wildcard harp_*.h)
	$(CC) -O2 -D_GNU_SOURCE -DHARP_BUILD_LINUX -I. -I$(FONT) -idirafter $(ZINC) $(shell pkg-config --cflags freetype2 x11 xi xcomposite xdamage xfixes xext) $(SRCS) -o $@ $(shell pkg-config --libs freetype2 x11 xi xcomposite xdamage xfixes xext) -lm -lpam

assets:
	mkdir -p /lib/harp/icons /lib/harp/desktop /lib/harp/other /lib/fonts
	cp assets/fonts/*.ttf /lib/fonts/
	cp assets/bg/* /lib/harp/
	cp assets/desktop/* /lib/harp/desktop/
	cp assets/other/* /lib/harp/other/
	for d in assets/icons/*/; do n=$$(basename "$$d"); f="$$d$${n}_256x256x32.png"; [ ! -f "$$f" ] || cp "$$f" "/lib/harp/icons/$$(echo "$$n" | tr ' ' _).png"; done
	mkdir -p /usr/share/icons/zenicons
	python3 $(ZICON)/zicon_pack.py assets/ui /usr/share/icons/zenicons/icons.zpk

run: harp-linux
	sudo $(MAKE) -f linux.mk assets
	./harp-linux

.PHONY: assets run
