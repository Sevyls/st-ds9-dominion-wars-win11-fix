# Star Trek: Deep Space Nine – Dominion Wars on Windows 10/11

A small, reversible fix that makes the 2001 retail version of *Star Trek: Deep Space Nine –
Dominion Wars* (Gizmo Games / Simon & Schuster / PAN Interactive) run on Windows 10 and 11.

It consists of a `ddraw.dll` proxy and a PowerShell patcher. The patcher installs the proxy
together with [dgVoodoo2](https://github.com/dege-diosg/dgVoodoo2). **The game executable is
not modified.**

| Problem on Windows 10/11 | Cause | Fix |
|---|---|---|
| `Problem with driver enumeration.` loops forever | driver names longer than the game's 40-byte buffers | proxy shortens names to 39 characters |
| crash (`0xc0000005` at `ds9dw.exe+0x8a08`) after the driver check | broken non-power-of-two texture code path | proxy reports power-of-two-only textures |
| mouse stuck in the top-left corner (or very slow) | game uses a stale screen size to re-centre the cursor | proxy keeps the stored screen size in sync |
| 4K / scaled desktops | DPI virtualization, desktop far larger than 800×600 | proxy is DPI-aware and switches the desktop to 800×600 while the game runs |

Details: [docs/ANALYSIS.md](docs/ANALYSIS.md)

## Requirements

- Windows 10 or 11 (64-bit)
- the original game CD (the copy protection checks it on every start)
- the game installed and patched to **1.04** with the official patch for your language
  (US `ds9dw1to4.exe`, European English `dw104e.exe`, German `dw104g.exe`,
  e.g. from [TrekCore](https://gaming.trekcore.com/dominionwars/downloads.html))
- an **unmodified** `ds9dw.exe` (not hex-edited for the old `ddra2.dll` wrapper)
- internet access during installation (dgVoodoo2 is downloaded and its checksum verified),
  or a local dgVoodoo2 2.87.5 zip

Tested with: German retail version 1.04, Windows 11, NVIDIA RTX 4070 Ti SUPER, 4K desktop.

## Installation

1. Quit the game.
2. Download or clone this repository.
3. Double-click **`Install.cmd`**, or pass the game folder:

   ```bat
   Install.cmd "C:\Spiele\DominionWars"
   ```

   PowerShell directly:

   ```powershell
   powershell -ExecutionPolicy Bypass -File patcher\DominionWarsFix.ps1 -GameDir "C:\Spiele\DominionWars"
   ```

4. Start `ds9dw.exe` with the CD in the drive.

On a successful installation, the patcher reports `checksum ok`, backs up existing files,
lists the installed files, and prints `Done.` This confirms installation, not that the game
has started successfully. If an older checkout reports that `Get-FileHash` is not recognized,
update to the latest version and rerun the installer; the patcher now uses .NET for hashing.

> **First start after a pause:** if nothing happens or the game crashes immediately
> (`ntdll.dll`, before any graphics), start it a second time. The SecuROM disc check fails
> sometimes while the drive is spinning up. Make sure no `ds9dw.exe` is still running in Task
> Manager; the game only runs once.

### Patcher options

| Option | Meaning |
|---|---|
| `-GameDir <folder>` | folder containing `ds9dw.exe` (otherwise auto-detect / folder dialog) |
| `-DgVoodooZip <zip>` | use a local dgVoodoo2 zip instead of downloading |
| `-DesktopMode 800x600` | desktop resolution while playing (`off` keeps the desktop) |
| `-Uninstall` | remove the fix and restore the state before the first installation |
| `-Force` | continue despite a modified `ds9dw.exe` or a different dgVoodoo zip |

## Uninstall

```bat
Uninstall.cmd "C:\Spiele\DominionWars"
```

The patcher keeps a backup of every file it replaces in `_dwfix_backup\<timestamp>\`.

## Files installed into the game folder

| File | Source | Purpose |
|---|---|---|
| `DDraw.dll` | this repository (`dist/ddraw.dll`) | compatibility proxy |
| `ddproxy.ini` | patcher | proxy settings |
| `dgddraw.dll` | dgVoodoo2 `MS\x86\DDraw.dll` | DirectDraw/Direct3D implementation |
| `D3DImm.dll` | dgVoodoo2 `MS\x86\D3DImm.dll` | Direct3D immediate mode |
| `dgVoodoo.conf` | dgVoodoo2, adjusted | stretched with aspect ratio, no watermark, vsync, fast video memory access |
| `dgVoodooCpl.exe` | dgVoodoo2 | dgVoodoo control panel |
| `ddproxy.log` | written at runtime | diagnostics, recreated on every start |

## `ddproxy.ini`

```ini
[ddproxy]
Backend=dgddraw.dll       ; or "system" for the Windows ddraw.dll
DesktopMode=800x600       ; desktop while playing, "off" = unchanged
TruncateDriverNames=1
Pow2Textures=1
MouseFix=1
DpiAware=1
Log=1
```

## Building

The prebuilt proxy is in `dist/ddraw.dll`. Build the 32-bit DLL with either of the following
toolchains.

### MinGW-w64

Linux/Debian:

```sh
sudo apt install gcc-mingw-w64-i686 make
make CC=i686-w64-mingw32-gcc
```

Windows with MSYS2, in the **MINGW32** shell:

```sh
pacman -S mingw-w64-i686-gcc make
make CC=gcc
```

With a standalone 32-bit MinGW-w64 installation, open a normal terminal and invoke it
directly, or add its `bin` directory to `PATH` and run `make CC=i686-w64-mingw32-gcc`
with GNU Make. Check the compiler target with `gcc -dumpmachine`: an
`x86_64-w64-mingw32` compiler alone does not establish that the 32-bit toolchain is
available. Use an i686 compiler for this DLL.

```bat
i686-w64-mingw32-gcc -O2 -Wall -Wno-unused-function -s -shared -static-libgcc ^
  -Wl,--enable-stdcall-fixup -Wl,--kill-at ^
  -o dist\ddraw.dll src\ddraw.c src\ddraw.def -ldxguid -luser32
```

### Microsoft Visual C++

Open an **x86 Native Tools Command Prompt for VS**, change to the repository root, and run:

```bat
cl /nologo /c /MT /O2 /W3 /D_CRT_SECURE_NO_WARNINGS src\ddraw.c /Foddraw.obj
link /nologo /DLL /MACHINE:X86 /DEF:src\ddraw-msvc.def /OUT:dist\ddraw.dll ^
  ddraw.obj kernel32.lib user32.lib dxguid.lib
del ddraw.obj dist\ddraw.lib dist\ddraw.exp
```

The `make msvc` target is also available when GNU Make and `rm` are on `PATH`.

## Known limitations

- Tested only with the German 1.04 executable. The other fixes do not depend on the game
  version. The mouse fix searches for the game's mouse handler and disables itself (see
  `ddproxy.log`) if it cannot find it.
- Multiplayer (GameSpy is offline) is untested.
- Alt+Tab is untested.
- The game still renders at 800×600; dgVoodoo scales the image.

## Credits

- [dgVoodoo2](https://github.com/dege-diosg/dgVoodoo2) by Dégé, downloaded at install time and
  not redistributed here
- Jiří Dvořák (Komat), whose original Dominion Wars wrapper first identified the
  non-power-of-two texture problem
- the [dxwrapper discussion #294](https://github.com/elishacloud/dxwrapper/discussions/294) and
  [AsusFarstrider/dominion-wars-modern](https://github.com/AsusFarstrider/dominion-wars-modern)
  for background on the game's issues

This repository contains no game files. *Star Trek* and *Deep Space Nine* are trademarks of
CBS Studios / Paramount. This project is not affiliated with them.

## License

MIT © 2026 Michael Auß. See [LICENSE](LICENSE).
