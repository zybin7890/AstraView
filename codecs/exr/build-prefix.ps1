# Run in PowerShell 7 with WinLibs x64, Ninja and CMake on PATH.
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$Prefix,
    [int]$Jobs=2
)
$ErrorActionPreference='Stop'
$BuildDir=[IO.Path]::GetFullPath($BuildDir)
$Prefix=[IO.Path]::GetFullPath($Prefix)
New-Item -ItemType Directory -Path $BuildDir -Force | Out-Null
function Expand-Release([string]$Project,[string]$Version,[string]$Hash) {
    $file=Join-Path $BuildDir "$Project-$Version.tar.gz"
    if (!(Test-Path -LiteralPath $file)) {
        $url="https://codeload.github.com/AcademySoftwareFoundation/$Project/tar.gz/refs/tags/v$Version"
        curl.exe --fail --location --silent --show-error --output $file $url
        if ($LASTEXITCODE) {throw "Unable to download $Project"}
    }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $Hash) {
        throw "Unexpected SHA-256 for $Project"
    }
    tar.exe -xzf $file -C $BuildDir
    if ($LASTEXITCODE) {throw "Unable to extract $Project"}
}
Expand-Release 'openexr' '3.5.5' 'C31D62F76CEC06F738D4521F4062B51977E3CF6FB2644A1D505DE3D291D78E2D'
Expand-Release 'Imath' '3.2.3' 'E10C12B3F21F45BF08E09D4215D9C7691368D747BEEBD840DE0B6FEFED2DF9F8'
$source=Join-Path $BuildDir 'openexr-3.5.5'
$build=Join-Path $BuildDir 'build'
$flags='-O2 -DNDEBUG -ffunction-sections -fdata-sections'
$configure=@(
    '-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_SHARED_LIBS=OFF','-DBUILD_TESTING=OFF',
    '-DOPENEXR_BUILD_TOOLS=OFF','-DOPENEXR_BUILD_EXAMPLES=OFF','-DOPENEXR_INSTALL=OFF',
    '-DOPENEXR_INSTALL_TOOLS=OFF','-DOPENEXR_FORCE_INTERNAL_IMATH=ON',
    "-DFETCHCONTENT_SOURCE_DIR_IMATH=$BuildDir/Imath-3.2.3",
    '-DOPENEXR_FORCE_INTERNAL_DEFLATE=ON','-DOPENEXR_FORCE_INTERNAL_ZSTD=ON',
    '-DOPENEXR_FORCE_INTERNAL_OPENJPH=ON','-DIMATH_INSTALL=OFF',
    "-DCMAKE_C_FLAGS_RELEASE=$flags","-DCMAKE_CXX_FLAGS_RELEASE=$flags"
)
cmake -S $source -B $build @configure
if ($LASTEXITCODE) {throw 'Unable to configure OpenEXR'}
cmake --build $build --target OpenEXRCore Imath -j $Jobs
if ($LASTEXITCODE) {throw 'Unable to build OpenEXRCore and Imath'}
New-Item -ItemType Directory -Path "$Prefix/include/OpenEXR","$Prefix/include/Imath","$Prefix/lib" -Force | Out-Null
Copy-Item -Path "$source/src/lib/OpenEXRCore/openexr*.h" -Destination "$Prefix/include/OpenEXR"
Copy-Item -LiteralPath "$build/cmake/OpenEXRConfig.h","$build/cmake/IlmThreadConfig.h","$build/cmake/OpenEXRCore/openexr_version.h" -Destination "$Prefix/include/OpenEXR"
Copy-Item -LiteralPath "$build/_deps/imath-build/config/ImathConfig.h" -Destination "$Prefix/include/Imath"
Copy-Item -LiteralPath "$build/src/lib/OpenEXRCore/libOpenEXRCore-3_5.a" -Destination "$Prefix/lib/libOpenEXRCore.a"
Copy-Item -LiteralPath "$build/_deps/imath-build/src/Imath/libImath-3_2.a" -Destination "$Prefix/lib/libImath.a"
