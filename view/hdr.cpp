// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "hdr.h"

#include "gainmap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <QColorSpace>
#include <QColorTransform>
#include <QtCore/qfloat16.h>
#include <QtGui/qrgbafloat.h>

namespace view::hdr
{
namespace
{
using Transfer  = QColorSpace::TransferFunction;
using Primaries = QColorSpace::Primaries;
struct Rgb
{
    float r, g, b;
};
struct Matrix
{
    Rgb rows[ 3 ];
    Rgb transform ( Rgb v ) const
    {
        auto dot = [ = ] ( const Rgb& a )
        {
            return v.r * a.r + v.g * a.g + v.b * a.b;
        };
        return { dot ( rows[ 0 ] ), dot ( rows[ 1 ] ), dot ( rows[ 2 ] ) };
    }
};
Matrix toRec709 ( Primaries p )
{
    // D65 RGB to XYZ, followed by XYZ to linear sRGB, with no gamut clipping.
    if ( p == Primaries::Bt2020 )
        return {
            { { 1.660491f, -.587641f, -.072850f },
                { -.124550f, 1.132900f, -.008350f },
                { -.018151f, -.100579f, 1.118730f } }
        };
    if ( p == Primaries::DciP3D65 )
        return {
            { { 1.224940f, -.224940f, 0.f }, { -.042057f, 1.042057f, 0.f }, { -.019638f, -.078636f, 1.098274f } }
        };
    return { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
}
double pqLuminance ( double code )
{
    // BT.2100 PQ EOTF. This result is absolute luminance in cd/m².
    constexpr double m1 = 2610. / 16384., m2 = 2523. / 32.;
    constexpr double c1 = 3424. / 4096., c2 = 2413. / 128., c3 = 2392. / 128.;
    const double     p = std::pow ( code, 1. / m2 );
    return 10000. * std::pow ( std::max ( p - c1, 0. ) / ( c2 - c3 * p ), 1. / m1 );
}
double hlgScene ( double code )
{
    // BT.2100 HLG inverse OETF. The display OOTF must use the complete RGB triplet.
    constexpr double a = .17883277, b = .28466892, c = .55991073;
    return code <= .5 ? code * code / 3. : ( std::exp ( ( code - c ) / a ) + b ) / 12.;
}
struct Tables
{
    std::array<float, 65536>   pq, hlg;
    std::array<quint16, 65536> srgb;
    Tables ()
    {
        for ( int i = 0; i < 65536; ++i )
        {
            const double x     = i / 65535.;
            pq[ i ]            = float ( pqLuminance ( x ) );
            hlg[ i ]           = float ( hlgScene ( x ) );
            const auto encoded = x <= .0031308 ? 12.92 * x : 1.055 * std::pow ( x, 1. / 2.4 ) - .055;
            srgb[ i ]          = quint16 ( std::lround ( encoded * 65535. ) );
        }
    }
    quint16 encode ( float x ) const
    {
        if ( x <= .0031308f )
            return quint16 ( std::max ( x, 0.f ) * ( 12.92f * 65535.f ) + .5f );
        return srgb[ std::min ( 65535, int ( x * 65535.f + .5f ) ) ];
    }
};
const Tables& tables ()
{
    static const Tables value;
    return value;
}
float luminance ( Rgb c )
{
    return c.r * .212639f + c.g * .715169f + c.b * .072192f;
}
Rgb mapSdr ( Rgb v, float y, float scale )
{
    if ( y <= 0 )
        return {};
    // A linear toe with a smooth highlight shoulder. Map luminance only, then
    // reduce chroma towards the mapped neutral until all channels are in gamut.
    const float x      = y * scale;
    const float mapped = x <= .5f ? x : 1.f - .25f / x;
    const float gain   = mapped / y;
    v                  = { v.r * gain, v.g * gain, v.b * gain };
    float       chroma = 1.f;
    const float lo = std::min ( { v.r, v.g, v.b } ), hi = std::max ( { v.r, v.g, v.b } );
    if ( lo < 0 )
        chroma = mapped / ( mapped - lo );
    if ( hi > 1 )
        chroma = std::min ( chroma, ( 1.f - mapped ) / ( hi - mapped ) );
    auto fit = [ = ] ( float channel )
    {
        return mapped + ( channel - mapped ) * chroma;
    };
    return { fit ( v.r ), fit ( v.g ), fit ( v.b ) };
}
} // namespace
bool supported ( const QImage& encoded )
{
    if ( encoded.format () == QImage::Format_RGBX16FPx4 )
        return encoded.colorSpace () == QColorSpace::SRgbLinear && !encoded.text ( "DdsBc6h" ).isEmpty ();
    if ( encoded.format () != QImage::Format_RGBA64 )
        return false;
    auto tf = encoded.colorSpace ().transferFunction ();
    return tf == Transfer::St2084 || tf == Transfer::Hlg;
}
QString description ( const QImage& encoded )
{
    if ( encoded.format () == QImage::Format_RGBX16FPx4 )
        return QString ( "BC6H %1 · 线性 sRGB（推定）" ).arg ( encoded.text ( "DdsBc6h" ) );
    auto       cs    = encoded.colorSpace ();
    const auto space = cs.primaries () == Primaries::Bt2020   ? "BT.2020"
                     : cs.primaries () == Primaries::DciP3D65 ? "P3-D65"
                                                              : "BT.709";
    const auto tf    = cs.transferFunction () == Transfer::St2084 ? "PQ" : "HLG";
    const auto bits  = encoded.text ( "AvifSourceDepth" );
    return QString ( "%1 · %2%3%4" )
        .arg (
            tf,
            space,
            encoded.text ( "AvifAssumedPrimaries" ).isEmpty () ? "" : "（推定）",
            bits.isEmpty () ? QString () : " · " + bits + " 位"
        );
}
QImage convert ( const QImage& encoded, Mapping options, Output target, const std::atomic_bool* cancel )
{
    if ( !supported ( encoded ) || ( cancel && cancel->load ( std::memory_order_relaxed ) ) )
        return {};
    const auto& tables   = hdr::tables ();
    auto        cs       = encoded.colorSpace ();
    const bool  pq       = cs.transferFunction () == Transfer::St2084;
    const auto& linear   = pq ? tables.pq : tables.hlg;
    const auto  matrix   = toRec709 ( cs.primaries () );
    const auto  exposure = std::exp2 ( float ( std::clamp ( options.exposureTenths, -30, 30 ) ) * .1f );
    const auto  scale    = exposure / float ( std::clamp ( options.referenceWhite, 80, 400 ) );
    const bool  native   = target == Output::ScRgb;
    QImage      image ( encoded.size (), native ? QImage::Format_RGBA16FPx4 : QImage::Format_RGBA64 );
    if ( image.isNull () )
        return {};
    image.setColorSpace ( native ? QColorSpace::SRgbLinear : QColorSpace::SRgb );
    for ( int y = 0; y < encoded.height (); ++y )
    {
        if ( cancel && cancel->load ( std::memory_order_relaxed ) )
            return {};
        auto row = image.scanLine ( y );
        if ( encoded.format () == QImage::Format_RGBX16FPx4 )
        {
            // DDS has no absolute light level. Treat scene-linear 1.0 as 203 nits.
            // Preserve signed values in the source and scRGB, not in the SDR luminance.
            constexpr float diffuse = 203.f;
            const auto*     in      = reinterpret_cast<const qfloat16*> ( encoded.constScanLine ( y ) );
            for ( int x = 0; x < encoded.width (); ++x, in += 4 )
            {
                if ( native )
                {
                    auto* dest = reinterpret_cast<qfloat16*> ( row ) + 4 * x;
                    for ( int c = 0; c < 3; ++c )
                        dest[ c ] = qfloat16 (
                            std::clamp ( float ( in[ c ] ) * ( exposure * diffuse / 80.f ), -65504.f, 65504.f )
                        );
                    dest[ 3 ] = qfloat16 ( 1.f );
                }
                else
                {
                    const Rgb v{
                        std::max ( 0.f, float ( in[ 0 ] ) ),
                        std::max ( 0.f, float ( in[ 1 ] ) ),
                        std::max ( 0.f, float ( in[ 2 ] ) )
                    };
                    const auto m                            = mapSdr ( v, luminance ( v ), scale * diffuse );
                    reinterpret_cast<QRgba64*> ( row )[ x ] = QRgba64::fromRgba64 (
                        tables.encode ( m.r ),
                        tables.encode ( m.g ),
                        tables.encode ( m.b ),
                        65535
                    );
                }
            }
            continue;
        }
        auto in = reinterpret_cast<const QRgba64*> ( encoded.constScanLine ( y ) );
        for ( int x = 0; x < encoded.width (); ++x )
        {
            const auto pixel = in[ x ];
            auto v = matrix.transform ( { linear[ pixel.red () ], linear[ pixel.green () ], linear[ pixel.blue () ] } );
            auto nits = luminance ( v );
            if ( !pq )
            {
                // Reference HLG display: 1000 cd/m² white, zero black, system gamma 1.2.
                const float gain = 1000.f * std::pow ( std::max ( nits, 0.f ), .2f );
                v                = { v.r * gain, v.g * gain, v.b * gain };
                nits *= gain;
            }
            if ( native )
            {
                // Windows scRGB 1.0 is 80 cd/m². Composite alpha on black and
                // retain negative components and super-white linear light.
                auto       dest   = reinterpret_cast<qfloat16*> ( row ) + 4 * x;
                const auto factor = ( exposure / ( 80.f * 65535.f ) ) * pixel.alpha ();
                dest[ 0 ]         = qfloat16 ( v.r * factor );
                dest[ 1 ]         = qfloat16 ( v.g * factor );
                dest[ 2 ]         = qfloat16 ( v.b * factor );
                dest[ 3 ]         = qfloat16 ( 1.f );
            }
            else
            {
                const auto m                            = mapSdr ( v, nits, scale );
                reinterpret_cast<QRgba64*> ( row )[ x ] = QRgba64::fromRgba64 (
                    tables.encode ( m.r ),
                    tables.encode ( m.g ),
                    tables.encode ( m.b ),
                    pixel.alpha ()
                );
            }
        }
    }
    return image;
}

namespace
{
struct FilterLocation
{
    int   first, second;
    float fraction;
};
FilterLocation location ( int i, int dstSize, int sourceSize )
{
    const float pos   = std::clamp ( float ( ( i + .5 ) * sourceSize / dstSize - .5 ), 0.f, float ( sourceSize - 1 ) );
    const int   first = int ( pos );
    return { first, std::min ( first + 1, sourceSize - 1 ), pos - first };
}
Matrix linearMatrix ( const QColorSpace& src, const QColorSpace& dst )
{
    if ( src == dst )
        return { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
    const auto t = src.transformationToColorSpace ( dst );
    // Both spaces are linear, so the images of the three basis vectors form the matrix.
    const auto r = t.map ( QRgbaFloat32{ 1, 0, 0, 1 } );
    const auto g = t.map ( QRgbaFloat32{ 0, 1, 0, 1 } );
    const auto b = t.map ( QRgbaFloat32{ 0, 0, 1, 1 } );
    return { { { r.r, g.r, b.r }, { r.g, g.g, b.g }, { r.b, g.b, b.b } } };
}
// Apple's auxiliary image is Rec.709 encoded. Resize the codes first,
// then invert the transfer function and interpolate a *linear* gain.
float appleMultiplier ( float code, float range )
{
    const float x    = code / 255.f;
    const float gain = x < .081f ? x / 4.5f : std::pow ( ( x + .099f ) / 1.099f, 1.f / .45f );
    return 1.f + range * gain;
}
float multiplier ( float code, const GainMap::Channel& c, float weight )
{
    const float sample   = code * ( 1.f / 255.f );
    const float recovery = c.gamma == 1.f ? sample : std::pow ( sample, 1.f / c.gamma );
    return std::exp2 ( ( c.minimum + ( c.maximum - c.minimum ) * recovery ) * weight );
}
} // namespace

QImage compose (
    const GainMap&          gain,
    Mapping                 options,
    Output                  target,
    const std::atomic_bool* cancel,
    float                   whiteNits,
    float                   peakNits
)
{
    const auto stopped = [ & ]
    {
        return cancel && cancel->load ( std::memory_order_relaxed );
    };
    if ( !gain.valid () || gain.base.isNull () || stopped () )
        return {};
    const bool native = target == Output::ScRgb;
    if ( !options.useGainMap )
        return native ? QImage{} : gain.sdr;

    const auto& map     = gain.samples;
    const bool  mono    = map.format () == QImage::Format_Grayscale8;
    const bool  uniform = mono && gain.channels[ 0 ] == gain.channels[ 1 ] && gain.channels[ 0 ] == gain.channels[ 2 ];
    const auto  base    = gain.base.convertToFormat ( QImage::Format_RGB32 );
    if ( base.isNull () || ( !mono && map.format () != QImage::Format_RGB32 ) )
        return {};
    const auto color  = base.colorSpace ().isValid () ? base.colorSpace () : QColorSpace ( QColorSpace::SRgb );
    const auto linear = color.withTransferFunction ( Transfer::Linear );
    // XMP applies gains in the primary's linear color space. ISO may explicitly name
    // the alternate primaries through the auxiliary JPEG's embedded ICC profile.
    const auto working = !gain.useBaseColor && map.colorSpace ().isValid ()
                           ? map.colorSpace ().withTransferFunction ( Transfer::Linear )
                           : linear;
    if ( !linear.isValid () || !working.isValid () )
        return {};
    const auto                    toWorking = linearMatrix ( linear, working );
    const auto                    toScreen  = linearMatrix ( working, QColorSpace::SRgbLinear );
    const auto                    decode    = color.transformationToColorSpace ( linear );
    std::array<QRgbaFloat32, 256> table;
    for ( int i = 0; i < 256; ++i )
    {
        const auto t = i / 255.f;
        table[ i ]   = decode.map ( QRgbaFloat32{ t, t, t, 1 } );
    }

    // Full reconstruction for the SDR proof. Native output adapts to the Windows
    // display's current headroom before the user's optional exposure adjustment.
    if ( !native || !( whiteNits > 0 ) )
        whiteNits = 203;
    float weight = 1;
    if ( native && peakNits > 0 )
    {
        const auto stops = std::log2 ( std::max ( 1.f, peakNits / whiteNits ) );
        weight = std::clamp ( ( stops - gain.capacityMin ) / ( gain.capacityMax - gain.capacityMin ), 0.f, 1.f );
    }
    const auto exposure = std::exp2 ( .1f * float ( std::clamp ( options.exposureTenths, -30, 30 ) ) );
    const auto scale =
        whiteNits * exposure / ( native ? 80.f : float ( std::clamp ( options.referenceWhite, 80, 400 ) ) );
    // For an Apple map the available display stops limit the linear headroom.
    const float appleRange = gain.apple ? std::exp2 ( gain.capacityMax * weight ) - 1.f : 0.f;
    const auto* encoder    = native ? nullptr : &tables ();
    QImage      result ( base.size (), native ? QImage::Format_RGBA16FPx4 : QImage::Format_RGBA64 );
    if ( result.isNull () )
        return {};
    result.setColorSpace ( native ? QColorSpace::SRgbLinear : QColorSpace::SRgb );
    QVector<FilterLocation> columns ( base.width () );
    for ( int x = 0; x < base.width (); ++x )
        columns[ x ] = location ( x, base.width (), map.width () );
    const auto& params = gain.channels;
    for ( int y = 0; y < base.height (); ++y )
    {
        if ( stopped () )
            return {};
        const auto row = location ( y, base.height (), map.height () );
        const auto top = map.constScanLine ( row.first ), bottom = map.constScanLine ( row.second );
        auto       input  = reinterpret_cast<const QRgb*> ( base.constScanLine ( y ) );
        auto       output = result.scanLine ( y );
        for ( int x = 0; x < base.width (); ++x )
        {
            const auto col    = columns.at ( x );
            auto       sample = [ & ] ( int channel )
            {
                auto horizontal = [ & ] ( const uchar* p )
                {
                    auto read = [ & ] ( int pos )
                    {
                        if ( mono )
                            return int ( p[ pos ] );
                        const auto pixel = reinterpret_cast<const QRgb*> ( p )[ pos ];
                        return channel == 0 ? qRed ( pixel ) : channel == 1 ? qGreen ( pixel ) : qBlue ( pixel );
                    };
                    const auto a = read ( col.first );
                    return a + ( read ( col.second ) - a ) * col.fraction;
                };
                const auto a = horizontal ( top );
                return a + ( horizontal ( bottom ) - a ) * row.fraction;
            };
            const auto code = input[ x ];
            auto       v    = toWorking.transform (
                { table[ qRed ( code ) ].r, table[ qGreen ( code ) ].g, table[ qBlue ( code ) ].b }
            );
            const float red   = gain.apple ? appleMultiplier ( sample ( 0 ), appleRange )
                                           : multiplier ( sample ( 0 ), params[ 0 ], weight );
            auto        apply = [ & ] ( float value, int i )
            {
                const auto& p      = params[ i ];
                const auto  factor = uniform || i == 0 ? red : multiplier ( sample ( i ), p, weight );
                return ( value + p.sdrOffset ) * factor - p.hdrOffset;
            };
            v = toScreen.transform ( { apply ( v.r, 0 ), apply ( v.g, 1 ), apply ( v.b, 2 ) } );
            if ( native )
            {
                auto dest = reinterpret_cast<qfloat16*> ( output ) + 4 * x;
                auto fp   = [ & ] ( float value )
                {
                    return qfloat16 ( std::clamp ( value * scale, -65504.f, 65504.f ) );
                };
                dest[ 0 ] = fp ( v.r );
                dest[ 1 ] = fp ( v.g );
                dest[ 2 ] = fp ( v.b );
                dest[ 3 ] = qfloat16 ( 1.f );
            }
            else
            {
                const auto m                               = mapSdr ( v, luminance ( v ), scale );
                reinterpret_cast<QRgba64*> ( output )[ x ] = QRgba64::fromRgba64 (
                    encoder->encode ( m.r ),
                    encoder->encode ( m.g ),
                    encoder->encode ( m.b ),
                    65535
                );
            }
        }
    }
    return result;
}
} // namespace view::hdr
