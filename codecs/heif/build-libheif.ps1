# SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
# Offline rebuild of the shared libheif decoder, using the same shared
# libde265 as AstraBpg. Run under PowerShell 7 with MinGW, CMake and Ninja.
param(
    [Parameter(Mandatory)][string]$De265Prefix,
    [string]$Workspace = (Join-Path $PWD 'heif-dependency'),
    [string]$Archive,
    [ValidateRange(1,2)][int]$Jobs = 2
)
$ErrorActionPreference = 'Stop'
if (!$Archive) {
    $Archive = Join-Path $PSScriptRoot 'licenses/libheif-1.23.7.tar.gz'
    if (!(Test-Path -LiteralPath $Archive)) {
        $Archive = Join-Path $PSScriptRoot 'libheif-1.23.7.tar.gz'
    }
}
$sha256 = 'F7483E818503EA6224C8863E4A56AC02C7089021A98472C811C12AA19FAF2475'
if ((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne $sha256) {
    throw "Unexpected libheif archive, expected SHA256 $sha256"
}
$root = (New-Item -ItemType Directory -Force -Path $Workspace).FullName
$dep = (Resolve-Path -LiteralPath $De265Prefix).Path
foreach ($name in 'include/libde265/de265.h','lib/libde265.dll.a','bin/libde265.dll') {
    if (!(Test-Path -LiteralPath (Join-Path $dep $name))) {throw "Missing $name under $dep"}
}
$src = Join-Path $root 'libheif-1.23.7'
$build = Join-Path $root build
$prefix = Join-Path $root prefix
& tar.exe xf $Archive -C $root
if ($LASTEXITCODE) {throw 'Failed to extract libheif'}
$options = @(
    '-G','Ninja','-DCMAKE_BUILD_TYPE=Release',"-DCMAKE_INSTALL_PREFIX=$prefix",
    '-DBUILD_SHARED_LIBS=ON','-DENABLE_PLUGIN_LOADING=OFF','-DWITH_LIBDE265=ON',
    '-DWITH_LIBDE265_PLUGIN=OFF',"-DLIBDE265_INCLUDE_DIR=$dep/include",
    "-DLIBDE265_LIBRARY=$dep/lib/libde265.dll.a",'-DWITH_X265=OFF','-DWITH_X264=OFF',
    '-DWITH_OpenH264_DECODER=OFF','-DWITH_AOM_DECODER=OFF','-DWITH_AOM_ENCODER=OFF',
    '-DWITH_DAV1D=OFF','-DWITH_RAV1E=OFF','-DWITH_SvtEnc=OFF','-DWITH_LIBSHARPYUV=OFF',
    '-DWITH_FFMPEG_DECODER=OFF','-DWITH_GDK_PIXBUF=OFF','-DWITH_EXAMPLES=OFF',
    '-DBUILD_TESTING=OFF','-DBUILD_DOCUMENTATION=OFF','-DWITH_HEADER_COMPRESSION=OFF',
    '-DCMAKE_SHARED_LINKER_FLAGS=-s -Wl,--no-insert-timestamp'
)
& cmake -S $src -B $build @options
if ($LASTEXITCODE) {throw 'Failed to configure libheif'}
& cmake --build $build --target install --parallel $Jobs
if ($LASTEXITCODE) {throw 'Failed to build libheif'}
Copy-Item -LiteralPath "$dep/bin/libde265.dll" -Destination "$prefix/bin/libde265.dll" -Force
Write-Host "AstraView arguments: -DASTRA_HEIF_PREFIX=$prefix -DASTRA_BPG_PREFIX=$dep"
