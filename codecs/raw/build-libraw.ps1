# SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
# Offline build with PowerShell 7, CMake, Ninja and WinLibs MinGW-w64.
param(
    [string]$Workspace = (Join-Path $PWD 'raw-dependency'),
    [string]$Archive,
    [ValidateRange(1,2)][int]$Jobs = 2
)
$ErrorActionPreference = 'Stop'
if (!$Archive) {
    $Archive = Join-Path $PSScriptRoot 'licenses/LibRaw-0.22.3.tar.gz'
    if (!(Test-Path -LiteralPath $Archive)) {
        $Archive = Join-Path $PSScriptRoot 'LibRaw-0.22.3.tar.gz'
    }
}
$hash = '789F3C33466210A1A0907F747A97C715D21BBF4AF712F257FCBBD90111B227E4'
if ((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne $hash) {
    throw "Incorrect LibRaw archive. Expected SHA256 $hash"
}
$root = (New-Item -ItemType Directory -Force -Path $Workspace).FullName
& tar.exe xf $Archive -C $root
if ($LASTEXITCODE) {throw 'Could not extract LibRaw'}
$source = (Join-Path $root 'LibRaw-0.22.3').Replace('\','/')
$prefix = Join-Path $root prefix
$build = Join-Path $root build
& cmake -S "$PSScriptRoot/dependency" -B $build -G Ninja "-DLIBRAW_ROOT=$source" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix"
if ($LASTEXITCODE) {throw 'Could not configure LibRaw'}
& cmake --build $build --target install --parallel $Jobs
if ($LASTEXITCODE) {throw 'Could not build LibRaw'}
Write-Host "AstraView CMake argument -DASTRA_RAW_PREFIX=$prefix"
