# Technical analysis

The analysis was done with the German retail 1.04 version:

- `ds9dw.exe`, 1,316,995 bytes, SHA-1 `0648e0fed347b0f15bfffe08a83352410faeadb5`
- PE timestamp `0x3bb223e5`, image base `0x400000`

Addresses below refer to this build.

## 0. Copy protection: do not patch the executable

The executable has the sections `.cms_t` / `.cms_d` (SecuROM). Almost every API call goes
through a SecuROM dispatcher (`call [0xad22f8]`, 361 call sites), so the import table does not
show which API a call site uses.

A 38-byte patch in `.text` (see section 1) made the game crash on start in "unknown module"
(`0xc0000005`, offset `0x1ab8de5f`). The protection detects the modification and jumps into
garbage.

**Consequence:** all fixes live in a `ddraw.dll` proxy that the unmodified executable loads
(it imports `ddraw.dll` and also calls `LoadLibrary("DDRAW.DLL")`). Data in `.data` may be
changed at runtime.

Observed separately: after the PC has been idle, the game has sometimes crashed in `ntdll`
or exited silently before its first DirectDraw call. On 2026-11-29, several launches also
exited silently after restoring the 800×600 configuration. Windows detected the game disc,
the executable matched the known German 1.04 hash, and the proxy log showed the DLL loading
but no DirectDraw call. After the disc contents were accessed, the next launch succeeded:
the log showed the 800×600 mode switch and the mouse-size correction.

The disc check or drive spin-up is a possible explanation, not a confirmed cause; the log
does not identify why those launches exited. Retrying once does not always work.

## 1. "Problem with driver enumeration."

`gzScreen` (source path `C:\PAN\ObjD3D\ObjD3D\source\gzScreen.cpp`) enumerates DirectDraw
drivers with `DirectDrawEnumerateExA(cb, ctx, 7)` and later copies the selected driver's
description and name into two 40-byte buffers (`this+0x2b0`, `this+0x2d8`):

```
4a8ce4  cmp  ecx, 28h          ; strlen(description) > 40 ?
4a8ce7  jbe  ok
4a8ce9  push "Problem with driver enumeration."
        ... MessageBox ...
        rep movsd               ; copies anyway -> overflow into the next buffer
```

On Windows 10/11 the secondary display driver is reported as e.g.
`NVIDIA GeForce RTX 4070 Ti SUPER\\.\DISPLAY1` (43 characters). The message box steals the
focus, the screen code re-initialises on focus change, and the dialog appears again and
again.

**Fix:** the proxy wraps `DirectDrawEnumerateExA`/`DirectDrawEnumerateA` and passes copies of
both strings, cut to 39 characters, to the game's callback.

## 2. Crash at `ds9dw.exe+0x8a08`

```
408a01  call 4a95b0            ; create texture -> returns NULL
408a06  mov  edi, eax
408a08  mov  [edi+54h], ebx    ; access violation
```

The game has a code path for non-power-of-two textures. Jiří Dvořák's original wrapper first
described it as broken: it computes invalid texture sizes. Modern devices (dgVoodoo and native
Direct3D) do not set `D3DPTEXTURECAPS_POW2`, so the game takes that path. Texture creation
fails and the result is used without a NULL check.

**Fix:** the proxy hooks `QueryInterface` of the DirectDraw objects. For `IDirect3D`/`2`/`3`
it hooks `EnumDevices`, `FindDevice` and `CreateDevice`, and for `IDirect3DDevice2`/`3` it
hooks `GetCaps`. In every `D3DDEVICEDESC` it sets `D3DPTEXTURECAPS_POW2` and clears
`D3DPTEXTURECAPS_NONPOW2CONDITIONAL` (triangle and line caps). This is the same effect as
DDrawCompat's `CapsPatches = D3DDEVICEDESC.dpcTriCaps.dwTextureCaps|=0x2`.

## 3. Mouse stuck in the top-left corner

The game does not use DirectInput: there is no `dinput.dll` import, and the `NODINPUT`
option (environment variable `BOLTW32OPT`, flag `0x10` in `[0xa3875c]`) is parsed but never
tested. The mouse comes from `WM_MOUSEMOVE`.

The window procedure (`433705 cmp esi, 200h`) calls `49e4c0(x, y)`:

```
49e50a  dx = x - ref_x                  ; ref = [4ebb04]/[4ebb06]
        dy = y - ref_y
        [aba062] += dx                  ; accumulated relative movement
        [aba060] += dy
49e52e  mov  ax, [aba0c4]               ; stored screen width
        mov  cx, [aba0c6]               ; stored screen height
        shr  ax, 1 / shr cx, 1          ; ref = screen size / 2
        if ([4ebafc] & 2) SetCursorPos(ref_x, ref_y)
```

The game works in relative mode: it re-centres the system cursor after every movement and
uses the distance from the centre. The screen size `[aba0c4]/[aba0c6]` is written once at
`429875` (`GetSystemMetrics(SM_CXSCREEN/SM_CYSCREEN)` through a pointer in `.rdata`). That
happens **before** DirectDraw switches the display to 800×600.

With a 3840×2160 desktop the centre is (1920,1080). On the 800×600 screen `SetCursorPos`
clamps that to (799,599), and every message reports `799 - 1920 = -1121`. The accumulated
position runs to the minimum: the cursor sticks top-left. Logged with a `WH_GETMESSAGE` hook:

```
client=800x600  WM_MOUSEMOVE lp=(400,300) (402,299) (405,297) (799,592) (799,586) ... (799,599) (799,599) ...
```

The same happened on Windows 7 with any desktop larger than 800×600. Changing the desktop to
800×600 or 1280×960 at the first DirectDraw call is too late, because the size has already
been stored.

**Fix:** a proxy thread keeps `[aba0c4]/[aba0c6]` equal to the current
`GetSystemMetrics(SM_CXSCREEN/SM_CYSCREEN)` (checked every 50 ms). The addresses are not
hard-coded. The thread searches the executable sections for the handler:

```
66 A1 ?? ?? ?? ??        mov ax, [w]
66 8B 0D ?? ?? ?? ??     mov cx, [w+2]
8A 15 ?? ?? ?? ??        mov dl, [flags]
66 D1 E8 66 D1 E9        shr ax,1 / shr cx,1
```

If the handler is not found, the fix is skipped and `ddproxy.log` says so.

## 4. Desktop resolution and DPI

- `DesktopMode` (default 800×600): `ChangeDisplaySettings(..., CDS_FULLSCREEN)` at the first
  DirectDraw call. Windows restores the original mode when the process exits. With this,
  window, screen and game coordinates are identical (800×600). Several reports say the game
  does not start or misbehaves with desktops wider than about 1600 pixels.
- `DpiAware`: `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)` in `DllMain`, before the
  game creates its window. This avoids coordinate virtualization on scaled 4K desktops.

## 5. dgVoodoo2 settings

The patcher downloads dgVoodoo2 2.87.5 (SHA-256 `5ffde692…0850`) and changes these settings
in `dgVoodoo.conf`:

| Section | Key | Value |
|---|---|---|
| General | ScalingMode | `stretched_ar` |
| DirectX | Resolution | `unforced` |
| DirectX | dgVoodooWatermark | `false` |
| DirectX | FastVideoMemoryAccess | `true` |
| DirectX | ForceVerticalSync | `true` |

dgVoodoo's `DDraw.dll` is installed as `dgddraw.dll` and loaded by the proxy.
`ScalingMode = unspecified` (real mode change by dgVoodoo) made the game exit during startup
in a test.

Experiments requesting `2x` DirectX rendering (1600×1200 for an 800×600 game mode) caused
the mouse to stick in a corner both with the desktop unchanged and with a 1600×1200 desktop.
In the latter test the proxy log confirmed that the mode change succeeded, the handler was
found, and the stored screen size was updated to 1600×1200. These observations do not yet
identify the coordinate mismatch. Higher-resolution settings remain available for testing;
the installer defaults to the previous 800×600 desktop and unforced rendering.
An additional test using an 800×600 desktop with `2x` rendering failed to start twice;
the proxy log stopped before the first DirectDraw call, so it does not establish whether
the rendering setting caused the startup failure. These tests used a 3840×2160 desktop;
they do not establish behavior on a 16:10 display.

## Things that did not help

| Attempt | Result |
|---|---|
| hex-patching `ds9dw.exe` | SecuROM crash |
| `BOLTW32OPT=NODINPUT` | option is never evaluated |
| desktop 1280×960 / 800×600 alone | screen size already stored, mouse still stuck |
| DPI awareness alone | mouse still stuck |
| Windows `ddraw.dll` instead of dgVoodoo | same texture crash (fixed by `Pow2Textures`); not tested further |
