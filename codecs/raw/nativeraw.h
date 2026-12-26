// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <QImage>

namespace NativeRaw
{
bool probe ( const QByteArray& file, QSize& size, int& orientation, bool* unsupported = nullptr );
bool read ( const QByteArray& file, QSize size, QSize target, QImage& out );
} // namespace NativeRaw
