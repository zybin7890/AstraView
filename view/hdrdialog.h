// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "hdr.h"

class QWidget;

namespace view::hdr
{
// Return the full-size SDR rendering only when the user explicitly applies it.
QImage edit ( QWidget* parent, QImage source, const QImage& current, Mapping& options, const GainMap& gain );
} // namespace view::hdr
