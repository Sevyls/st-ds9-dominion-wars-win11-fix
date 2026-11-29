<#
.SYNOPSIS
    Installs (or removes) the Windows 10/11 compatibility fix for
    Star Trek: Deep Space Nine - Dominion Wars.

.DESCRIPTION
    - downloads dgVoodoo2 (or uses a local zip) and verifies its checksum
    - installs dgVoodoo's DirectDraw as dgddraw.dll plus D3DImm.dll and a tuned dgVoodoo.conf
    - installs the ddraw.dll proxy (driver-name, texture, mouse and desktop-mode fixes)
    - writes ddproxy.ini
    - backs up every file it replaces; -Uninstall restores the backup
    The game executable (ds9dw.exe) is never modified.

.PARAMETER GameDir
    Folder that contains ds9dw.exe. If omitted, the patcher looks next to itself, in the
    usual install folders and finally asks with a folder dialog.

.PARAMETER DgVoodooZip
    Use a local dgVoodoo2 zip instead of downloading it.

.PARAMETER DesktopMode
    Desktop resolution while the game runs (default 800x600, "off" to keep the desktop).

.PARAMETER RenderResolution
    dgVoodoo DirectX rendering resolution: unforced, a scale factor such as 2x, or a
    resolution such as 1600x1200 (default unforced).

.PARAMETER Uninstall
    Remove the fix and restore the files from the most recent backup.

.EXAMPLE
    .\DominionWarsFix.ps1 -GameDir "C:\Spiele\DominionWars"
.EXAMPLE
    .\DominionWarsFix.ps1 -GameDir "C:\Spiele\DominionWars" -Uninstall
#>
[CmdletBinding()]
param(
    [string]$GameDir,
    [string]$DgVoodooZip,
    [string]$DesktopMode = '800x600',
    [ValidatePattern('^(unforced|[1-9][0-9]*x|[1-9][0-9]*x[1-9][0-9]*)$')]
    [string]$RenderResolution = 'unforced',
    [switch]$Uninstall,
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$FixVersion      = '1.0.2'
$DgVoodooVersion = '2.87.5'
$DgVoodooUrl     = 'https://github.com/dege-diosg/dgVoodoo2/releases/download/v2.87.5/dgVoodoo2_87_5.zip'
$DgVoodooSha256  = '5ffde6927f7355ca3fdd5d785b581256a8e6539fa13e395a891ade6ba1040850'

# ds9dw.exe builds the fix has been tested with (SHA-1)
$KnownExes = @{
    '0648e0fed347b0f15bfffe08a83352410faeadb5' = 'German retail 1.04 (PAN Interactive)'
}

# files the fix installs or replaces
$ManagedFiles = @('DDraw.dll', 'dgddraw.dll', 'D3DImm.dll', 'dgVoodoo.conf', 'dgVoodooCpl.exe', 'ddproxy.ini')

$RepoRoot  = Split-Path -Parent $PSScriptRoot
$ProxyDll  = Join-Path (Join-Path $RepoRoot 'dist') 'ddraw.dll'
$BackupDir = '_dwfix_backup'

function Write-Step($msg) { Write-Host "==> $msg" -ForegroundColor Cyan }
function Write-Ok($msg)   { Write-Host "    $msg" -ForegroundColor Green }
function Write-Warn2($msg){ Write-Host "    $msg" -ForegroundColor Yellow }

function Find-GameDir {
    $candidates = @(
        $RepoRoot,
        (Get-Location).Path,
        'C:\Spiele\DominionWars',
        'C:\Games\Dominion Wars',
        "${env:ProgramFiles(x86)}\Simon & Schuster Interactive\Dominion Wars",
        "${env:ProgramFiles(x86)}\Dominion Wars",
        "$env:LOCALAPPDATA\Dominion Wars"
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path (Join-Path $c 'ds9dw.exe'))) { return (Resolve-Path $c).Path }
    }
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
        $dlg.Description = 'Select the Dominion Wars folder (the one containing ds9dw.exe)'
        if ($dlg.ShowDialog() -eq 'OK') { return $dlg.SelectedPath }
    } catch { }
    return $null
}

function Get-FileHashFallback($path, $algorithm) {
    $stream = [System.IO.File]::OpenRead($path)
    try {
        $provider = switch ($algorithm) {
            'SHA1'   { [System.Security.Cryptography.SHA1]::Create() }
            'SHA256' { [System.Security.Cryptography.SHA256]::Create() }
            default  { throw "Unsupported hash algorithm: $algorithm" }
        }
        try {
            $hash = $provider.ComputeHash($stream)
            return ([System.BitConverter]::ToString($hash)).Replace('-', '').ToLowerInvariant()
        } finally {
            $provider.Dispose()
        }
    } finally {
        $stream.Dispose()
    }
}

function Get-Sha1($path) { Get-FileHashFallback $path 'SHA1' }
function Get-Sha256($path) { Get-FileHashFallback $path 'SHA256' }

function Set-ConfValue([string[]]$lines, [string]$section, [string]$key, [string]$value) {
    $inSection = $false
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $l = $lines[$i]
        if ($l -match '^\s*\[(.+)\]\s*$') { $inSection = ($Matches[1] -eq $section); continue }
        if ($inSection -and $l -match "^(\s*$([regex]::Escape($key))\s*=\s*)(.*)$") {
            $lines[$i] = $Matches[1] + $value
            return ,$lines
        }
    }
    throw "dgVoodoo.conf: key [$section] $key not found"
}

function Assert-GameNotRunning {
    $p = Get-Process -Name 'ds9dw' -ErrorAction SilentlyContinue
    if ($p) { throw 'Dominion Wars (ds9dw.exe) is running. Quit the game first.' }
}

# --------------------------------------------------------------------------------------------

if (-not $GameDir) { $GameDir = Find-GameDir }
if (-not $GameDir -or -not (Test-Path (Join-Path $GameDir 'ds9dw.exe'))) {
    throw 'ds9dw.exe not found. Pass the game folder with -GameDir "<folder>".'
}
$GameDir = (Resolve-Path $GameDir).Path
Write-Host "Dominion Wars Windows 10/11 fix $FixVersion"
Write-Host "Game folder: $GameDir"
Assert-GameNotRunning

# ---------------------------------------------------------------------------- uninstall
if ($Uninstall) {
    # the oldest backup holds the state before the fix was installed for the first time
    $root = Join-Path $GameDir $BackupDir
    $oldest = $null
    if (Test-Path $root) { $oldest = Get-ChildItem $root -Directory | Sort-Object Name | Select-Object -First 1 }

    Write-Step 'Removing fix files'
    foreach ($f in $ManagedFiles + @('ddproxy.log')) {
        $p = Join-Path $GameDir $f
        if (Test-Path $p) { Remove-Item -LiteralPath $p -Force; Write-Ok "removed $f" }
    }
    if ($oldest) {
        Write-Step "Restoring backup $($oldest.Name)"
        foreach ($b in Get-ChildItem $oldest.FullName -File | Where-Object { $_.Name -ne 'manifest.txt' }) {
            Copy-Item -LiteralPath $b.FullName -Destination (Join-Path $GameDir $b.Name) -Force
            Write-Ok "restored $($b.Name)"
        }
    }
    Write-Host 'Fix removed.' -ForegroundColor Green
    return
}

# ---------------------------------------------------------------------------- checks
Write-Step 'Checking game executable'
$exe = Join-Path $GameDir 'ds9dw.exe'
$sha1 = Get-Sha1 $exe
if ($KnownExes.ContainsKey($sha1)) {
    Write-Ok "ds9dw.exe: $($KnownExes[$sha1])"
} else {
    Write-Warn2 "ds9dw.exe ($sha1) is not a tested version."
    Write-Warn2 'The driver-name, texture and desktop fixes are version independent; the mouse fix'
    Write-Warn2 'searches for the mouse handler and disables itself if it cannot find it.'
    Write-Warn2 'Patch the game to 1.04 with the official patch for your language first.'
}
$exeText = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($exe))
if ($exeText -match 'ddra2\.dll' -or $exeText -match 'DDRA2\.DLL') {
    Write-Warn2 'ds9dw.exe was hex-edited to load ddra2.dll (old wrapper fix). This fix needs the'
    Write-Warn2 'unmodified executable that loads ddraw.dll. Restore the original ds9dw.exe.'
    if (-not $Force) { throw 'Modified ds9dw.exe detected (use -Force to continue anyway).' }
}

if (-not (Test-Path $ProxyDll)) { throw "Proxy DLL not found: $ProxyDll (build it with 'make')." }

# ---------------------------------------------------------------------------- dgVoodoo
Write-Step "Getting dgVoodoo2 $DgVoodooVersion"
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("dwfix_" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    if ($DgVoodooZip) {
        $zip = (Resolve-Path $DgVoodooZip).Path
        Write-Ok "using $zip"
    } else {
        $zip = Join-Path $tmp 'dgVoodoo2.zip'
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -Uri $DgVoodooUrl -OutFile $zip -UseBasicParsing
        Write-Ok "downloaded $DgVoodooUrl"
    }
    $hash = Get-Sha256 $zip
    if ($hash -ne $DgVoodooSha256) {
        if ($DgVoodooZip -and $Force) { Write-Warn2 "dgVoodoo zip checksum differs ($hash), continuing (-Force)" }
        else { throw "dgVoodoo zip checksum mismatch: $hash" }
    } else { Write-Ok 'checksum ok' }

    $ex = Join-Path $tmp 'x'
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $ex)
    $msDir = Join-Path (Join-Path $ex 'MS') 'x86'
    foreach ($f in @('DDraw.dll', 'D3DImm.dll')) {
        if (-not (Test-Path (Join-Path $msDir $f))) { throw "dgVoodoo zip: MS\x86\$f missing" }
    }

    # ------------------------------------------------------------------------ backup
    Write-Step 'Backing up existing files'
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    $sequence = 0
    while (Test-Path (Join-Path (Join-Path $GameDir $BackupDir) $stamp)) {
        $sequence++
        $stamp = "$(Get-Date -Format 'yyyyMMdd-HHmmss-fff')-$sequence"
    }
    $bdir = Join-Path (Join-Path $GameDir $BackupDir) $stamp
    # a backup folder is written on every run (even if empty) so that -Uninstall can always
    # return to the state before the first installation (= the oldest backup)
    New-Item -ItemType Directory -Path $bdir -Force | Out-Null
    $saved = @()
    foreach ($f in $ManagedFiles) {
        $p = Join-Path $GameDir $f
        if (Test-Path $p) { Copy-Item -LiteralPath $p -Destination $bdir -Force; $saved += $f }
    }
    Set-Content -LiteralPath (Join-Path $bdir 'manifest.txt') -Encoding ASCII -Value (@("Dominion Wars fix $FixVersion backup $stamp", 'Files present before installation:') + $saved)
    Write-Ok "$($saved.Count) file(s) saved to $BackupDir\$stamp"

    # ------------------------------------------------------------------------ install
    Write-Step 'Installing files'
    Copy-Item -LiteralPath (Join-Path $msDir 'DDraw.dll')  -Destination (Join-Path $GameDir 'dgddraw.dll') -Force
    Write-Ok 'dgddraw.dll      (dgVoodoo DirectDraw)'
    Copy-Item -LiteralPath (Join-Path $msDir 'D3DImm.dll') -Destination (Join-Path $GameDir 'D3DImm.dll')  -Force
    Write-Ok 'D3DImm.dll       (dgVoodoo Direct3D)'
    $cpl = Join-Path $ex 'dgVoodooCpl.exe'
    if (Test-Path $cpl) { Copy-Item -LiteralPath $cpl -Destination $GameDir -Force; Write-Ok 'dgVoodooCpl.exe  (dgVoodoo control panel)' }

    $conf = [string[]](Get-Content -LiteralPath (Join-Path $ex 'dgVoodoo.conf'))
    $conf = Set-ConfValue $conf 'General' 'ScalingMode'           'stretched_ar'
    $conf = Set-ConfValue $conf 'DirectX' 'Resolution'           $RenderResolution
    $conf = Set-ConfValue $conf 'DirectX' 'dgVoodooWatermark'     'false'
    $conf = Set-ConfValue $conf 'DirectX' 'FastVideoMemoryAccess' 'true'
    $conf = Set-ConfValue $conf 'DirectX' 'ForceVerticalSync'     'true'
    Set-Content -LiteralPath (Join-Path $GameDir 'dgVoodoo.conf') -Value $conf -Encoding ASCII
    Write-Ok "dgVoodoo.conf    (resolution $RenderResolution, aspect ratio preserved, no watermark, vsync)"

    Copy-Item -LiteralPath $ProxyDll -Destination (Join-Path $GameDir 'DDraw.dll') -Force
    Write-Ok 'DDraw.dll        (compatibility proxy)'

    $ini = @"
; Dominion Wars compatibility proxy - settings
[ddproxy]
; DirectDraw implementation: dgddraw.dll (dgVoodoo2) or "system" (Windows ddraw.dll)
Backend=dgddraw.dll
; desktop resolution while the game runs (restored on exit), "off" to keep the desktop
DesktopMode=$DesktopMode
; shorten DirectDraw driver names to 39 characters ("Problem with driver enumeration.")
TruncateDriverNames=1
; report power-of-two-only textures (crash at start on modern GPUs)
Pow2Textures=1
; keep the game's stored screen size in sync (mouse stuck in the top-left corner)
MouseFix=1
; disable DPI virtualization (4K / scaled desktops)
DpiAware=1
; write ddproxy.log next to the game
Log=1
"@
    Set-Content -LiteralPath (Join-Path $GameDir 'ddproxy.ini') -Value $ini -Encoding ASCII
    Write-Ok 'ddproxy.ini      (proxy settings)'
}
finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host ''
Write-Host 'Done. Start ds9dw.exe with the game CD in the drive.' -ForegroundColor Green
Write-Host 'If the first start after a pause does nothing or crashes, start it a second time'
Write-Host '(the SecuROM disc check sometimes fails while the drive spins up).'
