// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <atomic>
#include <QImage>

namespace view::hdr
{
struct GainMap;
struct Mapping
{
    int  referenceWhite = 203; // SDR diffuse white in cd/m²
    int  exposureTenths = 0;
    bool useGainMap     = false;
};
enum class Output
{
    Sdr,
    ScRgb
};
bool    supported ( const QImage& encoded );
QString description ( const QImage& encoded );
QImage  convert (
    const QImage&           encoded,
    Mapping                 options = {},
    Output                  target  = Output::Sdr,
    const std::atomic_bool* cancel  = nullptr
);
QImage compose (
    const GainMap&          gain,
    Mapping                 options,
    Output                  target    = Output::Sdr,
    const std::atomic_bool* cancel    = nullptr,
    float                   whiteNits = 203,
    float                   peakNits  = 0
);
} // namespace view::hdr
