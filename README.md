# AstraView

按一下 `F` 打开整个文件夹，也可以直接拖入一张照片或一整本漫画。鼠标移到窗口上下边缘，菜单和播放控制就会出现。

[下载安装包](https://github.com/zybin7890/AstraView/releases) · [操作手册和格式支持](view/README.md) · [从源码构建](BUILDING.md)

<p><img src="docs/photo.png" width="49%" alt="显示照片与顶部工具栏"> <img src="docs/controls.png" width="49%" alt="鼠标移到底部后显示浏览控件"></p>

## 从第一张图开始

想用单击控制工具栏，按 `F5` 打开“鼠标”，选中“单击画布时显示或隐藏标题栏和控制栏”。点击图片中央即可切换，图片位置不动。也能单独指定左右两侧翻页、双击、中键、右键、侧键和滚轮的动作。

| 想做什么 | 操作 |
| --- | --- |
| 快速翻图 | 左右方向键切换，按 T 显示缩略图，Enter 打开选择器 |
| 检查细节 | 滚轮围绕指针缩放，按住左键平移，0 查看原始大小 |
| 看漫画 | 7 左起双页，6 右起双页，5 连续滚动，8 适合宽度 |
| 选一块区域 | 按 C 框选，Ctrl+C 复制，Enter 另存 |
| 调色和批量转换 | Ctrl+G 调整，Ctrl+T 批量转换 |
| 看拍摄信息 | Tab 打开图像信息，Ctrl+Shift+C 复制 |
| 看生成提示词和参数 | Alt+P 查看，双击参数可复制数值，支持切换 ComfyUI 采样器 |
| 看动画 | P 暂停或继续，逗号和句号前后逐帧查看 |
| 看 HDR 照片 | Alt+H 对比 Ultra HDR JPEG 和 Apple HDR JPEG 的底图与合成图。两端也支持 Apple HDR HEIC，Windows 可查看 PQ、HLG AVIF |

压缩包内的图片通过内存读取。可以打开 PSD、PSB 保存的合成图和 CLIP 内嵌的画布预览。动画按帧播放，转换为静态图片时采用首帧。

支持播放 APNG，也能直接查看及转换 QOI。Windows 版内含 AVIF、JPEG XL、JPEG 2000、PCX 和 OpenEXR 解码器，支持播放动态 AVIF 和动态 JPEG XL。EXR 读取平面 RGB 或灰度图像，输出 16 位 SDR。

Windows 和 Debian 版都可以直接翻看相机 RAW，包括压缩包内的照片。按 Ctrl+T 选择要转换的图片，勾选“适合窗口大小”就能查看完整画面。下图用四张自制 DNG 测试图演示。不同机型和拍摄模式的支持取决于解码器。

<img src="docs/compact-dng.png" width="660" alt="在窄窗口内将四个 DNG 转成 PNG">

部分 DNG 用 JPEG XL 压缩原始数据。AstraView 可以打开这类照片，包括部分带增强图层的文件。要保留浮点 DNG 的数值，可在“另存为”或批量转换中选择浮点 TIFF 原值。它会保留解码后的数值和方向标记，跳过调色、旋转和缩放。支持范围见[浮点图像说明](view/README.md#浮点图像)。

在 F5 的图像处理页可选择跟随显示器的 ICC 配置。Windows 版内置 HEIC 静态照片解码器。两端用 LibRaw 读取相机 RAW，采用相机白平衡，支持关闭自动旋转。遇到未识别的格式，Windows 尝试本机 WIC，Debian 尝试 Qt 图像插件和 KImageFormats。部分 RAR、CBR 需要另装 7zip-rar。主窗口使用 SDR 显示。

## 查看带增益图的照片

按 Alt+H 打开预览，切换「合成增益图」看高光和暗部的变化。可调整曝光和参考白，应用后另存为 SDR 图片。平时浏览、缩略图和批量转换使用原始底图。

JPEG 支持 SDR 底图搭配 ISO 21496-1、Adobe XMP 或 Apple HDR 增益图。Windows 和 Debian 13 发行版也可读取带 Apple 增益图的 HEIC，包括压缩包内的照片。Apple 格式需要明确标识的单通道辅助图和可验证的亮度范围。缺少参数时仍显示底图，暂不处理反向 HDR。

![在 SDR 预览中调节曝光与参考白](docs/gainmap.png)

Windows 开启 HDR 后，可以在 `Alt+H` 窗口使用 scRGB 原生预览。选「应用到当前图片」可让主窗口与另存为采用当前的 SDR 色调映射。换图时自动恢复默认值。

<img src="docs/parameters.png" width="580" alt="查看图片中的提示词和参数">

## 打开手机照片

Windows 和 Debian 13 发行版可直接读取 HEIC、HEIF 和 HIF 中的 HEVC 静态主图。按 Tab 看 Exif，按 Ctrl+T 选择导出格式。旋转、镜像及分块会在读取时处理。暂不支持实况视频、景深和 HEIC 写出。

## 从画集批量导出

按 Ctrl+T，勾选要导出的项目，在左侧调整尺寸和格式。右侧可以预览转换结果。动画导出为静态图片时使用首帧。

尺寸菜单中的“编辑预设…”可保存常用宽高。点击左栏“输出文件夹”可直接跳到保存位置。多份文件来自不同目录时，可选择分别保存到原图旁边或指定名称的子文件夹。同名文件自动编号，转换完成后可从列表选择要打开的输出目录。

Windows 和 Debian 均可打开 JPEG XR（JXR、WDP、HDP）、DDS 和 BPG。DDS 读取首张主图，支持常见未压缩像素、BC1 至 BC5、BC6H（无符号和有符号）和 BC7。动态 BPG 可以暂停和逐帧查看。具体范围见[格式说明](view/README.md)。

<img src="docs/conversion.png" width="810" alt="六页混合格式 CBZ 转为六张 PNG 的完成画面">

## 安装

1.14.0 预览版提供 Windows 便携 ZIP 和 Debian 安装包。

- 在空白画布选择图片、打开文件夹，或直接拖入压缩包。打开图片后，移到顶部显示菜单，移到底部显示悬浮工具栏。窗口较窄时，更多操作收在省略号菜单里。
- 按 F5，在“浏览”里切换深色与浅色主题。图片背景可跟随界面，也可单独指定。旧版设定的背景、快捷键和已清空的按键继续生效。
- 按 T 展开缩略图，按 Tab 查看图片信息。按 C 框选裁剪区域，回车另存，Esc 取消。这些按键采用默认配置。

Windows 11 x64 可选当前用户安装包或便携 ZIP。便携版请完整解压到可写目录，再打开 `AstraView.exe`。程序旁的空文件 `portable.flag` 启用便携模式，设置、历史和手动设置壁纸时生成的副本保存在同级 `Data` 文件夹，与安装版分开。发行包未做代码签名，可按同一版本的 `SHA256SUMS.txt` 核对文件。

Debian 13 amd64 下载 DEB 后，在下载目录运行以下命令。

```sh
sudo apt install ./astraview_1.14.0_amd64.deb
```

请启用 Debian 13 安全更新源。BPG 解码使用系统的 libde265-0 1.1.3-0+deb13u1 或更新版本，JPEG XR 使用 libjxr0t64，相机 RAW 使用 libraw23t64 0.21.4-2+deb13u1 或更新版本。

开发者可单独构建 [Windows 11 右键菜单扩展](shell/modern/README.md)。该扩展需要签名和额外注册，标准安装程序不会注册这个组件。

## 许可

自有部分适用[自定义许可](LICENSE)，以 **AGPL-3.0-or-later** 为基础。**禁止商用，禁止用 Rust 改写或移植全部或部分内容。** 分发修改版须保留相同条款，分发二进制须按许可提供对应源码。通过网络提供修改版时，须向远程用户提供免费的对应源码下载。

Claude 相关限制参照 [MITNC-1.0 第 2 节](https://github.com/the-shop/mitnc/blob/main/versions/MITNC-1.0/LICENSE#L23-L79)。Anthropic、其关联方及为其利益运行的 Claude 等系统不获授权。独立用户在遵守其余条款、用途与 Anthropic 无关时可自选工具。Anthropic 不因此获得留存、训练或评测权。

组件清单见 [第三方声明](THIRD_PARTY.md)。第三方内容沿用各自许可。此前版本已经授予的权利不变。

## 版本通知

在帮助菜单中选择“检查更新”，即可查询 [GitHub 发布页](https://github.com/zybin7890/AstraView/releases)上的版本。默认只显示正式版。打开设置中的“包含测试版本”也能看到预发布版本。

自动检查默认关闭。启用“发现最新版本时通知我”后，程序启动时会在后台查询公开的 GitHub 版本列表，最多每 24 小时一次。查询不发送文件名或文件内容。查看发布页、下载和安装均由你决定。
