// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <memory>
#include <QImage>
#include <QtGui/qwindowdefs.h>

namespace view::hdr
{
struct Display
{
    quintptr monitor = 0;
    bool     known = false, active = false;
    int      bits = 0;
    float    peak = 0, fullFrame = 0, sdrWhite = 0;
};
Display displayFor ( WId id );

// The caller owns the native window and must keep it alive until reset().
class Presenter
{
public:
    Presenter ();
    ~Presenter ();
    void reset ();
    bool present ( WId id, const QImage& frame, QString& error, QImage* readback = nullptr );

private:
    struct Device;
    std::unique_ptr<Device> device;
};
} // namespace view::hdr
