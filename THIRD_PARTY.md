# Third-party notices

The application code is licensed under LicenseRef-MIT-NC-No-Rust. Each component below retains its own license. Windows releases carry license texts in the licenses directory. Debian packages use system libraries unless a component is identified as bundled.

## Desktop runtime

The Windows build dynamically links Qt 6.9.2, copyright The Qt Company Ltd. and other contributors, under LGPL 3.0. The included LGPL 3.0 and GPL 3.0 texts describe your rights. You can replace the DLLs and plugins with ABI-compatible versions. The project can be rebuilt from the source tag with an alternative Qt installation. Debugging those changes through reverse engineering is permitted.

Obtain matching Qt sources without charge from the [Qt 6.9.2 archive](https://download.qt.io/archive/qt/6.9/6.9.2/submodules/). The release uses qtbase, qtsvg, qtimageformats and qttranslations. The official Qt MinGW packages supply the unmodified shared libraries. Attribution for bundled components is in licenses/Qt-attributions.txt. This software is based in part on the work of the Independent JPEG Group.

The Windows runtime includes GCC 16.2.0 libstdc++ and libgcc under GPL 3.0 with the GCC Runtime Library Exception and the MinGW-w64 14.0.0 winpthreads runtime. See [GCC sources](https://gcc.gnu.org/releases.html), [MinGW-w64 sources](https://www.mingw-w64.org/) and [WinLibs](https://winlibs.com/). Windows installers use [Inno Setup](https://jrsoftware.org/isinfo.php) and the Simplified Chinese messages maintained by Zhenghan Yang and contributors.

## Archives

AstraView uses the unmodified [7-Zip 26.06](https://www.7-zip.org/download.html) executable and library on Windows. Copyright © 1999–2026 Igor Pavlov and other contributors. The distribution includes LGPL 2.1 or later code, the unRAR restriction and BSD notices. See licenses/7-Zip/License.txt and licenses/LGPL-2.1.txt. Matching [7-Zip source](https://www.7-zip.org/a/7z2606-src.7z) is available from the author. The DLL and CLI may be replaced by the user. Debian uses the distribution's 7zip package.

## Images

AstraView uses [zlib](https://zlib.net/) for Photoshop composite images. Windows builds use zlib 1.4 and the Windows Imaging Component. The AVIF plugin is built with [libavif 1.4.2](https://github.com/AOMediaCodec/libavif/tree/v1.4.2) and [dav1d 1.5.5](https://download.videolan.org/pub/videolan/dav1d/1.5.5/). Their BSD notices, libyuv attribution and author credits are in codecs/licenses. The Windows portable copy includes them under licenses/AstraImageFormats. The optional CLIP preview uses the operating system's SQLite library.
