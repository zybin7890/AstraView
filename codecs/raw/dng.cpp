// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "dng.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <jxl/decode.h>
#include <memory>
#include <QList>
#include <QtEndian>
#ifdef Q_OS_LINUX
#include <zlib.h>
#endif

namespace RawDng
{
namespace
{
constexpr qint64 MiB = 1024 * 1024;
struct Tiff
{
    const QByteArray& file;
    const bool        little = file.startsWith ( "II" );
    bool              range ( qint64 p, qint64 count ) const
    {
        return p >= 0 && count >= 0 && p <= file.size () && count <= file.size () - p;
    }
    template <class T>
    T get ( qint64 p ) const
    {
        if ( !range ( p, sizeof ( T ) ) )
            return 0;
        const auto data = file.constData () + p;
        return little ? qFromLittleEndian<T> ( data ) : qFromBigEndian<T> ( data );
    }
    template <class T>
    void put ( char* p, T value ) const
    {
        if ( little )
            qToLittleEndian ( value, p );
        else
            qToBigEndian ( value, p );
    }
    int count ( quint32 ifd ) const
    {
        const int n = get<quint16> ( ifd );
        return ifd >= 8 && n <= 1024 && range ( ifd, 6 + n * 12 ) ? n : 0;
    }
    quint32 tag ( quint32 ifd, int key ) const
    {
        const auto n = count ( ifd );
        for ( int i = 0; i < n; ++i )
        {
            const auto p = ifd + 2 + i * 12;
            if ( get<quint16> ( p ) == key )
                return p;
        }
        return 0;
    }
    quint32 items ( quint32 p ) const
    {
        return p ? get<quint32> ( p + 4 ) : 0;
    }
    quint32 item ( quint32 p, quint32 index = 0 ) const
    {
        const auto n = items ( p );
        if ( index >= n )
            return 0;
        const auto type   = get<quint16> ( p + 2 );
        const int  stride = type == 3 ? 2 : type == 4 || type == 13 ? 4 : 0;
        if ( !stride )
            return 0;
        const qint64 bytes = qint64 ( n ) * stride;
        const auto   start = bytes <= 4 ? p + 8 : get<quint32> ( p + 8 );
        if ( !range ( start, bytes ) )
            return 0;
        const auto pos = start + qint64 ( index ) * stride;
        return stride == 2 ? get<quint16> ( pos ) : get<quint32> ( pos );
    }
    quint32 field ( quint32 ifd, int key, quint32 fallback = 0 ) const
    {
        const auto p = tag ( ifd, key );
        return p ? item ( p ) : fallback;
    }
    bool equal ( quint32 ifd, int key, int samples, quint32 v ) const
    {
        const auto p = tag ( ifd, key );
        if ( items ( p ) != 1 && items ( p ) != quint32 ( samples ) )
            return false;
        for ( quint32 i = 0; i < items ( p ); ++i )
            if ( item ( p, i ) != v )
                return false;
        return true;
    }
};

// Full active-area MapPolynomial records emitted by DNG Converter on lossy
// JPEG XL. Stage 2 operates on normalized linear samples, before demosaic.
// Bake the curves into the scratch strip, never into float sensor exports.
struct Curves
{
    QList<quint16> lut[ 3 ];

    bool parse ( const Tiff& t, quint32 p, int channels, quint32 w, quint32 h )
    {
        const auto ops   = t.tag ( p, 51009 );
        const auto start = t.get<quint32> ( ops + 8 ), length = t.items ( ops );
        if ( t.get<quint16> ( ops + 2 ) != 7 || length < 4 || !t.range ( start, length ) || t.tag ( p, 50712 )
             || t.tag ( p, 50715 ) || t.tag ( p, 50716 ) || !t.equal ( p, 50717, channels, 65535 ) )
            return false;
        const auto* data  = t.file.constData () + start;
        const auto  count = qFromBigEndian<quint32> ( data );
        if ( !count || count > unsigned ( channels ) )
            return false;
        auto area = t.tag ( p, 50829 );
        if ( area )
        {
            if ( t.items ( area ) != 4 || t.item ( area, 2 ) > h || t.item ( area, 3 ) > w
                 || t.item ( area, 2 ) <= t.item ( area ) || t.item ( area, 3 ) <= t.item ( area, 1 ) )
                return false;
            h = t.item ( area, 2 ) - t.item ( area );
            w = t.item ( area, 3 ) - t.item ( area, 1 );
        }
        const auto black = t.tag ( p, 50714 );
        if ( black && t.items ( black ) != unsigned ( channels ) )
            return false;
        quint32 offset = 4;
        for ( quint32 i = 0; i < count; ++i )
        {
            if ( length - offset < 52 )
                return false;
            const auto* op    = data + offset;
            auto        value = [ & ] ( int k )
            {
                return qFromBigEndian<quint32> ( op + 4 * k );
            };
            const auto first = value ( 8 ), n = value ( 9 ), degree = value ( 12 );
            if ( value ( 0 ) != 8 || degree > 8 || value ( 3 ) != 36 + 8 * ( degree + 1 )
                 || value ( 3 ) > length - offset - 16 || value ( 4 ) || value ( 5 ) || value ( 6 ) != h
                 || value ( 7 ) != w || !n || first >= unsigned ( channels ) || n > unsigned ( channels ) - first
                 || value ( 10 ) != 1 || value ( 11 ) != 1 )
                return false;
            double coef[ 9 ]{};
            for ( unsigned k = 0; k <= degree; ++k )
            {
                coef[ k ] = qFromBigEndian<double> ( op + 52 + 8 * k );
                if ( !std::isfinite ( coef[ k ] ) || std::abs ( coef[ k ] ) > 1e9 )
                    return false;
            }
            for ( unsigned c = first; c < first + n; ++c )
            {
                if ( !lut[ c ].isEmpty () )
                    return false;
                double base = 0;
                if ( black )
                {
                    const auto type = t.get<quint16> ( black + 2 );
                    if ( type == 5 )
                    {
                        const auto b   = qint64 ( t.get<quint32> ( black + 8 ) ) + 8 * c;
                        const auto den = t.get<quint32> ( b + 4 );
                        if ( !den )
                            return false;
                        base = double ( t.get<quint32> ( b ) ) / den;
                    }
                    else if ( type == 3 || type == 4 )
                        base = t.item ( black, c );
                    else
                        return false;
                }
                if ( base >= 65535 )
                    return false;
                lut[ c ].resize ( 65536 );
                for ( int code = 0; code < 65536; ++code )
                {
                    const double x = qMax ( 0., ( code - base ) / ( 65535. - base ) );
                    double       y = coef[ degree ];
                    for ( int k = int ( degree ) - 1; k >= 0; --k )
                        y = y * x + coef[ k ];
                    lut[ c ][ code ] = quint16 ( qRound ( 65535. * qBound ( 0., y, 1. ) ) );
                }
            }
            offset += 16 + value ( 3 );
        }
        for ( int c = 0; c < channels; ++c )
            if ( lut[ c ].isEmpty () )
                return false;
        return offset == length;
    }
};

// Each field occupies a consecutive part of the stored raster. A field can
// span several tiles, so use global coordinates, including on edge tiles.
QList<int> positions ( int size, int fields )
{
    QList<int> result;
    result.reserve ( size );
    for ( int i = 0; i < fields; ++i )
        for ( int x = i; x < size; x += fields )
            result.append ( x );
    return result;
}

// Preserve sensor codes. Floating samples are expanded to binary32, never
// normalized to the display range. Orientation belongs to TIFF, not the tile.
bool decodeTile ( QByteArrayView stream, int w, int h, int channels, int bits, bool fp, QByteArray& pixels )
{
    using Decoder = std::unique_ptr<JxlDecoder, decltype ( &JxlDecoderDestroy )>;
    Decoder dec ( JxlDecoderCreate ( nullptr ), JxlDecoderDestroy );
    auto*   d = dec.get ();
    if ( !d || JxlDecoderSetKeepOrientation ( d, JXL_TRUE ) != JXL_DEC_SUCCESS
         || JxlDecoderSubscribeEvents ( d, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE ) != JXL_DEC_SUCCESS
         || JxlDecoderSetInput ( d, reinterpret_cast<const quint8*> ( stream.data () ), stream.size () )
                != JXL_DEC_SUCCESS )
        return false;
    JxlDecoderCloseInput ( d );
    const JxlPixelFormat format{ unsigned ( channels ), fp ? JXL_TYPE_FLOAT : JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0 };
    bool                 ready = false, complete = false;
    for ( ;; )
    {
        switch ( JxlDecoderProcessInput ( d ) )
        {
        case JXL_DEC_BASIC_INFO:
        {
            JxlBasicInfo info{};
            if ( JxlDecoderGetBasicInfo ( d, &info ) != JXL_DEC_SUCCESS || info.have_animation
                 || info.xsize != unsigned ( w ) || info.ysize != unsigned ( h ) || info.num_extra_channels
                 || info.num_color_channels != unsigned ( channels ) || info.bits_per_sample != unsigned ( bits )
                 || info.exponent_bits_per_sample != ( fp ? 5u : 0u ) )
                return false;
            ready = true;
            break;
        }
        case JXL_DEC_NEED_IMAGE_OUT_BUFFER:
        {
            size_t bytes = 0;
            if ( !ready || complete || JxlDecoderImageOutBufferSize ( d, &format, &bytes ) != JXL_DEC_SUCCESS
                 || bytes != size_t ( w ) * h * channels * ( fp ? 4 : 2 ) )
                return false;
            pixels.resize ( qsizetype ( bytes ) );
            if ( JxlDecoderSetImageOutBuffer ( d, &format, pixels.data (), bytes ) != JXL_DEC_SUCCESS )
                return false;
            const JxlBitDepth depth{ JXL_BIT_DEPTH_FROM_CODESTREAM, 0, 0 };
            if ( !fp && JxlDecoderSetImageOutBitDepth ( d, &depth ) != JXL_DEC_SUCCESS )
                return false;
            break;
        }
        case JXL_DEC_FULL_IMAGE:
            complete = true;
            break;
        case JXL_DEC_SUCCESS:
            return complete;
        default:
            return false;
        }
    }
}
#ifdef Q_OS_LINUX
// Debian's LibRaw can read uncompressed floating-point strips but ships
// without its optional zlib decoder. Restore the original DNG samples in
// TIFF byte order and let LibRaw handle their interpretation and rendering.
bool inflateFloatTile (
    QByteArrayView stream,
    int            w,
    int            h,
    int            channels,
    int            bytes,
    int            predictor,
    bool           little,
    QByteArray&    output
)
{
    const int       samples = w * channels;
    const int       stride  = samples * bytes;
    const qsizetype size    = qsizetype ( stride ) * h;
    const int       step    = channels * ( predictor == 34895 ? 4 : predictor == 34894 ? 2 : 1 );
    if ( predictor != 1 && predictor != 3 && predictor != 34894 && predictor != 34895 )
        return false;
    QByteArray rows ( size, Qt::Uninitialized );
    uLongf     written  = size;
    uLong      consumed = stream.size ();
    if ( uncompress2 (
             reinterpret_cast<Bytef*> ( rows.data () ),
             &written,
             reinterpret_cast<const Bytef*> ( stream.data () ),
             &consumed
         ) != Z_OK
         || written != uLongf ( size ) || consumed != uLong ( stream.size () ) )
        return false;
    if ( predictor == 1 )
    {
        output = std::move ( rows );
        return true;
    }
    output.resize ( size );
    for ( int y = 0; y < h; ++y )
    {
        auto* line = reinterpret_cast<quint8*> ( rows.data () + qsizetype ( y ) * stride );
        auto* dest = reinterpret_cast<quint8*> ( output.data () + qsizetype ( y ) * stride );
        // Differences span all significance planes within a row. The most
        // significant byte is first, independently of the TIFF endianness.
        for ( int i = step; i < stride; ++i )
            line[ i ] += line[ i - step ];
        for ( int byte = 0; byte < bytes; ++byte )
        {
            const auto* src      = line + byte * samples;
            const int   position = little ? bytes - 1 - byte : byte;
            for ( int i = 0; i < samples; ++i )
                dest[ i * bytes + position ] = src[ i ];
        }
    }
    return true;
}
#endif
} // namespace

Plane find ( const QByteArray& file, QSize sensor, bool enhanced )
{
    const Tiff t{ file };
    if ( file.size () < 8 || t.get<quint16> ( 2 ) != 42 )
        return {};
    const auto first = t.get<quint32> ( 4 );
    if ( !t.tag ( first, 50706 ) )
        return {};
    QList<quint32> pending{ first };
    for ( int i = 0; i < pending.size () && i < 32; ++i )
    {
        const auto p = pending[ i ];
        const auto n = t.count ( p );
        if ( !n )
            continue;
        const auto photo = t.field ( p, 262 ), channels = t.field ( p, 277, 1 );
        if ( ( photo == 32803 || photo == 34892 ) && ( channels == 1 || channels == 3 )
             && t.field ( p, 254 ) == ( enhanced ? 16u : 0u )
             && ( !enhanced || ( photo == 34892 && channels == 3 && t.field ( p, 259 ) == 52546 ) )
             && ( !sensor.isValid ()
                  || ( t.field ( p, 256 ) == unsigned ( sensor.width () )
                       && t.field ( p, 257 ) == unsigned ( sensor.height () ) ) ) )
        {
            const bool fp = t.field ( p, 339, 1 ) == 3;
            Plane      plane{ p, int ( channels ), fp, t.field ( p, 259 ) == 52546 };
#ifdef Q_OS_LINUX
            plane.deflated = fp && t.field ( p, 259 ) == 8;
#endif
            return plane;
        }
        const auto sub = t.tag ( p, 330 );
        for ( quint32 k = 0; k < qMin ( t.items ( sub ), 16u ); ++k )
            pending.append ( t.item ( sub, k ) );
        pending.append ( t.get<quint32> ( p + 2 + n * 12 ) );
    }
    return {};
}

// LibRaw 0.21 rejects 52546 during identification, before a decoder can
// see the tile data. Advertise a known DNG compression to its metadata
// reader only. The image unpacker must receive the real expanded strip.
QByteArray legacyProbe ( const QByteArray& file, bool enhanced, qint64 available )
{
    const auto plane = find ( file, {}, enhanced );
    if ( !plane.jxl )
        return file;
    const Tiff t{ file };
    const auto entry = t.tag ( plane.ifd, 259 );
    if ( t.items ( entry ) != 1 || t.get<quint16> ( entry + 2 ) != 3 || file.size () + 32 * MiB > available )
        return {};
    auto bytes = file;
    // LibRaw restricts the Deflate identifier to specific precisions.
    // Use lossless JPEG for sub-16-bit integer metadata.
    const auto bits = t.field ( plane.ifd, 258 );
    t.put ( bytes.data () + entry + 8, quint16 ( bits < 16 ? 7 : 8 ) );
    return bytes;
}

bool expand ( const QByteArray& file, QSize sensor, Plane plane, qint64 available, QByteArray& decoded )
{
    const Tiff t{ file };
    const auto p = plane.ifd;
    const auto w = unsigned ( sensor.width () ), h = unsigned ( sensor.height () );
    const auto bits      = t.field ( p, 258 );
    const int  c         = plane.channels;
    int        bytes     = plane.floating ? 4 : 2;
    const auto predictor = t.field ( p, 317, 1 );
#ifdef Q_OS_LINUX
    if ( plane.deflated )
    {
        if ( !plane.floating || ( bits != 16 && bits != 24 && bits != 32 ) )
            return false;
        bytes = int ( bits / 8 );
    }
    else
#endif
        if ( !plane.jxl || ( plane.floating ? bits != 16 : bits < 8 || bits > 16 ) || predictor != 1 )
        return false;
    if ( !w || !h || t.field ( p, 284, 1 ) != 1 || !t.equal ( p, 258, c, bits )
         || ( t.tag ( p, 339 ) && !t.equal ( p, 339, c, plane.floating ? 3 : 1 ) ) )
        return false;
    const bool tiled = t.tag ( p, 324 ) != 0;
    const auto tw    = tiled ? t.field ( p, 322 ) : w;
    const auto th    = tiled ? t.field ( p, 323 ) : qMin ( h, t.field ( p, 278, h ) );
    if ( !tw || !th || tw > 65535 || th > 65535 )
        return false;
    const auto   across = ( w + tw - 1 ) / tw, down = ( h + th - 1 ) / th;
    const qint64 blocks  = qint64 ( across ) * down;
    const auto   offsets = t.tag ( p, tiled ? 324 : 273 ), lengths = t.tag ( p, tiled ? 325 : 279 );
    const qint64 total = qint64 ( w ) * h * c * bytes;
    const qint64 tile  = qint64 ( tw ) * th * c * bytes;
    if ( blocks > 65536 || t.items ( offsets ) != blocks || t.items ( lengths ) != blocks || tile > 256 * MiB
         || total > 1024 * MiB || file.size () + total + tile * 5 + 32 * MiB > available )
        return false;

    const auto dx = t.field ( p, 52547, 1 ), dy = t.field ( p, 50975, 1 );
    if ( !dx || !dy || dx > w || dy > h )
        return false;
    const auto columns = positions ( w, dx ), lines = positions ( h, dy );
    Curves     curves;
    const bool mapped = !plane.floating && t.tag ( p, 51009 );
    if ( mapped && ( bits != 16 || !curves.parse ( t, p, c, w, h ) ) )
        return false;

    // Keep offsets to all original camera metadata valid. The temporary
    // in-memory TIFF replaces just this IFD's storage with one raw strip.
    // Never write the scratch representation back to the input or export it.
    const auto base = ( file.size () + 3 ) & ~qsizetype ( 3 );
    decoded.reserve ( base + total + 16 );
    decoded.append ( file );
    decoded.resize ( base + total );
    QByteArray pixels;
    for ( quint32 i = 0; i < blocks; ++i )
    {
        const auto offset = t.item ( offsets, i ), length = t.item ( lengths, i );
        const auto x = ( i % across ) * tw, y = ( i / across ) * th;
        const auto rows = qMin ( th, h - y ), cols = qMin ( tw, w - x );
        if ( !length || !t.range ( offset, length ) )
            return false;
        const auto block = QByteArrayView ( file ).sliced ( offset, length );
#ifdef Q_OS_LINUX
        if ( plane.deflated )
        {
            if ( !inflateFloatTile ( block, tw, tiled ? th : rows, c, bytes, predictor, t.little, pixels ) )
                return false;
        }
        else
#endif
            if ( !decodeTile ( block, tw, tiled ? th : rows, c, bits, plane.floating, pixels ) )
            return false;
        for ( quint32 row = 0; row < rows; ++row )
        {
            auto       src     = pixels.constData () + qint64 ( row ) * tw * c * bytes;
            auto*      line    = decoded.data () + base + qint64 ( lines[ row + y ] ) * w * c * bytes;
            auto*      dst     = line + x * c * bytes;
            const auto samples = cols * c;
#ifdef Q_OS_LINUX
            if ( plane.deflated )
            {
                if ( dx == 1 )
                    std::memcpy ( dst, src, size_t ( samples ) * bytes );
                else
                    for ( unsigned col = 0; col < cols; ++col )
                        std::memcpy (
                            line + columns[ x + col ] * c * bytes,
                            src + col * c * bytes,
                            size_t ( c * bytes )
                        );
                continue;
            }
#endif
            if ( mapped || dx != 1 )
            {
                for ( unsigned col = 0; col < cols; ++col )
                {
                    auto* sample = line + columns[ x + col ] * c * bytes;
                    for ( int k = 0; k < c; ++k, src += bytes, sample += bytes )
                    {
                        if ( bytes == 4 )
                            t.put ( sample, qFromUnaligned<quint32> ( src ) );
                        else
                        {
                            const auto v = qFromUnaligned<quint16> ( src );
                            t.put ( sample, mapped ? curves.lut[ k ][ v ] : v );
                        }
                    }
                }
            }
            else if ( t.little )
                std::memcpy ( dst, src, size_t ( samples ) * bytes );
            else if ( bytes == 2 )
                qToBigEndian<quint16> ( src, samples, dst );
            else
                qToBigEndian<quint32> ( src, samples, dst );
        }
    }

    // The new directory has at most the old entry count. Leave the other
    // IFDs, including any original preview and EXIF subtrees, in place.
    QList<QByteArray> entries;
    const int         n = t.count ( p );
    for ( int i = 0; i < n; ++i )
    {
        const auto pos = p + 2 + 12 * i;
        const auto key = t.get<quint16> ( pos );
        if ( key == 50975 || key == 52547 || ( mapped && ( key == 50714 || key == 51009 ) ) )
            continue;
        if ( key == 258 || key == 259 || key == 273 || key == 278 || key == 279 || key == 317
             || ( key >= 322 && key <= 325 ) )
            continue;
        entries.append ( file.mid ( pos, 12 ) );
    }
    auto add = [ & ] ( quint16 tag, quint16 type, quint32 value )
    {
        QByteArray b ( 12, 0 );
        t.put ( b.data (), tag );
        t.put ( b.data () + 2, type );
        t.put ( b.data () + 4, quint32 ( 1 ) );
        if ( type == 3 )
            t.put ( b.data () + 8, quint16 ( value ) );
        else
            t.put ( b.data () + 8, value );
        entries.append ( b );
    };
    add ( 258, 3, bytes * 8 );
    if ( c == 3 )
    {
        auto& b = entries.last ();
        t.put ( b.data () + 4, quint32 ( c ) );
        t.put ( b.data () + 8, quint32 ( decoded.size () ) );
        char depth[ 6 ];
        for ( int i = 0; i < 3; ++i )
            t.put ( depth + 2 * i, quint16 ( bytes * 8 ) );
        decoded.append ( depth, 6 );
    }
    add ( 259, 3, 1 );
    add ( 273, 4, quint32 ( base ) );
    if ( tiled || t.tag ( p, 278 ) )
        add ( 278, 4, h );
    add ( 279, 4, quint32 ( total ) );
    if ( !plane.floating && bits < 16 && !t.tag ( p, 50717 ) )
        add ( 50717, 4, ( 1u << bits ) - 1 );
    if ( entries.size () > n )
        return false;
    auto key = [ & ] ( const QByteArray& b )
    {
        return t.little ? qFromLittleEndian<quint16> ( b.constData () ) : qFromBigEndian<quint16> ( b.constData () );
    };
    std::sort (
        entries.begin (),
        entries.end (),
        [ & ] ( const auto& a, const auto& b )
        {
            return key ( a ) < key ( b );
        }
    );
    auto* dest = decoded.data () + p;
    t.put ( dest, quint16 ( entries.size () ) );
    dest += 2;
    for ( const auto& entry : entries )
    {
        std::memcpy ( dest, entry.constData (), 12 );
        dest += 12;
    }
    t.put ( dest, t.get<quint32> ( p + 2 + n * 12 ) );
    return true;
}
} // namespace RawDng
