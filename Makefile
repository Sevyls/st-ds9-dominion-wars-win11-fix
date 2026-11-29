# Build the ddraw.dll proxy with MinGW-w64 (32-bit).
#   Debian/Ubuntu: apt install gcc-mingw-w64-i686
#   MSYS2:        pacman -S mingw-w64-i686-gcc   (then: make CC=gcc)
CC       = i686-w64-mingw32-gcc
CFLAGS  ?= -O2 -Wall -Wno-unused-function
LDFLAGS ?= -s -shared -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--kill-at
LIBS     = -ldxguid -luser32

dist/ddraw.dll: src/ddraw.c src/ddraw.def
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/ddraw.c src/ddraw.def $(LIBS)

clean:
	rm -f dist/ddraw.dll

.PHONY: clean
