ZEN ?= .zenos
PREFIX ?= /usr/local
DATA = $(PREFIX)/share/harp
FONT = $(ZEN)/userland/files/02-libfont
ZICON = $(ZEN)/userland/files/05-zicon
PKGS = freetype2 x11 xi xcomposite xdamage xfixes xext dbus-1

SRCS = $(wildcard harp_*.c) $(FONT)/libfont.c $(ZICON)/zicon.c

harp-linux: $(ZEN)/userland $(wildcard harp_*.c harp_*.h)
	$(CC) -O2 -D_GNU_SOURCE -DHARP_BUILD_LINUX -DHARP_DATA='"$(DATA)"' -I. -I$(FONT) -idirafter $(ZEN)/userland/include $$(pkg-config --cflags $(PKGS)) $(SRCS) -o $@ $$(pkg-config --libs $(PKGS)) -lm -lpam

.zenos/userland:
	git clone -q --depth 1 https://github.com/Z-Proj/ZenOS .zenos

install:
	test -x harp-linux
	install -Dm755 harp-linux $(DESTDIR)$(PREFIX)/bin/harp-linux
	install -Dm755 linux/harp-session $(DESTDIR)$(PREFIX)/bin/harp-session
	install -d $(DESTDIR)$(DATA)/lib/harp/icons $(DESTDIR)$(DATA)/lib/harp/desktop $(DESTDIR)$(DATA)/lib/harp/other $(DESTDIR)$(DATA)/lib/fonts
	cp assets/fonts/*.ttf $(DESTDIR)$(DATA)/lib/fonts/
	cp assets/bg/* $(DESTDIR)$(DATA)/lib/harp/
	cp assets/desktop/* $(DESTDIR)$(DATA)/lib/harp/desktop/
	cp assets/other/* $(DESTDIR)$(DATA)/lib/harp/other/
	for d in assets/icons/*/; do n=$$(basename "$$d"); f="$$d$${n}_256x256x32.png"; [ ! -f "$$f" ] || cp "$$f" "$(DESTDIR)$(DATA)/lib/harp/icons/$$(echo "$$n" | tr ' ' _).png"; done
	install -d $(DESTDIR)/usr/share/icons/zenicons $(DESTDIR)/usr/share/xsessions
	python3 $(ZEN)/userland/files/05-zicon/zicon_pack.py assets/ui $(DESTDIR)/usr/share/icons/zenicons/icons.zpk
	printf '[Desktop Entry]\nName=Harp\nExec=$(PREFIX)/bin/harp-session\nType=Application\n' > $(DESTDIR)/usr/share/xsessions/harp.desktop

run: harp-linux
	Xephyr :7 -screen 1280x800 -resizeable & x=$$!; sleep 1; DISPLAY=:7 HARP_OWN_BUS= DBUS_SESSION_BUS_ADDRESS= ./harp-linux; kill $$x

.PHONY: install run
