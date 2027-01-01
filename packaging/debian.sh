#!/usr/bin/env bash
# Build and validate a Debian 13 amd64 package without installing it.
# Run bash packaging/debian.sh [output-dir] from the source checkout.
# BUILD_DIR can be an existing, isolated AstraView CMake tree.
set -euo pipefail
umask 022

src=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
output=${1:-"$src/dist"}
name=astraview
arch=$(dpkg --print-architecture)
[[ $arch == amd64 ]] || { echo "AstraView targets amd64." >&2; exit 1; }
for tool in cmake ninja ctest pkg-config dpkg-shlibdeps dpkg-deb desktop-file-validate strip readelf; do
    command -v "$tool" >/dev/null || { echo "Required command missing: $tool" >&2; exit 1; }
done
pkg-config --atleast-version=1.2 libjxr || {
    echo "The Debian libjxr-dev package (pkg-config libjxr 1.2) is required." >&2; exit 1;
}
pkg-config --atleast-version=0.21.4 libraw_r || {
    echo "The Debian libraw-dev package (pkg-config libraw_r 0.21.4 or newer) is required." >&2; exit 1;
}
pkg-config --atleast-version=0.11 libjxl || {
    echo "The Debian libjxl-dev package (pkg-config libjxl 0.11 or newer) is required." >&2; exit 1;
}
if ! command -v 7zz >/dev/null && ! command -v 7z >/dev/null; then
    echo "The Debian 7zip package is required by archive tests." >&2
    exit 1
fi
mkdir -p -- "$output"
output=$(realpath -- "$output")
base=$(realpath -e -- "${TMPDIR:-/tmp}")
staging=$(mktemp -d "$base/astraview-package-XXXXXXXX")
cleanup() {
    if [[ $staging == "$base"/astraview-package-???????? && -d $staging && -O $staging &&
          ! -L $staging && $(realpath -e -- "$staging") == "$staging" ]]; then
        rm -rf -- "$staging"
    fi
}
trap cleanup EXIT
export HOME="$staging/home" TMPDIR="$staging/tmp" XDG_RUNTIME_DIR="$staging/runtime"
export XDG_CACHE_HOME="$staging/cache" XDG_CONFIG_HOME="$staging/config" XDG_DATA_HOME="$staging/data"
export LC_ALL=C.UTF-8
mkdir -m 700 -- "$HOME" "$TMPDIR" "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(stat -c %Y "$src/CMakeLists.txt")}
build=${BUILD_DIR:-"$staging/build"}
mkdir -p -- "$build"
build=$(realpath -- "$build")
# This package copies the build executable, so omit build-tree library paths at link time.
cmake -S "$src" -B "$build" -G Ninja -DASTRA_APPS=view -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
    -DCMAKE_SKIP_RPATH=ON
nice -n 10 cmake --build "$build" --target AstraView astra_view_test astra_view_prompt_test astra_view_gainmap_test \
    astra_view_heif_test astra_view_bpg_test astra_view_linux_test astra_view_bc6_test astra_view_jxr_test astra_view_raw_test astra_view_raw_extra_test --parallel 1
if [[ -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} && -z ${QT_QPA_PLATFORM:-} ]]; then
    export QT_QPA_PLATFORM=offscreen
fi
export ASTRA_VIEW_ICON="$src/art/view.png"
ASTRA_BPG_7Z=$(command -v 7zz || command -v 7z)
export ASTRA_BPG_7Z
ctest --test-dir "$build" -R '^view_(workflows|prompts|gainmap|heif|bpg|linux_rasters|bc6|jxr|camera_raw|raw_extra)$' -j1 --no-tests=error --output-on-failure --verbose

cd "$staging"
pkg="$staging/package"
doc="$pkg/usr/share/doc/$name"
exe="$pkg/usr/bin/$name"
install -Dm755 "$build/view/AstraView" "$exe"
strip --strip-unneeded "$exe"
dynamic=$(LC_ALL=C readelf -d "$exe")
if [[ $dynamic == *'(RPATH)'* || $dynamic == *'(RUNPATH)'* ]]; then
    echo "Unexpected runtime search path in packaged AstraView." >&2
    exit 1
fi
install -Dm644 "$src/packaging/$name.desktop" "$pkg/usr/share/applications/$name.desktop"
desktop-file-validate "$pkg/usr/share/applications/$name.desktop"
install -Dm644 "$src/packaging/astraview-bpg.xml" "$pkg/usr/share/mime/packages/astraview-bpg.xml"
install -Dm644 "$src/art/view.png" "$pkg/usr/share/icons/hicolor/256x256/apps/$name.png"
if [[ -f "$src/art/view.svg" ]]; then
    install -Dm644 "$src/art/view.svg" "$pkg/usr/share/icons/hicolor/scalable/apps/$name.svg"
fi
mkdir -p "$doc" "$pkg/DEBIAN" debian
{
    cat "$src/LICENSE"
    printf '\n\nQt 6, SQLite, zlib, libde265, libheif, JPEG XR, LibRaw, libjxl and 7-Zip are provided by Debian packages.\n'
    printf '%s\n' 'See /usr/share/doc/libqt6widgets6/copyright, /usr/share/doc/libsqlite3-0/copyright, /usr/share/doc/zlib1g/copyright, /usr/share/doc/libde265-0/copyright, /usr/share/doc/libheif1/copyright, /usr/share/doc/libheif-plugin-libde265/copyright, /usr/share/doc/libjxr0t64/copyright, /usr/share/doc/libraw23t64/copyright, /usr/share/doc/libjxl0.11/copyright and /usr/share/doc/7zip/copyright.'
} > "$doc/copyright"
gzip -9n < "$src/view/README.md" > "$doc/README.md.gz"
if [[ -f "$src/THIRD_PARTY.md" ]]; then
    gzip -9n < "$src/THIRD_PARTY.md" > "$doc/THIRD_PARTY.md.gz"
fi
cat > debian/control <<'EOF'
Source: astraview
Section: graphics
Priority: optional
Maintainer: AstraView contributors
Rules-Requires-Root: no

Package: astraview
Architecture: amd64
Depends: ${shlibs:Depends}, 7zip, qt6-qpa-plugins, libqt6svg6, qt6-image-formats-plugins, kimageformat6-plugins, libheif-plugin-libde265 (>= 1.23.4), libsqlite3-0, shared-mime-info
Description: AstraView image viewer
 Desktop viewer for photos, animated images, archives and comics.
EOF
# The security-limit symbols alone imply only 1.1.1. Require the patched
# Debian 13 library used for the BPG decoder, including on isolated builds.
cat > debian/shlibs.local <<'EOF'
libde265 0 libde265-0 (>= 1.1.3-0+deb13u1)
libjpegxr 0 libjxr0t64 (>= 1.2~git20170615.f752187)
libjxrglue 0 libjxr0t64 (>= 1.2~git20170615.f752187)
libraw_r 23 libraw23t64 (>= 0.21.4-2+deb13u1)
libjxl 0.11 libjxl0.11 (>= 0.11)
libheif 1 libheif1 (>= 1.23.4)
EOF
deps=$(dpkg-shlibdeps -O "$exe" | sed -n 's/^shlibs:Depends=//p')
[[ -n $deps ]] || { echo "Cannot resolve shared library dependencies." >&2; exit 1; }
[[ $deps == *"libde265-0 (>= 1.1.3-0+deb13u1)"* && $deps == *"libjxr0t64"* &&
   $deps == *"libraw23t64 (>= 0.21.4-2+deb13u1)"* && $deps == *"libjxl0.11"* && $deps == *"libheif1 (>= 1.23.4)"* ]] ||
    { echo "Missing decoder runtime dependencies." >&2; exit 1; }
size=$(du -sk "$pkg/usr" | cut -f1)
version=$("$exe" --version)
[[ $version == 'AstraView '* ]] || { echo "Unexpected application version." >&2; exit 1; }
version=${version#AstraView }
dpkg --validate-version "$version"
cat > "$pkg/DEBIAN/control" <<EOF
Package: $name
Version: $version
Section: graphics
Priority: optional
Architecture: $arch
Maintainer: AstraView contributors
Installed-Size: $size
Depends: $deps, 7zip, qt6-qpa-plugins, libqt6svg6, qt6-image-formats-plugins, kimageformat6-plugins, libheif-plugin-libde265 (>= 1.23.4), libsqlite3-0, shared-mime-info
Recommends: fonts-noto-cjk, qt6-translations-l10n, qt6-wayland
Suggests: 7zip-rar
Description: AstraView image viewer
 Browse photos and animated images, inspect EXIF, read comics in archives,
 adjust color and framing, and convert batches of images.
EOF
(cd "$pkg" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
filename="${name}_${version}_${arch}.deb"
dpkg-deb --build --root-owner-group --threads-max=1 -Zxz -z6 "$pkg" "$staging/$filename"
dpkg-deb --info "$staging/$filename"
dpkg-deb --raw-extract "$staging/$filename" "$staging/test-root"
(cd "$staging/test-root" && md5sum --check DEBIAN/md5sums)
[[ $("$staging/test-root/usr/bin/$name" --version) == "AstraView $version" ]]
install -m644 "$staging/$filename" "$output/$filename"
(cd "$output" && sha256sum "$filename" | tee "$filename.sha256")

