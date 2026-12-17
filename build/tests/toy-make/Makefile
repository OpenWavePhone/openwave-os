CC ?= cc
all: toymake
toymake: main.c
	$(CC) $(CFLAGS) main.c -o toymake
install: toymake
	install -d $(DESTDIR)/usr/bin
	install -m 0755 toymake $(DESTDIR)/usr/bin/toymake
