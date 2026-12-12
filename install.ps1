# Versioned, per-user install. Run under the current PowerShell security policy.
[CmdletBinding()]
param(
    [ValidateSet('Install','Verify','Uninstall')][string]$Action = 'Install',
    [string]$From,
    [string]$Root = $(if ($env:COMPOSITOR_HOME) { $env:COMPOSITOR_HOME } else { Join-Path $env:LOCALAPPDATA 'Compositor-Agent' })
)
$ErrorActionPreference = 'Stop'
$version = '2.0.0-beta.1'
$asset = "Compositor-Agent-$version-windows-x64.zip"
$base = "https://github.com/Asterracy/Compositor-Agent/releases/download/v$version"
if ($env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { throw 'Use 64-bit PowerShell on Windows x64.' }
if ($Root -notmatch '^[a-zA-Z]:[\\/]') { throw 'Use an absolute local installation directory.' }
$Root = [IO.Path]::GetFullPath($Root)
$dest = Join-Path $Root $version
function Assert-PlainDirectory([string]$Path) {
    if ((Test-Path -LiteralPath $Path) -and ((Get-Item -Force -LiteralPath $Path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Refusing a linked installation directory.'
    }
}
function Test-CompositorPackage([string]$Path) {
    Assert-PlainDirectory $Path
    $cli = Join-Path $Path 'compositor.exe'
    if (!(Test-Path -LiteralPath (Join-Path $Path 'inventory.json') -PathType Leaf)) { throw 'Missing package inventory.' }
    $report = & $cli verify
    if ($LASTEXITCODE -ne 0 -or ($report | ConvertFrom-Json).version -ne $version) { throw "Verification failed. $report" }
    Write-Output $report
}
Assert-PlainDirectory $Root
[void][IO.Directory]::CreateDirectory($Root)
$lock = [IO.FileStream]::new((Join-Path $Root ".$version.lock"), 'OpenOrCreate', 'ReadWrite', 'None', 4096, 'DeleteOnClose')
$stage = $null
try {
    if ($Action -eq 'Verify') { Test-CompositorPackage $dest; return }
    $stage = Join-Path $Root ('.staging.' + [guid]::NewGuid().ToString('N'))
    [void](New-Item -ItemType Directory -Path $stage)
    if ($Action -eq 'Uninstall') {
        Test-CompositorPackage $dest
        [IO.Directory]::Move($dest, (Join-Path $stage 'retired'))
        Write-Output "Removed $dest"
        return
    }
    if (Test-Path -LiteralPath $dest) { throw 'Already installed. Use Verify or select another Root.' }
    foreach ($name in @('SHA256SUMS',$asset)) {
        $target = Join-Path $stage $name
        if ($From) { Copy-Item -LiteralPath (Join-Path $From $name) -Destination $target }
        else { Invoke-WebRequest -UseBasicParsing -Uri "$base/$name" -OutFile $target }
    }
    $zip = Join-Path $stage $asset
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash
    $matchesForFile = @(Get-Content -LiteralPath (Join-Path $stage 'SHA256SUMS') | Where-Object { $_ -eq "$hash  $asset" })
    if ($matchesForFile.Count -ne 1) { throw 'SHA-256 mismatch.' }
    $package = Join-Path $stage 'package'
    Expand-Archive -LiteralPath $zip -DestinationPath $package
    Test-CompositorPackage $package
    & (Join-Path $package 'compositor.exe') doctor
    if ($LASTEXITCODE -ne 0) { throw 'Render self-test failed.' }
    [IO.Directory]::Move($package, $dest)
    Write-Output "Installed $dest\compositor.exe"
} finally {
    try { if ($stage -and (Test-Path -LiteralPath $stage)) { Remove-Item -LiteralPath $stage -Recurse -Force } }
    finally { $lock.Dispose() }
}
