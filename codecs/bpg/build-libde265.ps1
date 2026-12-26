# Rebuild the replaceable LGPL library from unmodified, pinned upstream sources.
# Run in a developer shell with PowerShell 7, WinLibs MinGW-w64, Ninja and CMake.
param(
    [string]$Workspace = (Join-Path $PWD 'bpg-dependency'),
    [string]$Archive,
    [int]$Jobs = 2
)
$ErrorActionPreference = 'Stop'
$version = '1.1.3'
$sha256 = '189BAA08FD6D2DD34DB099DE411BD6B2E6BD5EB88E81236A3D0FA3826B9715C4'
$url = "https://codeload.github.com/strukturag/libde265/tar.gz/refs/tags/v$version"
$root = (New-Item -ItemType Directory -Force -Path $Workspace).FullName
if (!$Archive) {
    $Archive = Join-Path $root "libde265-$version.tar.gz"
    if (!(Test-Path -LiteralPath $Archive)) {
        Invoke-WebRequest -Uri $url -OutFile $Archive
    }
}
$source = Join-Path $root "libde265-$version"
$build = Join-Path $root build
$prefix = Join-Path $root prefix
if ((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne $sha256) {
    throw "Unexpected libde265 source archive. Expected SHA256 $sha256"
}
& tar.exe -xzf $Archive -C $root
if ($LASTEXITCODE -ne 0) {throw "Could not extract libde265"}
& cmake -S $source -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix" `
    -DBUILD_SHARED_LIBS=ON -DENABLE_DECODER=OFF -DENABLE_ENCODER=OFF -DENABLE_SDL=OFF `
    -DENABLE_AVX512=OFF "-DCMAKE_SHARED_LINKER_FLAGS=-s -Wl,--no-insert-timestamp"
if ($LASTEXITCODE -ne 0) {throw "Could not configure libde265"}
& cmake --build $build --target install --parallel $Jobs
if ($LASTEXITCODE -ne 0) {throw "Could not build libde265"}
Write-Host "AstraBpg CMake argument: -DASTRA_BPG_PREFIX=$prefix"
