# AstraBpg

AstraView 的只读 Qt 6 图像插件，识别文件头及 `.bpg` 扩展名。支持普通文件、压缩包解压后的 QBuffer、缩略图和 QMovie 动画。未配置 `ASTRA_BPG_PREFIX` 时不生成插件，也不会联网查找依赖。

## Windows 构建

已验证 Windows 11 x64、PowerShell 7、WinLibs MinGW-w64 GCC 16.2、CMake、Ninja、动态 Qt 6.9.2。项目代码按 C++26 编译。下列命令从此源码目录执行，替换 Qt 与 7-Zip 路径。

```powershell
$qt = 'D:/Qt/6.9.2/mingw_64'
$env:Path = "$qt/bin;$env:Path"
$env:QT_PLUGIN_PATH = "$qt/plugins"
$env:ASTRA_BPG_7Z = 'C:/Program Files/7-Zip/7z.exe'
./build-libde265.ps1 -Workspace ./deps -Archive ./licenses/libde265-1.1.3.tar.gz
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" "-DASTRA_BPG_PREFIX=$PWD/deps/prefix" -DBUILD_TESTING=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
cmake --install build --prefix ./dist
```

重建脚本校验上游源码的 SHA-256。省略 `-Archive` 时脚本从上游下载固定标签。上游的 `ENABLE_DECODER=OFF` 关闭示例命令行程序，库本身保留解码能力。未设置 `ASTRA_BPG_7Z` 时测试跳过外部 7-Zip 提取环节。

## 并入 AstraView

在 AstraView 根目录构建时，设置 ASTRA_BPG_PREFIX 即可，插件由 codecs 目录自动加入。Windows 打包脚本会放入插件、动态库、重建源码与授权文件。若单独安装插件，请把 dist/bin 中的文件按原层级放入应用目录。

- `imageformats/AstraBpg.dll` 为 Qt 读图插件。
- `libde265.dll` 与可执行文件同级，保留动态替换能力。
- `licenses/AstraBpg/` 含许可证、来源和重建脚本。将 `libde265-1.1.3.tar.gz` 与二进制一同提供下载。
- 应用原有动态 Qt、MinGW 运行库和 7-Zip 保持不变。直接在构建树运行时，确保 `QT_PLUGIN_PATH` 包含插件父目录，`PATH` 包含 libde265.dll 所在目录。

AstraView 的 `imageExtensions()` 从 Qt 动态枚举可读格式。BPG 自动进入文件筛选、目录和压缩包扫描，写入列表不新增 BPG。无需修改主应用的图片读取或播放逻辑。

## 实现和边界

依据 [BPG 格式规范](https://bellard.org/bpg/bpg_spec.txt) 第三节解析文件头、扩展、帧边界与可变帧延时。插件为颜色和辅助通道分别重建标准 HEVC 参数集，使用 [libde265 1.1.3](https://github.com/strukturag/libde265/releases/tag/v1.1.3) 动态解码。文件中的外部 VPS、SPS 和未知私有图像单元会被拒绝。没有绑定旧版 libbpg 及其内置 FFmpeg。

- 支持灰度、RGB、YCgCo、BT.601、BT.709、BT.2020 非恒定亮度矩阵及 4:2:0、4:2:2、4:4:4。色度抽样按位置双线性插值。大于 8 位的分量使用 16 位 Qt 通道。
- 支持普通透明度、预乘透明度和辅助白色通道。可用 RGB ICC 交给 Qt。无适用配置时按 sRGB 显示，CMYK 按规范中的简化白色通道模型显示。未实现 CMYK ICC 转换、EXIF 旋转、XMP 展示或写入。
- 动画保留上一帧参考，向后跳转时重解前序帧，不在插件中缓存整段动画。缩略图使用完整解码后的平滑缩放，仍需足够的整图解码内存。
- 单文件最多 64 MiB，最大边长 16,384，编码块对齐后的整图最多 20,971,520 像素，单 NAL 最多 32 MiB。动画最多 4,096 帧且总像素不超过 1,073,741,824。解码还受 Qt 图像分配上限约束。
- 8、10、12 位及透明动画已有自生成样本验证。9、11、13、14 位、CMYK 和独立灰度图片尚未逐项验收。第三方 HEVC 专利许可需由发行者按适用地区与用途另行核实。

## 测试数据

`fixtures/` 为本项目脚本生成的 93×67 像素纯色、透明渐变和角标图案。Qt 测试直接读取已生成的真实 BPG。普通构建和运行均不需要外部编码器。

仅在重新生成测试素材时，使用 [BPG 官方 Windows 归档](https://bellard.org/bpg/bpg-0.9.8-win64.zip) 中的 `bpgenc.exe`，执行 `./make-fixtures.ps1 -Encoder <bpgenc.exe 路径>`。归档 SHA-256 为 `44034757c7dbf44498bfdb4c28b8ed3fbc498b32e7d18de4b98a6995371d457c`。编码器只处理脚本合成的本地图案，归档中的任何二进制文件都不进入应用。
