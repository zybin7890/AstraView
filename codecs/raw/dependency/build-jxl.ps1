# SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
# Offline build of the native JPEG XL decoder used for DNG tiles only.
param([string]$Sources, [string]$Workspace, [ValidateRange(1,2)][int]$Jobs)
$ErrorActionPreference = 'Stop'
$hashes = [ordered]@{
    'libjxl.tar.gz' = '24D18C9AF2D1F5A17730B3F8D3F70A5C16E5AC303F5D9D5FE9DC00CF7CA82AF2'
    'highway.tar.gz' = '5124B0501C98D9930DBB065BFA1A5BBBD59CE0F12FACB7E1E33AAEF01A5F1F1A'
    'brotli.tar.gz' = '113B9685DFC14DD2F3360D077283266EEC2FBDFB0FE3E5600F11BE151DA0D68E'
    'skcms.tar.xz' = 'E8F12EC7CF282981516885003F1C563E8C3A311E305F7601A2CF17BE37EE646B'
}
$src = Join-Path $Workspace 'jxl'
$build = Join-Path $Workspace 'jxl-build'
foreach ($file in $hashes.Keys) {
    $archive = Join-Path $Sources $file
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $hashes[$file]) {
        throw "Incorrect archive $file"
    }
    $name = $file.Split('.')[0]
    $dir = if ($name -eq 'libjxl') { $src } else { "$src/third_party/$name" }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    & tar.exe xf $archive --strip-components 1 -C $dir
    if ($LASTEXITCODE) {throw "Could not extract $file"}
}
$options = @(
    "-DCMAKE_PROJECT_INCLUDE=$PSScriptRoot/archive-rules.cmake",
    '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_TESTING=OFF',
    '-DJPEGXL_ENABLE_TOOLS=OFF', '-DJPEGXL_ENABLE_DOXYGEN=OFF', '-DJPEGXL_ENABLE_MANPAGES=OFF',
    '-DJPEGXL_ENABLE_BENCHMARK=OFF', '-DJPEGXL_ENABLE_EXAMPLES=OFF', '-DJPEGXL_ENABLE_JNI=OFF',
    '-DJPEGXL_ENABLE_SJPEG=OFF', '-DJPEGXL_ENABLE_OPENEXR=OFF', '-DJPEGXL_ENABLE_SKCMS=ON',
    '-DJPEGXL_ENABLE_TCMALLOC=OFF', '-DJPEGXL_ENABLE_TRANSCODE_JPEG=OFF', '-DJPEGXL_BUNDLE_LIBPNG=OFF',
    '-DHWY_ENABLE_TESTS=OFF', '-DHWY_ENABLE_EXAMPLES=OFF', '-DHWY_ENABLE_CONTRIB=OFF',
    '-DCMAKE_POLICY_VERSION_MINIMUM=3.16', '-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -DHWY_COMPILE_ONLY_STATIC'
)
& cmake -G Ninja -S $src -B $build @options
if ($LASTEXITCODE) {throw 'Could not configure libjxl'}
& cmake --build $build --target jxl_dec-internal jxl_cms brotlidec hwy --parallel $Jobs
if ($LASTEXITCODE) {throw 'Could not build the JPEG XL decoder'}
$prefix = Join-Path $Workspace 'prefix'
Copy-Item -LiteralPath "$build/lib/include/jxl" -Destination "$prefix/include" -Recurse -Force
foreach ($path in @('lib/libjxl_dec-internal.a','lib/libjxl_cms.a','third_party/brotli/libbrotlidec.a',
                    'third_party/brotli/libbrotlicommon.a','third_party/highway/libhwy.a')) {
    Copy-Item -LiteralPath "$build/$path" -Destination "$prefix/lib" -Force
}
