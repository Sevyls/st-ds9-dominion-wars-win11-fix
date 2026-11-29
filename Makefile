# Build the 32-bit ddraw.dll proxy.
#
# MinGW-w64 (default):
#   Linux/Debian: apt install gcc-mingw-w64-i686 make
#   Windows/MSYS2: pacman -S mingw-w64-i686-gcc make
#   Windows/standalone: add the 32-bit MinGW-w64 bin directory to PATH
#
# MSVC: open "x86 Native Tools Command Prompt", then run:
#   make msvc

CC       ?= i686-w64-mingw32-gcc
CFLAGS   ?= -O2 -Wall -Wno-unused-function
LDFLAGS  ?= -s -shared -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--kill-at
LIBS     ?= -ldxguid -luser32

.PHONY: all mingw msvc clean

all: mingw

mingw: dist/ddraw.dll

dist/ddraw.dll: src/ddraw.c src/ddraw.def
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/ddraw.c src/ddraw.def $(LIBS)

msvc:
	cl /nologo /c /MT /O2 /W3 /D_CRT_SECURE_NO_WARNINGS src/ddraw.c /Foddraw.obj
	link /nologo /DLL /MACHINE:X86 /DEF:src/ddraw-msvc.def /OUT:dist/ddraw.dll ddraw.obj kernel32.lib user32.lib dxguid.lib
	rm -f ddraw.obj dist/ddraw.lib dist/ddraw.exp

clean:
	rm -f dist/ddraw.dll ddraw.obj dist/ddraw.lib dist/ddraw.exp
