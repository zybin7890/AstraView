// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "rasters.h"

#include <algorithm>
#include <array>
#include <QColorSpace>
#include <QtEndian>
#include <QVariant>

namespace view
{
namespace
{
// QOI v1.0, https://qoiformat.org/qoi-specification.pdf
// Keep input bounded even for files containing one RGBA literal per pixel.
class QoiInput
{
    QIODevice*               device;
    qint64                   remaining;
    std::array<uchar, 65536> buffer;
    int                      cursor = 0, end = 0;

public:
    explicit QoiInput ( QIODevice* source )
        : device ( source )
        , remaining ( source->size () - source->pos () - 8 )
    {
    }
    bool empty () const
    {
        return !remaining && cursor == end;
    }
    int get ()
    {
        if ( cursor == end )
        {
            if ( !remaining )
                return -1;
            const auto count = qMin<qint64> ( remaining, buffer.size () );
            if ( device->read ( reinterpret_cast<char*> ( buffer.data () ), count ) != count )
                return -1;
            remaining -= count;
            cursor = 0;
            end    = int ( count );
        }
        return buffer[ cursor++ ];
    }
};

class QoiHandler final : public QImageIOHandler
{
    mutable QSize size;
    mutable bool  linear = false;
    bool          done   = false;

    bool header () const
    {
        if ( !size.isEmpty () )
            return true;
        if ( !device () || device ()->isSequential () )
            return false;
        auto bytes = device ()->peek ( 14 );
        if ( bytes.size () != 14 || !bytes.startsWith ( "qoif" ) )
            return false;
        const auto w      = qFromBigEndian<quint32> ( bytes.constData () + 4 );
        const auto h      = qFromBigEndian<quint32> ( bytes.constData () + 8 );
        const auto pixels = quint64 ( w ) * h;
        if ( !pixels || pixels > 128U * 1024 * 1024 || ( bytes[ 12 ] != 3 && bytes[ 12 ] != 4 )
             || uchar ( bytes[ 13 ] ) > 1 )
            return false;
        const auto length = device ()->size () - device ()->pos () - 22;
        if ( length < qint64 ( ( pixels + 61 ) / 62 ) || length > qint64 ( 5 * pixels ) )
            return false;
        size   = QSize ( int ( w ), int ( h ) );
        linear = bytes[ 13 ] == 1;
        return true;
    }

public:
    bool canRead () const override
    {
        return !done && header ();
    }
    bool supportsOption ( ImageOption option ) const override
    {
        return option == Size;
    }
    QVariant option ( ImageOption option ) const override
    {
        if ( option == Size && header () )
            return size;
        return {};
    }
    bool read ( QImage* image ) override
    {
        if ( !image || !canRead () || device ()->skip ( 14 ) != 14 )
            return false;
        done = true;
        QImage out;
        if ( !allocateImage ( size, QImage::Format_ARGB32, &out ) )
            return false;
        QoiInput             stream ( device () );
        std::array<QRgb, 64> index{};
        QRgb                 pixel = qRgba ( 0, 0, 0, 255 );
        auto                 dest  = reinterpret_cast<QRgb*> ( out.bits () );
        const auto           end   = dest + size.width () * size.height ();
        while ( dest < end )
        {
            const int tag = stream.get ();
            if ( tag < 0 )
                return false;
            int count = 1;
            if ( tag >= 0xfe )
            {
                const int r = stream.get (), g = stream.get (), b = stream.get ();
                const int a = tag == 0xff ? stream.get () : qAlpha ( pixel );
                if ( ( r | g | b | a ) < 0 )
                    return false;
                pixel = qRgba ( r, g, b, a );
            }
            else if ( tag < 0x40 )
            {
                pixel = index[ tag ];
            }
            else if ( tag < 0x80 )
            {
                pixel = qRgba (
                    uchar ( qRed ( pixel ) + ( ( tag >> 4 ) & 3 ) - 2 ),
                    uchar ( qGreen ( pixel ) + ( ( tag >> 2 ) & 3 ) - 2 ),
                    uchar ( qBlue ( pixel ) + ( tag & 3 ) - 2 ),
                    qAlpha ( pixel )
                );
            }
            else if ( tag < 0xc0 )
            {
                const int delta = stream.get (), dg = ( tag & 63 ) - 32;
                if ( delta < 0 )
                    return false;
                pixel = qRgba (
                    uchar ( qRed ( pixel ) + dg + ( delta >> 4 ) - 8 ),
                    uchar ( qGreen ( pixel ) + dg ),
                    uchar ( qBlue ( pixel ) + dg + ( delta & 15 ) - 8 ),
                    qAlpha ( pixel )
                );
            }
            else
            {
                count = ( tag & 63 ) + 1;
                if ( count > end - dest )
                    return false;
            }
            const int slot =
                ( qRed ( pixel ) * 3 + qGreen ( pixel ) * 5 + qBlue ( pixel ) * 7 + qAlpha ( pixel ) * 11 ) & 63;
            index[ slot ] = pixel;
            dest          = std::fill_n ( dest, count, pixel );
        }
        if ( !stream.empty () || device ()->read ( 8 ) != QByteArray ( "\0\0\0\0\0\0\0\1", 8 ) )
            return false;
        out.setColorSpace ( linear ? QColorSpace::SRgbLinear : QColorSpace::SRgb );
        *image = std::move ( out );
        return true;
    }
};
} // namespace
QImageIOHandler* qoiReader ()
{
    return new QoiHandler;
}
} // namespace view
