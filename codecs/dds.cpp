// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "dds.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <QColorSpace>
#include <QImageIOHandler>
#include <QtEndian>
#ifdef Q_OS_WIN
#include <dxgiformat.h>
#endif

namespace
{
#ifndef Q_OS_WIN
// Wire values of the DXGI_FORMAT field in a DDS_HEADER_DXT10, limited
// to layouts this decoder handles. No DirectX runtime is needed.
enum : quint32
{
    DXGI_FORMAT_R10G10B10A2_UNORM   = 24,
    DXGI_FORMAT_R8G8B8A8_UNORM      = 28,
    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB = 29,
    DXGI_FORMAT_R8G8_UNORM          = 49,
    DXGI_FORMAT_R16_UNORM           = 56,
    DXGI_FORMAT_R8_UNORM            = 61,
    DXGI_FORMAT_A8_UNORM            = 65,
    DXGI_FORMAT_BC1_TYPELESS        = 70,
    DXGI_FORMAT_BC1_UNORM           = 71,
    DXGI_FORMAT_BC1_UNORM_SRGB      = 72,
    DXGI_FORMAT_BC2_TYPELESS        = 73,
    DXGI_FORMAT_BC2_UNORM           = 74,
    DXGI_FORMAT_BC2_UNORM_SRGB      = 75,
    DXGI_FORMAT_BC3_TYPELESS        = 76,
    DXGI_FORMAT_BC3_UNORM           = 77,
    DXGI_FORMAT_BC3_UNORM_SRGB      = 78,
    DXGI_FORMAT_BC4_TYPELESS        = 79,
    DXGI_FORMAT_BC4_UNORM           = 80,
    DXGI_FORMAT_BC4_SNORM           = 81,
    DXGI_FORMAT_BC5_TYPELESS        = 82,
    DXGI_FORMAT_BC5_UNORM           = 83,
    DXGI_FORMAT_BC5_SNORM           = 84,
    DXGI_FORMAT_B5G6R5_UNORM        = 85,
    DXGI_FORMAT_B5G5R5A1_UNORM      = 86,
    DXGI_FORMAT_B8G8R8A8_UNORM      = 87,
    DXGI_FORMAT_B8G8R8X8_UNORM      = 88,
    DXGI_FORMAT_B8G8R8A8_UNORM_SRGB = 91,
    DXGI_FORMAT_B8G8R8X8_UNORM_SRGB = 93,
    DXGI_FORMAT_BC6H_TYPELESS       = 94,
    DXGI_FORMAT_BC6H_UF16           = 95,
    DXGI_FORMAT_BC6H_SF16           = 96,
    DXGI_FORMAT_BC7_TYPELESS        = 97,
    DXGI_FORMAT_BC7_UNORM           = 98,
    DXGI_FORMAT_BC7_UNORM_SRGB      = 99,
    DXGI_FORMAT_B4G4R4A4_UNORM      = 115
};
#endif
QRgb rgb565 ( quint16 code )
{
    const int r = code >> 11, g = ( code >> 5 ) & 63, b = code & 31;
    return qRgb ( ( r << 3 ) | ( r >> 2 ), ( g << 2 ) | ( g >> 4 ), ( b << 3 ) | ( b >> 2 ) );
}

QRgb blend ( QRgb x, QRgb y, int nx, int ny )
{
    const auto mix = [ & ] ( int a, int b )
    {
        return ( nx * a + ny * b ) / ( nx + ny );
    };
    return qRgb (
        mix ( qRed ( x ), qRed ( y ) ),
        mix ( qGreen ( x ), qGreen ( y ) ),
        mix ( qBlue ( x ), qBlue ( y ) )
    );
}

// BC3 alpha, BC4 and each of the two BC5 channels use the same 3-bit indices.
void channelBlock ( const uchar* src, int* values, bool snorm = false )
{
    auto endpoint = [ & ] ( uchar v )
    {
        return snorm ? qMax ( -127, int ( qint8 ( v ) ) ) : int ( v );
    };
    const int x = endpoint ( src[ 0 ] ), y = endpoint ( src[ 1 ] );
    int       table[ 8 ] = { x, y, 0, 0, 0, 0, snorm ? -127 : 0, snorm ? 127 : 255 };
    const int steps      = x > y ? 7 : 5;
    for ( int i = 1; i < steps; ++i )
        table[ i + 1 ] = ( ( steps - i ) * x + i * y ) / steps;
    auto indices = qFromLittleEndian<quint64> ( src ) >> 16;
    for ( int i = 0; i < 16; ++i, indices >>= 3 )
    {
        const auto v = table[ indices & 7 ];
        values[ i ]  = snorm ? ( ( v + 127 ) * 255 + 127 ) / 254 : v;
    }
}
} // namespace

int Dds::Channel::value ( quint32 pixel, int fallback ) const
{
    if ( !max )
        return fallback;
    const auto v = ( pixel >> shift ) & max;
    return max == 255 ? int ( v ) : int ( ( quint64 ( v ) * 255 + max / 2 ) / max );
}

bool Dds::masks ( quint32 bits, quint32 red, quint32 green, quint32 blue, quint32 alpha )
{
    if ( bits != 8 && bits != 16 && bits != 24 && bits != 32 )
        return false;
    if ( layout == Rgb && ( !red || !green || !blue ) )
        return false;
    if ( ( layout == Luminance && !red ) || ( layout == Alpha && !alpha ) )
        return false;
    unit            = int ( bits / 8 );
    quint32    used = 0;
    const auto set  = [ & ] ( Channel& c, quint32 mask )
    {
        if ( !mask )
            return true;
        if ( ( mask & used ) || ( quint64 ( mask ) >> bits ) )
            return false;
        used |= mask;
        c.shift = std::countr_zero ( mask );
        c.max   = mask >> c.shift;
        return ( c.max & ( c.max + 1 ) ) == 0;
    };
    return set ( r, red ) && set ( g, green ) && set ( b, blue ) && set ( a, alpha );
}

bool Dds::dxgi ( quint32 type )
{
    switch ( type )
    {
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
        layout = BC1;
        return true;
    case DXGI_FORMAT_BC2_TYPELESS:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
        layout = BC2;
        return true;
    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
        layout = BC3;
        return true;
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        layout = BC4;
        snorm  = type == DXGI_FORMAT_BC4_SNORM;
        return true;
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
        layout = BC5;
        snorm  = type == DXGI_FORMAT_BC5_SNORM;
        return true;
    case DXGI_FORMAT_BC6H_TYPELESS: // Assume unsigned for a surface without a typed view.
    case DXGI_FORMAT_BC6H_UF16:
    case DXGI_FORMAT_BC6H_SF16:
        layout = type == DXGI_FORMAT_BC6H_SF16 ? BC6S : BC6U;
        return true;
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
        layout = BC7;
        return true;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return masks ( 32, 0xff, 0xff00, 0xff0000, 0xff000000 );
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return masks ( 32, 0xff0000, 0xff00, 0xff, 0xff000000 );
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        return masks ( 32, 0xff0000, 0xff00, 0xff, 0 );
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return masks ( 32, 1023, 0xffc00, 0x3ff00000, 0xc0000000 );
    case DXGI_FORMAT_B5G6R5_UNORM:
        return masks ( 16, 0xf800, 0x7e0, 0x1f, 0 );
    case DXGI_FORMAT_B5G5R5A1_UNORM:
        return masks ( 16, 0x7c00, 0x3e0, 0x1f, 0x8000 );
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return masks ( 16, 0xf00, 0xf0, 0xf, 0xf000 );
    case DXGI_FORMAT_R8_UNORM:
        layout = Luminance;
        return masks ( 8, 255, 0, 0, 0 );
    case DXGI_FORMAT_R16_UNORM:
        layout = Luminance;
        return masks ( 16, 65535, 0, 0, 0 );
    case DXGI_FORMAT_A8_UNORM:
        layout = Alpha;
        return masks ( 8, 0, 0, 0, 255 );
    case DXGI_FORMAT_R8G8_UNORM:
        layout = RedGreen;
        return masks ( 16, 255, 0xff00, 0, 0 );
    default:
        return false;
    }
}

QSize Dds::parse ( QByteArrayView bytes )
{
    if ( bytes.size () < 128 || !bytes.startsWith ( "DDS " ) )
        return {};
    const auto field = [ & ] ( int index )
    {
        return qFromLittleEndian<quint32> ( bytes.data () + index );
    };
    if ( field ( 4 ) != 124 || field ( 76 ) != 32 )
        return {};
    const auto w = field ( 16 ), h = field ( 12 ), flags = field ( 80 );
    if ( !w || !h || w > 65535 || h > 65535 || quint64 ( w ) * h > ( 128u << 20 ) )
        return {};
    if ( flags & 4 )
    {
        const auto code = bytes.sliced ( 84, 4 );
        if ( code == "DX10" )
        {
            // Some encoders leave arraySize zero for a single surface. Never
            // use that field for allocation or address arithmetic.
            if ( bytes.size () < 148 || field ( 132 ) != 3 || !dxgi ( field ( 128 ) ) )
                return {};
            offset        = 148;
            premultiplied = ( field ( 144 ) & 7 ) == 2;
            opaque        = ( field ( 144 ) & 7 ) == 3;
        }
        else if ( code == "DXT1" )
            layout = BC1;
        else if ( code == "DXT2" || code == "DXT3" )
        {
            layout        = BC2;
            premultiplied = code == "DXT2";
        }
        else if ( code == "DXT4" || code == "DXT5" )
        {
            layout        = BC3;
            premultiplied = code == "DXT4";
        }
        else if ( code == "ATI1" || code == "BC4U" || code == "BC4S" )
        {
            layout = BC4;
            snorm  = code == "BC4S";
        }
        else if ( code == "ATI2" || code == "BC5U" || code == "BC5S" )
        {
            layout = BC5;
            snorm  = code == "BC5S";
        }
        else
            return {};
    }
    else
    {
        const auto alpha = ( flags & 1 ) ? field ( 104 ) : 0u;
        if ( flags & 0x40 )
        {
            if ( !masks ( field ( 88 ), field ( 92 ), field ( 96 ), field ( 100 ), alpha ) )
                return {};
        }
        else if ( flags & 0x20000 )
        {
            layout = Luminance;
            // Pillow may write high-byte masks for tightly packed L8/LA8.
            const auto bits = field ( 88 );
            if ( bits == 8 && field ( 92 ) == 0xff000000 && !alpha )
            {
                if ( !masks ( 8, 255, 0, 0, 0 ) )
                    return {};
            }
            else if ( bits == 16 && field ( 92 ) == 255 && alpha == 0xff000000 )
            {
                if ( !masks ( 16, 255, 0, 0, 0xff00 ) )
                    return {};
            }
            else if ( !masks ( bits, field ( 92 ), 0, 0, alpha ) )
                return {};
        }
        else if ( flags & 2 )
        {
            layout = Alpha;
            if ( !masks ( field ( 88 ), 0, 0, 0, field ( 104 ) ) )
                return {};
        }
        else
            return {};
    }
    // Validate the complete top level before any allocation or block access.
    const auto available = quint64 ( bytes.size () - offset );
    if ( layout >= BC1 )
    {
        unit   = layout == BC1 || layout == BC4 ? 8 : 16;
        stride = int ( ( w + 3 ) / 4 ) * unit;
        if ( quint64 ( stride ) * ( ( h + 3 ) / 4 ) > available )
            return {};
    }
    else
    {
        const auto pitch = ( field ( 8 ) & 8 ) ? field ( 20 ) : w * unit;
        if ( pitch < w * unit || quint64 ( pitch ) * h > available )
            return {};
        stride = int ( pitch );
    }
    return size = QSize ( int ( w ), int ( h ) );
}

QRgb Dds::finish ( QRgb pixel ) const
{
    if ( opaque )
        return pixel | 0xff000000;
    if ( !premultiplied )
        return pixel;
    const int alpha = qAlpha ( pixel );
    if ( !alpha )
        return 0;
    const auto straight = [ alpha ] ( int v )
    {
        return qMin ( 255, ( v * 255 + alpha / 2 ) / alpha );
    };
    return qRgba ( straight ( qRed ( pixel ) ), straight ( qGreen ( pixel ) ), straight ( qBlue ( pixel ) ), alpha );
}

void Dds::block ( const uchar* src, QRgb* pixels ) const
{
    if ( layout == BC7 )
    {
        bc7 ( src, pixels );
        return;
    }
    int first[ 16 ], second[ 16 ];
    if ( layout == BC4 || layout == BC5 )
    {
        channelBlock ( src, first, snorm );
        if ( layout == BC5 )
            channelBlock ( src + 8, second, snorm );
        for ( int i = 0; i < 16; ++i )
            pixels[ i ] =
                layout == BC4 ? qRgb ( first[ i ], first[ i ], first[ i ] ) : qRgb ( first[ i ], second[ i ], 0 );
        return;
    }
    const auto colors = layout == BC1 ? src : src + 8;
    const auto x = qFromLittleEndian<quint16> ( colors ), y = qFromLittleEndian<quint16> ( colors + 2 );
    QRgb       palette[ 4 ] = { rgb565 ( x ), rgb565 ( y ), 0, 0 };
    if ( layout == BC1 && x <= y )
        palette[ 2 ] = blend ( palette[ 0 ], palette[ 1 ], 1, 1 );
    else
    {
        palette[ 2 ] = blend ( palette[ 0 ], palette[ 1 ], 2, 1 );
        palette[ 3 ] = blend ( palette[ 0 ], palette[ 1 ], 1, 2 );
    }
    if ( layout == BC3 )
        channelBlock ( src, first );
    auto indices = qFromLittleEndian<quint32> ( colors + 4 );
    for ( int i = 0; i < 16; ++i, indices >>= 2 )
    {
        QRgb c = palette[ indices & 3 ];
        if ( layout != BC1 )
        {
            const int alpha = layout == BC2 ? ( ( src[ i / 2 ] >> ( 4 * ( i % 2 ) ) ) & 15 ) * 17 : first[ i ];
            c               = ( c & 0xffffff ) | ( quint32 ( alpha ) << 24 );
        }
        pixels[ i ] = finish ( c );
    }
}

bool Dds::read ( QByteArrayView bytes, QImage& image ) const
{
    const auto format = isBc6 () ? QImage::Format_RGBX16FPx4 : QImage::Format_ARGB32;
    if ( !QImageIOHandler::allocateImage ( size, format, &image ) )
        return false;
    const auto base = reinterpret_cast<const uchar*> ( bytes.data () + offset );
    if ( isBc6 () )
    {
        quint16 pixels[ 16 * 4 ];
        for ( int y = 0; y < size.height (); y += 4 )
        {
            auto src = base + ( y / 4 ) * stride;
            for ( int x = 0; x < size.width (); x += 4, src += unit )
            {
                bc6 ( src, pixels );
                for ( int j = 0; j < qMin ( 4, size.height () - y ); ++j )
                    std::memcpy (
                        image.scanLine ( y + j ) + 8 * x,
                        pixels + 16 * j,
                        8 * qMin ( 4, size.width () - x )
                    );
            }
        }
        image.setColorSpace ( QColorSpace::SRgbLinear );
        image.setText ( "DdsBc6h", layout == BC6S ? "SF16" : "UF16" );
        return true;
    }
    if ( layout >= BC1 )
    {
        QRgb pixels[ 16 ];
        for ( int y = 0; y < size.height (); y += 4 )
        {
            auto src = base + ( y / 4 ) * stride;
            for ( int x = 0; x < size.width (); x += 4, src += unit )
            {
                block ( src, pixels );
                for ( int j = 0; j < qMin ( 4, size.height () - y ); ++j )
                    std::copy_n (
                        pixels + 4 * j,
                        qMin ( 4, size.width () - x ),
                        reinterpret_cast<QRgb*> ( image.scanLine ( y + j ) ) + x
                    );
            }
        }
    }
    else
    {
        for ( int y = 0; y < size.height (); ++y )
        {
            auto src = base + y * stride;
            auto row = reinterpret_cast<QRgb*> ( image.scanLine ( y ) );
            for ( int x = 0; x < size.width (); ++x, src += unit )
            {
                quint32 p = 0;
                for ( int j = 0; j < unit; ++j )
                    p |= quint32 ( src[ j ] ) << ( j * 8 );
                const int red   = r.value ( p, 255 );
                const int green = layout == Luminance ? red : g.value ( p, layout == Alpha ? 255 : 0 );
                const int blue  = layout == Luminance ? red : b.value ( p, layout == Alpha ? 255 : 0 );
                row[ x ]        = finish ( qRgba ( red, green, blue, a.value ( p, 255 ) ) );
            }
        }
    }
    image.setColorSpace ( QColorSpace::SRgb );
    return true;
}
