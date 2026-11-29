$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$repo = Split-Path -Parent $PSScriptRoot
$patcher = Join-Path (Join-Path $repo 'patcher') 'DominionWarsFix.ps1'
$root = Join-Path ([System.IO.Path]::GetTempPath()) ("dwfix-test-" + [guid]::NewGuid().ToString('N'))

function Get-Process {
    [CmdletBinding()]
    param([string]$Name)
    if ($Name -ne 'ds9dw') { throw "Unexpected process lookup: $Name" }
}

try {
    $archive = Join-Path $root 'archive'
    $ms = Join-Path $archive 'MS\x86'
    New-Item -ItemType Directory -Path $ms -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $ms 'DDraw.dll') -Value 'test'
    Set-Content -LiteralPath (Join-Path $ms 'D3DImm.dll') -Value 'test'
    Set-Content -LiteralPath (Join-Path $archive 'dgVoodoo.conf') -Value @(
        '[General]', 'ScalingMode = unspecified',
        '[Glide]', 'Resolution = unforced',
        '[DirectX]', 'Resolution = unforced', 'dgVoodooWatermark = true',
        'FastVideoMemoryAccess = false', 'ForceVerticalSync = false'
    )
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = Join-Path $root 'test.zip'
    [System.IO.Compression.ZipFile]::CreateFromDirectory($archive, $zip)

    foreach ($case in @(
        @{ Name = 'default'; Desktop = '800x600'; Resolution = 'unforced'; Args = @{} },
        @{ Name = 'high-resolution'; Desktop = '1600x1200'; Resolution = '2x'; Args = @{ DesktopMode = '1600x1200'; RenderResolution = '2x' } },
        @{ Name = 'custom'; Desktop = 'off'; Resolution = '1600x1200'; Args = @{ DesktopMode = 'off'; RenderResolution = '1600x1200' } }
    )) {
        $game = Join-Path $root $case.Name
        New-Item -ItemType Directory -Path $game | Out-Null
        Set-Content -LiteralPath (Join-Path $game 'ds9dw.exe') -Value 'test'
        $options = $case.Args
        & $patcher -GameDir $game -DgVoodooZip $zip -Force @options
        $conf = Get-Content -LiteralPath (Join-Path $game 'dgVoodoo.conf') -Raw
        $ini = Get-Content -LiteralPath (Join-Path $game 'ddproxy.ini') -Raw
        if ($conf -notmatch "(?ms)^\[DirectX\]\s*Resolution\s*=\s*$($case.Resolution)\s*^dgVoodooWatermark") {
            throw "$($case.Name): DirectX resolution was not set to $($case.Resolution)"
        }
        if ($conf -notmatch '(?ms)^\[General\]\s*ScalingMode\s*=\s*stretched_ar\s*\[Glide\]') {
            throw "$($case.Name): aspect-preserving scaling was not enabled"
        }
        if ($conf -notmatch '(?ms)^\[Glide\]\s*Resolution\s*=\s*unforced\s*\[DirectX\]') {
            throw "$($case.Name): Glide resolution was unexpectedly changed"
        }
        if ($ini -notmatch "(?m)^DesktopMode=$($case.Desktop)\s*$") {
            throw "$($case.Name): desktop mode was not set to $($case.Desktop)"
        }
    }
    $rejected = $false
    try {
        & $patcher -GameDir (Join-Path $root 'default') -DgVoodooZip $zip -Force -RenderResolution '800x600;invalid'
    } catch [System.Management.Automation.ParameterBindingException] {
        $rejected = $true
    }
    if (-not $rejected) { throw 'Invalid rendering resolution was accepted' }
    Write-Host 'Installer resolution tests passed.'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
