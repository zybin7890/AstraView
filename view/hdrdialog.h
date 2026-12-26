// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include "hdr.h"

class QWidget;

namespace view::hdr
{
// Return the full-size SDR rendering only when the user explicitly applies it.
QImage edit ( QWidget* parent, QImage source, const QImage& current, Mapping& options, const GainMap& gain );
} // namespace view::hdr
