// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <QImageIOHandler>

namespace view
{
inline constexpr char pngSignature[] = "\x89PNG\r\n\x1a\n";
bool                  hasAnimationControl ( QIODevice* device );
QImage                pngPoster ( QIODevice* device, int thumbSide = 0 );
QImageIOHandler*      animatedPngReader ();
QImageIOHandler*      qoiReader ();
} // namespace view
