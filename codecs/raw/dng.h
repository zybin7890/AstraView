// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QByteArray>
#include <QSize>

namespace RawDng
{
// Select the sensor or an explicitly requested, matching enhanced layer.
// Never use a JPEG XL preview, mask or depth map as the raw image.
struct Plane
{
    quint32 ifd      = 0;
    int     channels = 0;
    bool    floating = false, jxl = false;
#ifdef Q_OS_LINUX
    bool deflated = false;
#endif
};
QByteArray legacyProbe ( const QByteArray& file, bool enhanced, qint64 available );
Plane      find ( const QByteArray& file, QSize sensor, bool enhanced = false );
bool       expand ( const QByteArray& file, QSize sensor, Plane plane, qint64 available, QByteArray& decoded );
} // namespace RawDng
