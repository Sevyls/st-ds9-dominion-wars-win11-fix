# Changelog

## Unreleased

- Add an experimental `-RenderResolution` option while retaining the existing defaults.
  Document the mouse regression observed with a native desktop and 2x rendering.
- Document silent startup observations and the successful retry after accessing the game disc.

## 1.0.2 - 2026-11-29

- Use .NET for executable SHA-1 and dgVoodoo SHA-256 verification instead of `Get-FileHash`,
  fixing installation when the cmdlet is unavailable.
- Use .NET for zip extraction instead of `Expand-Archive`.
- Document successful installation output and MinGW-w64 and Microsoft Visual C++ build methods.
- The proxy DLL is unchanged from 1.0.1.

## 1.0.1 - 2026-11-29

- Prevent reinstall backups from overwriting an existing backup when runs occur within the same millisecond
- Validate both Direct3D triangle and line texture capability structures before patching their descriptors

## 1.0.0 – 2026-11-29

- `ddraw.dll` proxy: driver name truncation, power-of-two texture caps, mouse fix
  (pattern scan for the stored screen size), desktop mode switch, DPI awareness, logging
- PowerShell patcher with dgVoodoo2 2.87.5 download + checksum, backup and uninstall
- documentation of the analysis
