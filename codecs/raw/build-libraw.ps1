# SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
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
$licenses = Split-Path -Parent (Resolve-Path -LiteralPath $Archive).Path
$archives = [ordered]@{
    'jpegsrc.v10.tar.gz' = '8B9EAA13242690EBD03E1728AB1EDF97A81A78ED6E83624D493655F31AC95AB5'
    'zlib-1.4.tar.xz' = '4F11C512053D7BAB8D9E9B89BDE3575ADD3E4C50A383B42EF6CB837035FC5A7C'
}
foreach ($entry in $archives.GetEnumerator()) {
    $sourceArchive = Join-Path $licenses $entry.Key
    if ((Get-FileHash -LiteralPath $sourceArchive -Algorithm SHA256).Hash -ne $entry.Value) {
        throw "Incorrect archive $($entry.Key). Expected SHA256 $($entry.Value)"
    }
    & tar.exe xf $sourceArchive -C $root
    if ($LASTEXITCODE) {throw "Could not extract $sourceArchive"}
}
$source = (Join-Path $root 'LibRaw-0.22.3').Replace('\','/')
$prefix = Join-Path $root prefix
$build = Join-Path $root build
& cmake -S "$PSScriptRoot/dependency" -B $build -G Ninja "-DLIBRAW_ROOT=$source" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix"
if ($LASTEXITCODE) {throw 'Could not configure LibRaw'}
& cmake --build $build --target install --parallel $Jobs
if ($LASTEXITCODE) {throw 'Could not build LibRaw'}
& "$PSScriptRoot/dependency/build-jxl.ps1" -Sources "$licenses/jxl" -Workspace $root -Jobs $Jobs
Write-Host "AstraView CMake argument -DASTRA_RAW_PREFIX=$prefix"
