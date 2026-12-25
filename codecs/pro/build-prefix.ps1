#requires -Version 7
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$Prefix,
    [ValidateRange(1,64)][int]$Jobs=4
)
$ErrorActionPreference='Stop'
$BuildDir=[IO.Path]::GetFullPath($BuildDir)
$Prefix=[IO.Path]::GetFullPath($Prefix)
$downloads=Join-Path $BuildDir 'sources'
New-Item -ItemType Directory -Force -Path $downloads,"$Prefix/include/jxl","$Prefix/lib" | Out-Null

function Expand-CodecSource([string]$Name,[string]$Repo,[string]$Ref,[string]$Hash,[string]$Destination) {
    $archive=Join-Path $downloads "$Name.tar.gz"
    if(!(Test-Path -LiteralPath $archive)){
        curl.exe --fail --silent --show-error --location "https://codeload.github.com/$Repo/tar.gz/$Ref" --output $archive
        if($LASTEXITCODE){throw "Source download failed for $Name"}
    }
    if((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $Hash){throw "Unexpected SHA-256 for $Name"}
    New-Item -ItemType Directory -Path $Destination -Force|Out-Null
    tar.exe -xf $archive -C $Destination --strip-components=1
    if($LASTEXITCODE){throw "Cannot expand $Name"}
}

$jxl=Join-Path $BuildDir 'jxl'
$deps=Join-Path $jxl 'third_party'
$oj=Join-Path $BuildDir 'openjpeg'
Expand-CodecSource 'jxl-0.13.0' 'libjxl/libjxl' 'refs/tags/v0.13.0' '24D18C9AF2D1F5A17730B3F8D3F70A5C16E5AC303F5D9D5FE9DC00CF7CA82AF2' $jxl
Expand-CodecSource 'brotli-1.2.1' 'google/brotli' 'refs/tags/v1.2.1' '98D35D11A78DC453AEBB7D10C3748F3F73FF78C8267C0DC697B8631F67BF7E8F' "$deps/brotli"
Expand-CodecSource 'highway-1.2.0' 'google/highway' '457c891775a7397bdb0376bb1031e6e027af1c48' '5124B0501C98D9930DBB065BFA1A5BBBD59CE0F12FACB7E1E33AAEF01A5F1F1A' "$deps/highway"
Expand-CodecSource 'skcms-20250916' 'google/skcms' '96d9171c94b937a1b5f0293de7309ac16311b722' '9BB4B5BBA0B7C04F6C2BCE9FF713D61E23C9A20C4945161AE16290498AD74627' "$deps/skcms"
Expand-CodecSource 'openjpeg-2.5.4' 'uclouvain/openjpeg' 'refs/tags/v2.5.4' 'A695FBE19C0165F295A8531B1E4E855CD94D0875D2F88EC4B61080677E27188A' $oj
$jp2Build=Join-Path $BuildDir 'oj'
cmake -S $oj -B $jp2Build -G Ninja "-DCMAKE_INSTALL_PREFIX=$Prefix" -DCMAKE_BUILD_TYPE=Release -DBUILD_CODEC=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_SHARED_LIBS=OFF
if($LASTEXITCODE){throw "OpenJPEG configuration failed"}
cmake --build $jp2Build --parallel $Jobs --target install
if($LASTEXITCODE){throw "OpenJPEG build failed"}

$xlBuild=Join-Path $BuildDir 'jx'
# Keep the 128-bit SIMD targets. GCC 16.2 on Win64 generated an unaligned
# 256-bit stack store when compiling Highway's dynamically dispatched AVX2 path.
$options=@(
    '-G','Ninja',"-DCMAKE_INSTALL_PREFIX=$Prefix",'-DCMAKE_BUILD_TYPE=MinSizeRel',
    '-DCMAKE_POLICY_VERSION_MINIMUM=3.27','-DBUILD_SHARED_LIBS=OFF','-DBUILD_TESTING=OFF',
    '-DJPEGXL_ENABLE_TOOLS=OFF','-DJPEGXL_ENABLE_DOXYGEN=OFF','-DJPEGXL_ENABLE_MANPAGES=OFF',
    '-DJPEGXL_ENABLE_BENCHMARK=OFF','-DJPEGXL_ENABLE_EXAMPLES=OFF','-DJPEGXL_ENABLE_JNI=OFF',
    '-DJPEGXL_ENABLE_SJPEG=OFF','-DJPEGXL_ENABLE_OPENEXR=OFF','-DJPEGXL_ENABLE_SKCMS=ON',
    '-DJPEGXL_ENABLE_TCMALLOC=OFF','-DJPEGXL_ENABLE_HWY_AVX3_DL=OFF','-DJPEGXL_ENABLE_HWY_AVX3_SPR=OFF',
    '-DJPEGXL_ENABLE_HWY_AVX3_ZEN4=OFF','-DJPEGXL_ENABLE_HWY_AVX2=OFF'
)
cmake -S $jxl -B $xlBuild @options
if($LASTEXITCODE){throw "libjxl configuration failed"}
cmake --build $xlBuild --parallel $Jobs --target jxl_dec jxl_cms jxl_threads brotlidec brotlicommon hwy
if($LASTEXITCODE){throw "libjxl decoder build failed"}
Copy-Item -Path "$jxl/lib/include/jxl/*.h","$xlBuild/lib/include/jxl/*.h" -Destination "$Prefix/include/jxl"
foreach($file in 'lib/libjxl_dec.a','lib/libjxl_cms.a','lib/libjxl_threads.a',
    'third_party/brotli/libbrotlidec.a','third_party/brotli/libbrotlicommon.a','third_party/highway/libhwy.a'){
    Copy-Item -LiteralPath "$xlBuild/$file" -Destination "$Prefix/lib"
}
