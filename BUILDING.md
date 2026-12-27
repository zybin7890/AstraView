# 构建 AstraView

## Windows 11 x64

发行构建采用 CMake、Ninja、WinLibs GCC 16.2 和 Qt 6.9.2 MinGW x64。自有代码采用 C23 和 C++26。请使用匹配架构的 GCC 和 Qt，将 CMake、Ninja、GCC 放进 PATH。需要 7-Zip 26.06 x64 与静态 zlib。Windows 发行包还启用了 libavif 和 dav1d，见下方编解码器说明。

在 PowerShell 7 中设置 `QT_ROOT` 为 Qt 前缀目录，其中包含 bin、lib、plugins 和 translations。安装包需要 Inno Setup 6，压缩便携包需要 7-Zip。把 ISCC.exe 加入 PATH 或显式传入 `-Iscc`。

```powershell
$env:Path = "$env:QT_ROOT\bin;$env:Path"
$env:QT_PLUGIN_PATH = "$env:QT_ROOT\plugins"
./codecs/pro/build-prefix.ps1 -BuildDir ./photo-build -Prefix $env:PHOTO_PREFIX
./codecs/exr/build-prefix.ps1 -BuildDir ./exr-build -Prefix $env:EXR_PREFIX
./codecs/bpg/build-libde265.ps1 -Workspace ./bpg-build -Archive ./codecs/bpg/licenses/libde265-1.1.3.tar.gz
$env:BPG_PREFIX = (Resolve-Path ./bpg-build/prefix).Path
./codecs/heif/build-libheif.ps1 -De265Prefix $env:BPG_PREFIX -Workspace ./heif-build
$env:HEIF_PREFIX = (Resolve-Path ./heif-build/prefix).Path
./codecs/raw/build-libraw.ps1 -Workspace ./raw-build
$env:RAW_PREFIX = (Resolve-Path ./raw-build/prefix).Path
$env:ASTRA_EXR_7Z = "C:/Program Files/7-Zip/7z.exe"
$env:ASTRA_BPG_7Z = $env:ASTRA_EXR_7Z
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:QT_ROOT" "-DZLIB_ROOT=$env:ZLIB_ROOT" "-DASTRA_AVIF_PREFIX=$env:AVIF_PREFIX" "-DASTRA_PHOTO_PREFIX=$env:PHOTO_PREFIX" "-DASTRA_EXR_PREFIX=$env:EXR_PREFIX" "-DASTRA_BPG_PREFIX=$env:BPG_PREFIX" "-DASTRA_HEIF_PREFIX=$env:HEIF_PREFIX" "-DASTRA_RAW_PREFIX=$env:RAW_PREFIX" "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=-s" "-DCMAKE_MODULE_LINKER_FLAGS_RELEASE=-s"
cmake --build build --parallel 4
$buildRoot = (Resolve-Path ./build).Path
$env:QT_PLUGIN_PATH = "$buildRoot;$env:QT_PLUGIN_PATH"
$env:Path = "$buildRoot;$env:Path"
ctest --test-dir build --no-tests=error --output-on-failure
./packaging/windows.ps1 -Build build -Qt $env:QT_ROOT -Destination dist
```

打包脚本在指定目录生成独立的程序子目录、便携 ZIP 和安装包。再次运行时请选择新的输出目录。只准备可运行目录时传入 `-StageOnly`。仅生成便携版可传入 `-PortableOnly`，无需 Inno Setup。两个选项都传入时保留已含 `portable.flag` 的便携目录，跳过压缩。

## Debian 13 amd64

```sh
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-base-dev-tools qt6-qpa-plugins dpkg-dev desktop-file-utils pkg-config shared-mime-info libjxr-dev libraw-dev libjxl-dev libde265-dev libheif-dev libheif-plugin-libde265 7zip zlib1g-dev libsqlite3-0 qt6-image-formats-plugins kimageformat6-plugins libqt6svg6
bash packaging/debian.sh
```

BPG 需要安全更新源提供的 libde265-dev 1.1.3 或更新版本。JPEG XR 需要 libjxr-dev 1.2 或更新版本。相机 RAW 需要 libraw-dev 0.21.4 或更新版本，使用 pkg-config 的 libraw_r 模块和 libraw23t64 提供的线程安全动态库。DNG 的 JPEG XL 瓦片使用 libjxl-dev 0.11 或更新版本。浮点 Deflate 瓦片使用已有的 zlib1g-dev 解压，不依赖系统 LibRaw 的压缩选项。Debian 构建不需要配置 ASTRA_RAW_PREFIX。

Debian 包在 Qt 6.8 及以上使用系统 libheif 1.23.4 或更新版本。打包时须安装 libheif-dev 和 libheif-plugin-libde265。普通 CMake 构建如果缺少兼容头文件或动态库，仍可通过已安装的 Qt 插件读取静态 HEIF，无法合成 Apple HEIC 增益图。

`view_raw_extra` 会在临时目录生成浮点 TIFF 验证原值读写。可选的扩展测试使用 `ASTRA_RAW_TEST_GENERATED` 指定合成 DNG 样本目录。真实机型、压缩变体与 Adobe DNG 样本目录分别由 `ASTRA_RAW_TEST_CARDS`、`ASTRA_RAW_TEST_VARIANTS` 和 `ASTRA_RAW_TEST_ADOBE` 指定。文件名与校验值见 [test_raw_extra.cpp](view/tests/test_raw_extra.cpp)。未设置时跳过对应外部样本，测试不会联网下载文件。

脚本会编译、运行测试并检查软件包。成品在 dist 目录内。指定 `BUILD_DIR` 可以复用之前的 Ninja 构建目录。系统 GCC 14 使用 `-std=c++2c`。

## Windows 图像解码器

`ASTRA_RAW_PREFIX` 指向 LibRaw 0.22.3 的头文件和动态库及 JPEG XL 静态解码库的前缀。旧版仅含 LibRaw 的前缀需要重建。重建脚本使用 [随附源码](codecs/raw/licenses/LibRaw-0.22.3.tar.gz)，发布时将可替换的 DLL 与许可一起打包。没有配置该前缀时，相机 RAW 由系统 WIC 处理。

HEIF_PREFIX 使用 libheif 1.23.7 的动态库和头文件。脚本从仓库附带的源码构建，BPG 与 HEIF 共用一份可替换的 libde265。Windows 在 Qt 6.8 及以上、配置 ASTRA_HEIF_PREFIX 时启用 Apple HEIC 增益图读取。未配置时 HEIC 将使用 WIC 读取静态底图。

配置前，给 AVIF_PREFIX、PHOTO_PREFIX 和 EXR_PREFIX 分别指定绝对路径。PHOTO_PREFIX 用于 JPEG XL、JPEG 2000，EXR_PREFIX 用于 [OpenEXR](codecs/exr/README.md)。首次构建使用上方脚本准备各自的静态依赖，已有相同前缀时可以跳过。ASTRA_EXR_7Z 指向实际安装的 7z.exe，用于压缩包内图像读取测试。

`ZLIB_ROOT` 指向带有头文件和静态库的 zlib 1.4 前缀。未设置 `AVIF_PREFIX` 时，可用的 AVIF 格式取决于 WIC。发布配置优先使用独立的 libavif 解码器。前缀中需要 include/avif/avif.h、lib/libavif.a、lib/libdav1d.a。

使用 [dav1d 1.5.5](https://download.videolan.org/pub/videolan/dav1d/1.5.5/) 和 [libavif 1.4.2](https://github.com/AOMediaCodec/libavif/releases/tag/v1.4.2) 的发行源，准备好 Meson、pkg-config 和 NASM。以下命令在两份源码的上级目录中运行，建议使用不含空格的构建路径。

```powershell
meson setup dav-build dav1d-1.5.5 --prefix "$env:AVIF_PREFIX" --libdir lib --default-library static --buildtype minsize -Denable_tools=false -Denable_tests=false -Denable_examples=false -Db_ndebug=true
meson install -C dav-build
$env:PKG_CONFIG_PATH = "$env:AVIF_PREFIX\lib\pkgconfig"
cmake -S libavif-1.4.2 -B avif-build -G Ninja "-DCMAKE_INSTALL_PREFIX=$env:AVIF_PREFIX" "-DCMAKE_PREFIX_PATH=$env:AVIF_PREFIX" -DCMAKE_BUILD_TYPE=MinSizeRel -DBUILD_SHARED_LIBS=OFF -DAVIF_CODEC_DAV1D=SYSTEM -DAVIF_CODEC_AOM=OFF -DAVIF_CODEC_RAV1E=OFF -DAVIF_LIBYUV=OFF -DAVIF_LIBSHARPYUV=OFF -DAVIF_BUILD_APPS=OFF -DAVIF_BUILD_TESTS=OFF
cmake --build avif-build
cmake --install avif-build
```

7-Zip、Qt 各 DLL 及插件保留为可替换文件。可参考 [第三方组件清单](THIRD_PARTY.md) 查找相应的源码、许可证和署名。


JPEG XR 使用 Windows 自带的 WIC。DDS 插件随 Windows 目标构建。BPG 通过独立的动态库解码，未提供 ASTRA_BPG_PREFIX 时不构建该插件。完整上游源码包随项目提供，版本、许可和重建方式见 [AstraBpg](codecs/bpg/README.md)。
