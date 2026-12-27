// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <array>
#include <atomic>
#include <QImage>
#include <QTransform>

namespace view::hdr
{
struct GainMap
{
    struct Channel
    {
        float minimum = 0, maximum = 0, gamma = 1, sdrOffset = 1.f / 64, hdrOffset = 1.f / 64;
        bool  operator== ( const Channel& ) const = default;
    };
    std::array<Channel, 3> channels;
    float                  capacityMin = 0, capacityMax = 0;
    bool                   iso = false, apple = false, useBaseColor = true;
    QImage                 samples, base, sdr; // base precedes optional SDR color management; images share storage.
    bool                   valid () const
    {
        return !samples.isNull ();
    }
    QString title () const
    {
        return apple ? "Apple HDR JPEG" : "Ultra HDR JPEG";
    }
    QString   description () const;
    qsizetype cost ( const QImage& displayed ) const;
};

// Called only after Qt has decoded the primary JPEG. Never look beyond this device.
GainMap readGainMap (
    QIODevice&              device,
    QByteArrayView          header,
    const QImage&           base,
    const QTransform&       orientation,
    const std::atomic_bool* cancel = nullptr
);
} // namespace view::hdr
