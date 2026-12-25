# AstraExr

AstraView 的只读 OpenEXR 图像插件。Qt 6 动态加载 `imageformats/AstraExr.dll`。文件和压缩包中的可定位内存流共用同一解码路径。

## 显示方式

- 读取首个有受支持颜色通道的平面图像部分。优先 RGB 和可选的 A，也能显示 Y 或 YA。支持带图层名前缀的通道、扫描线和分块存储，按数据窗口的原点和尺寸读取。多分辨率分块使用第 0 层。
- 支持 HALF、FLOAT 及归一到 0 至 1 的 UINT。遵循 [OpenEXR 的预乘透明度约定](https://openexr.com/en/latest/TechnicalIntroduction.html#premultiplied-vs-un-premultiplied-color-channels)，识别有效的色度坐标，默认采用线性 sRGB 原色。输出为每通道 16 位的 sRGB，带透明度时采用直通 Alpha。线性 18% 灰在 8 位屏幕上约为 118。
- 此插件面向 SDR 查看。负值和超出 SDR 范围的高光在显示时裁切。缩略图在线性预乘空间累加，避免透明边缘变暗。仅有亮度与色差信息的图像显示 Y 通道。暂不提供深度图像合成、多图层切换、原始 HDR 输出或 EXR 写入。
- 需要可定位的输入设备。文件上限为单边 131,072 像素、总计 128 Mi 像素。输出上限为 64 Mi 像素，缩放累加缓冲上限为 128 MiB。Qt 的图像分配限制同样生效。

## 在 Windows 上构建

使用 PowerShell 7、CMake 3.25 以上、Ninja、WinLibs x64 和同架构 Qt 6。已验证 GNU 16.2.0、Qt 6.9.2 和 Windows 11。将 WinLibs 与 Qt 的 bin 目录加入当前终端的 PATH。以下示例从本目录执行。

```powershell
$qt = "C:/Qt/6.9.2/mingw_64"
$prefix = Join-Path $PWD "prefix"
$env:Path = "$qt/bin;$env:Path"
./build-prefix.ps1 -BuildDir "$PWD/dependencies" -Prefix $prefix -Jobs 2
cmake -S . -B out -G Ninja "-DCMAKE_PREFIX_PATH=$qt" "-DASTRA_EXR_PREFIX=$prefix" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out -j2
$env:ASTRA_EXR_7Z = "C:/Program Files/7-Zip/7z.exe"
ctest --test-dir out --output-on-failure
cmake --install out --prefix stage
```

`build-prefix.ps1` 仅在缺少归档时从官方 GitHub 获取 [OpenEXR 3.5.5](https://github.com/AcademySoftwareFoundation/openexr/releases/tag/v3.5.5) 和 [Imath 3.2.3](https://github.com/AcademySoftwareFoundation/Imath/releases/tag/v3.2.3)。脚本先检查 SHA-256，再用上游构建脚本生成静态库。OpenEXRCore 内含上游随附的 libdeflate 1.26、Zstandard 1.5.7 和 OpenJPH 0.33.0。安装时请保留 `bin/licenses/AstraExr` 中的许可证和授权说明。

要离线构建，可先在 BuildDir 放入脚本指定的两份源码包。已有静态库前缀时跳过构建前缀的步骤。可选变量 `ASTRA_EXR_7Z` 应指向实际存在的 7z.exe，未设置时只跳过真实 ZIP 往返用例。测试程序通过独立的 OpenEXRCore 编码器生成本地样图。

## 嵌入现有 CMake 工程

将目录放在 codecs 下面，在 codecs/CMakeLists.txt 添加以下内容。

```cmake
add_subdirectory(exr)
if(TARGET AstraExr)
    add_dependencies(AstraImageFormats AstraExr)
endif()
```

配置父工程时传入静态库目录的绝对路径 `-DASTRA_EXR_PREFIX=...`。未配置时不构建插件，不下载依赖。与使用 Qt 的主程序一起分发 `bin/imageformats/AstraExr.dll`、相应许可证及主程序已有的 Qt 和 MinGW 运行库。
