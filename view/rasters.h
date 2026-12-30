// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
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
