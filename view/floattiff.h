// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "source.h"

namespace view
{
// Leave unrelated TIFF layouts to the ordinary Qt handler.
bool   readFloatTiff ( QIODevice&, Photo&, bool original, bool autoRotate, int thumbSide, const Cancel& );
QImage floatPreview ( const QImage& samples, int orientation, int side, const Cancel& );
} // namespace view
