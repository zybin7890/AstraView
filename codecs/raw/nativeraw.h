// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QImage>

namespace NativeRaw
{
bool probe ( const QByteArray& file, QSize& size, int& orientation, int& floatChannels, bool* unsupported = nullptr );
bool read ( const QByteArray& file, QSize size, QSize target, QImage& out, bool original, bool& enhanced );
} // namespace NativeRaw
