// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include "source.h"

namespace view
{
// Leave unrelated TIFF layouts to the ordinary Qt handler.
bool   readFloatTiff ( QIODevice&, Photo&, bool original, bool autoRotate, int thumbSide, const Cancel& );
QImage floatPreview ( const QImage& samples, int orientation, int side, const Cancel& );
} // namespace view
