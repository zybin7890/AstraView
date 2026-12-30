# Third-party notices

Original application code is covered by the [custom license](LICENSE). Each component below retains its own license. Windows releases carry license texts in the licenses directory. Debian packages use system libraries unless a component is identified as bundled.

## Desktop runtime

The Windows build dynamically links Qt 6.9.2, copyright The Qt Company Ltd. and other contributors, under LGPL 3.0. The included LGPL 3.0 and GPL 3.0 texts describe your rights. You can replace the DLLs and plugins with ABI-compatible versions. The project can be rebuilt from the source tag with an alternative Qt installation. Debugging those changes through reverse engineering is permitted.

Obtain matching Qt sources without charge from the [Qt 6.9.2 archive](https://download.qt.io/archive/qt/6.9/6.9.2/submodules/). The release uses qtbase, qtsvg, qtimageformats and qttranslations. The official Qt MinGW packages supply the unmodified shared libraries. Attribution for bundled components is in licenses/Qt-attributions.txt. This software is based in part on the work of the Independent JPEG Group.

The Windows runtime includes GCC 16.2.0 libstdc++ and libgcc under GPL 3.0 with the GCC Runtime Library Exception and the MinGW-w64 14.0.0 winpthreads runtime. See [GCC sources](https://gcc.gnu.org/releases.html), [MinGW-w64 sources](https://www.mingw-w64.org/) and [WinLibs](https://winlibs.com/). Windows installers use [Inno Setup](https://jrsoftware.org/isinfo.php) and the Simplified Chinese messages maintained by Zhenghan Yang and contributors.

## Archives

AstraView uses the unmodified [7-Zip 26.06](https://www.7-zip.org/download.html) executable and library on Windows. Copyright © 1999–2026 Igor Pavlov and other contributors. The distribution includes LGPL 2.1 or later code, the unRAR restriction and BSD notices. See licenses/7-Zip/License.txt and licenses/LGPL-2.1.txt. Matching [7-Zip source](https://www.7-zip.org/a/7z2606-src.7z) is available from the author. The DLL and CLI may be replaced by the user. Debian uses the distribution's 7zip package.

## Images

AstraView uses [zlib](https://zlib.net/) for Photoshop composite images. Windows builds use zlib 1.4 and the Windows Imaging Component. The AVIF plugin is built with [libavif 1.4.2](https://github.com/AOMediaCodec/libavif/tree/v1.4.2) and [dav1d 1.5.5](https://download.videolan.org/pub/videolan/dav1d/1.5.5/). Their BSD notices, libyuv attribution and author credits are in codecs/licenses. The Windows portable copy includes them under licenses/AstraImageFormats. The optional CLIP preview uses the operating system's SQLite library.

The optional Windows photo plugin uses [libjxl 0.13.0](https://github.com/libjxl/libjxl/releases/tag/v0.13.0), Highway, Brotli, skcms and [OpenJPEG 2.5.4](https://github.com/uclouvain/openjpeg/releases/tag/v2.5.4). Their notices are in codecs/pro/licenses and the binary distribution's licenses/AstraPhotoFormats directory. The dependency build script records the exact source revisions and digests.

The Windows EXR plugin uses [OpenEXRCore 3.5.5](https://github.com/AcademySoftwareFoundation/openexr/releases/tag/v3.5.5), Imath, libdeflate, Zstandard and OpenJPH. See codecs/exr/licenses or licenses/AstraExr for their individual copyright, license and patent notices.

The optional BPG reader uses an unmodified, replaceable [libde265 1.1.3](https://github.com/strukturag/libde265/releases/tag/v1.1.3) DLL under LGPL-3.0-or-later. The binary package's licenses/AstraBpg directory includes its source, license and build instructions. Replacing this library and debugging those changes are permitted under its own license.

The optional Windows HEIC reader uses a replaceable [libheif 1.23.7](https://packages.debian.org/source/sid/libheif) DLL under LGPL-3.0-or-later with the same libde265 DLL as BPG. The package includes its unmodified source, copyright notices, license texts and offline rebuild instructions in licenses/AstraHeif. You may replace these libraries and reverse engineer the application to debug such changes.

On Debian the HEIC reader dynamically links the system [libheif](https://github.com/strukturag/libheif) and uses its libde265 decoder plugin. See /usr/share/doc/libheif1/copyright and /usr/share/doc/libheif-plugin-libde265/copyright for the Debian libraries’ notices and terms. The HEIC gain-map test files are synthetic charts made for this project.

On Debian the JPEG XR reader links the system [jxrlib](https://github.com/4creators/jxrlib) maintained by Debian (Microsoft Corp., BSD-2-Clause). The BPG reader links the system libde265. See /usr/share/doc/libjxr0t64/copyright and /usr/share/doc/libde265-0/copyright for their respective notices and terms.

The Windows camera RAW reader optionally uses a replaceable [LibRaw 0.22.3](https://www.libraw.org/download) DLL under LGPL-2.1-only. Its original source archive, copyright notices, license and offline rebuild instructions are included in licenses/AstraRaw. You may replace this DLL and reverse engineer the application to debug your modifications to it.

This software is based in part on the work of the Independent JPEG Group. The camera RAW DLL also contains [IJG JPEG 10](https://www.ijg.org/) and the inflate portion of [zlib 1.4](https://zlib.net/). Their full source archives, README.IJG and LICENSE.zlib are included in licenses/AstraRaw.

For JPEG XL compressed DNG sensor data the Windows plugin uses the decoder from [libjxl 0.13.0](https://github.com/libjxl/libjxl/releases/tag/v0.13.0) with Brotli, Highway and skcms. The offline sources, licenses, authors and patent notice are under licenses/AstraRaw/jxl. This code links into the image plugin separately from the replaceable LibRaw DLL.

On Debian 13 the DNG reader uses the distribution’s shared libjxl decoder. See /usr/share/doc/libjxl0.11/copyright for its notices.

On Debian 13 the camera RAW reader dynamically links the thread-safe [LibRaw](https://packages.debian.org/trixie/libraw23t64) library (libraw_r, LibRaw LLC, LGPL 2.1). Debian supplies the replaceable shared library and its license notices in /usr/share/doc/libraw23t64/copyright. You may replace the library and reverse engineer the application to debug those modifications.
