// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QByteArrayView>
#include <QImage>

// Only the first 2D surface at its largest mip level is presented to QImageReader.
class Dds
{
public:
    QSize parse ( QByteArrayView bytes );
    bool  read ( QByteArrayView bytes, QImage& image ) const;

    bool isBc6 () const
    {
        return layout == BC6U || layout == BC6S;
    }

private:
    enum Layout
    {
        Rgb,
        Luminance,
        Alpha,
        RedGreen,
        BC1,
        BC2,
        BC3,
        BC4,
        BC5,
        BC6U,
        BC6S,
        BC7
    };
    struct Channel
    {
        int     shift = 0;
        quint32 max   = 0;
        int     value ( quint32 pixel, int fallback = 0 ) const;
    };
    QSize   size;
    Layout  layout = Rgb;
    int     offset = 128, stride = 0, unit = 0;
    bool    premultiplied = false, opaque = false, snorm = false;
    Channel r, g, b, a;
    bool    masks ( quint32 bits, quint32 red, quint32 green, quint32 blue, quint32 alpha );
    bool    dxgi ( quint32 format );
    QRgb    finish ( QRgb pixel ) const;
    void    bc6 ( const uchar* src, quint16* pixels ) const;
    void    bc7 ( const uchar* src, QRgb* pixels ) const;
    void    block ( const uchar* src, QRgb* pixels ) const;
};
