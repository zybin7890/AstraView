// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "floattiff.h"

#include "operations.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <QColorSpace>
#include <QImageReader>
#include <QSaveFile>
#include <QtEndian>

namespace view
{
// Output a plain, uncompressed IEEE FP32 TIFF. It carries the camera samples,
// not a screen RGB image. A CFA is exported as one scalar plane (no demosaic).
QString saveFloatTiff ( const Entry& entry, const QString& path )
{
    const auto photo = readFloatOriginal ( entry );
    if ( !photo.error.isEmpty () )
        return photo.error;
    QSaveFile file ( path );
    if ( !file.open ( QIODevice::WriteOnly ) )
        return file.errorString ();
    const auto error = writeFloatTiff ( file, photo );
    if ( !error.isEmpty () )
        return error;
    return file.commit () ? QString{} : file.errorString ();
}

QString writeFloatTiff ( QIODevice& file, const Photo& photo, const Cancel& cancel )
{
    const auto& image = photo.image;
    const int   c     = photo.floatChannels;
    if ( ( c != 1 && c != 3 ) || image.isNull () || image.format () != QImage::Format_RGBX32FPx4 )
        return "无法取得原始浮点样本。";
    const int     w = image.width (), h = image.height ();
    const quint64 bytes = quint64 ( w ) * h * c * 4;
    if ( bytes > 0xffffffffu - 1024 )
        return "原始样本超过 TIFF 容量。";
    const QByteArray description =
        c == 1 ? "Unprocessed camera samples, single plane" : "Unprocessed camera samples, three planes";
    constexpr int tags  = 13;
    const int     aux   = 8 + 2 + tags * 12 + 4;
    const int     start = ( aux + 12 + description.size () + 4 ) & ~3;
    QByteArray    header ( start, 0 );
    std::memcpy ( header.data (), "II*\0", 4 );
    auto word = [ & ] ( int position, int value )
    {
        qToLittleEndian<quint16> ( value, header.data () + position );
    };
    auto number = [ & ] ( int position, quint32 value )
    {
        qToLittleEndian<quint32> ( value, header.data () + position );
    };
    number ( 4, 8 );
    word ( 8, tags );
    int  pos = 10;
    auto tag = [ & ] ( int id, int type, int count, quint32 value )
    {
        word ( pos, id );
        word ( pos + 2, type );
        number ( pos + 4, count );
        number ( pos + 8, value );
        pos += 12;
    };
    tag ( 256, 4, 1, w );
    tag ( 257, 4, 1, h );
    tag ( 258, 3, c, c == 1 ? 32 : aux );
    tag ( 259, 3, 1, 1 );
    tag ( 262, 3, 1, c == 1 ? 1 : 2 );
    tag ( 270, 2, description.size () + 1, aux + 12 );
    tag ( 273, 4, 1, start );
    tag ( 274, 3, 1, photo.rawOrientation );
    tag ( 277, 3, 1, c );
    tag ( 278, 4, 1, h );
    tag ( 279, 4, 1, quint32 ( bytes ) );
    tag ( 284, 3, 1, 1 );
    tag ( 339, 3, c, c == 1 ? 3 : aux + 6 );
    for ( int i = 0; i < 3; ++i )
    {
        word ( aux + i * 2, 32 );
        word ( aux + 6 + i * 2, 3 );
    }
    std::memcpy ( header.data () + aux + 12, description.constData (), description.size () );

    if ( file.write ( header ) != header.size () )
        return file.errorString ();
    QByteArray row ( w * c * 4, Qt::Uninitialized );
    for ( int y = 0; y < h; ++y )
    {
        if ( cancelled ( cancel ) )
            return "已取消";
        const auto* source = image.constScanLine ( y );
        for ( int x = 0; x < w; ++x )
        {
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
            std::memcpy ( row.data () + x * c * 4, source + 16 * x, c * 4 );
#else
            qToLittleEndian<quint32> ( source + 16 * x, c, row.data () + x * c * 4 );
#endif
        }
        if ( file.write ( row ) != row.size () )
            return file.errorString ();
    }
    return {};
}

// A display-only tone curve. Original samples never pass through it.
QImage floatPreview ( const QImage& samples, int orientation, int side, const Cancel& cancel )
{
    if ( samples.format () != QImage::Format_RGBX32FPx4 )
        return {};
    QSize dims = samples.size ();
    if ( side > 0 && qMax ( dims.width (), dims.height () ) > side )
        dims = dims.scaled ( side, side, Qt::KeepAspectRatio ).expandedTo ( { 1, 1 } );
    QImage image ( dims, QImage::Format_RGBX64 );
    if ( image.isNull () )
        return {};
    // Merged HDRs may contain camera-scale numbers in the thousands.
    // Estimate a preview white point from a bounded grid, ignoring hot pixels.
    QList<float> peaks;
    const int    sx = ( samples.width () + 127 ) / 128, sy = ( samples.height () + 127 ) / 128;
    for ( int y = 0; y < samples.height (); y += sy )
    {
        const auto* row = reinterpret_cast<const float*> ( samples.constScanLine ( y ) );
        for ( int x = 0; x < samples.width (); x += sx )
        {
            const auto* p    = row + 4 * x;
            const float peak = std::max ( { p[ 0 ], p[ 1 ], p[ 2 ] } );
            if ( std::isfinite ( peak ) && peak > 0 )
                peaks.append ( peak );
        }
    }
    double scale = 1;
    if ( !peaks.isEmpty () )
    {
        auto white = peaks.begin () + peaks.size () * 99 / 100;
        std::nth_element ( peaks.begin (), white, peaks.end () );
        scale = qMax ( 1., *white / 2. );
    }
    auto tone = [ scale ] ( float v ) -> quint16
    {
        return std::isfinite ( v ) && v > 0 ? qRound ( 65535. * v / ( scale + v ) ) : 0;
    };
    for ( int y = 0; y < dims.height (); ++y )
    {
        if ( cancelled ( cancel ) )
            return {};
        const auto* line = reinterpret_cast<const float*> (
            samples.constScanLine ( qint64 ( y ) * samples.height () / dims.height () )
        );
        auto* dst = reinterpret_cast<QRgba64*> ( image.scanLine ( y ) );
        for ( int x = 0; x < dims.width (); ++x )
        {
            const auto* rgb = line + 4 * ( qint64 ( x ) * samples.width () / dims.width () );
            dst[ x ]        = QRgba64::fromRgba64 ( tone ( rgb[ 0 ] ), tone ( rgb[ 1 ] ), tone ( rgb[ 2 ] ), 65535 );
        }
    }
    image.setColorSpace ( QColorSpace::SRgbLinear );
    image.convertToColorSpace ( QColorSpace::SRgb );
    switch ( orientation )
    {
    case 2:
        return image.transformed ( QTransform::fromScale ( -1, 1 ) );
    case 3:
        return image.transformed ( QTransform::fromScale ( -1, -1 ) );
    case 4:
        return image.transformed ( QTransform::fromScale ( 1, -1 ) );
    case 5:
        return image.transformed ( QTransform ( 0, 1, 1, 0, 0, 0 ) );
    case 6:
        return image.transformed ( QTransform ().rotate ( 90 ) );
    case 7:
        return image.transformed ( QTransform ( 0, -1, -1, 0, 0, 0 ) );
    case 8:
        return image.transformed ( QTransform ().rotate ( -90 ) );
    default:
        return image;
    }
}

// Read classic, single-page, contiguous FP32 strips. Do not let a rendered
// fallback masquerade as source data during a subsequent raw export.
bool readFloatTiff ( QIODevice& file, Photo& out, bool original, bool autoRotate, int thumbSide, const Cancel& cancel )
{
    const auto header = file.read ( 8 );
    const bool little = header.startsWith ( "II" );
    auto       word   = [ & ] ( const char* p )
    {
        return little ? qFromLittleEndian<quint16> ( p ) : qFromBigEndian<quint16> ( p );
    };
    auto number = [ & ] ( const char* p )
    {
        return little ? qFromLittleEndian<quint32> ( p ) : qFromBigEndian<quint32> ( p );
    };
    if ( header.size () != 8 || word ( header.constData () + 2 ) != 42 )
        return false;
    const qint64 offset = number ( header.constData () + 4 );
    if ( offset < 8 || offset > file.size () - 6 || !file.seek ( offset ) )
        return false;
    const auto count = file.read ( 2 );
    if ( count.size () != 2 )
        return false;
    const int n = word ( count.constData () );
    if ( !n || n > 1024 )
        return false;
    const auto entries = file.read ( n * 12 + 4 );
    if ( entries.size () != n * 12 + 4 || number ( entries.constData () + n * 12 ) )
        return false;
    auto tag = [ & ] ( int key ) -> const char*
    {
        for ( int i = 0; i < n; ++i )
        {
            const auto p = entries.constData () + i * 12;
            if ( word ( p ) == key )
                return p;
        }
        return nullptr;
    };
    if ( !tag ( 339 ) || tag ( 50706 ) || tag ( 324 ) )
        return false;
    auto values = [ & ] ( int key )
    {
        QList<quint32> result;
        auto           p = tag ( key );
        if ( !p )
            return result;
        const auto count = number ( p + 4 );
        const int  step  = word ( p + 2 ) == 3 ? 2 : word ( p + 2 ) == 4 ? 4 : 0;
        if ( !step || !count || count > 65536 )
            return result;
        p += 8;
        QByteArray data;
        const auto length = step * count;
        if ( length > 4 )
        {
            const auto pos = number ( p );
            if ( pos < 8 || pos > file.size () - length || !file.seek ( pos ) )
                return result;
            data = file.read ( length );
            if ( data.size () != length )
                return result;
            p = data.constData ();
        }
        for ( unsigned i = 0; i < count; ++i, p += step )
            result.append ( step == 2 ? word ( p ) : number ( p ) );
        return result;
    };
    auto field = [ & ] ( int key, quint32 fallback = 0 ) -> quint32
    {
        if ( !tag ( key ) )
            return fallback;
        const auto v = values ( key );
        return v.size () == 1 ? v[ 0 ] : 0;
    };
    const auto c = field ( 277, 1 );
    if ( ( c != 1 && c != 3 ) || field ( 262 ) != ( c == 1 ? 1u : 2u ) || field ( 259, 1 ) != 1 || field ( 284, 1 ) != 1
         || field ( 317, 1 ) != 1 || field ( 266, 1 ) != 1 || values ( 339 ) != QList<quint32> ( c, 3u )
         || values ( 258 ) != QList<quint32> ( c, 32u ) )
        return false;
    out.error    = "浮点 TIFF 文件损坏或所需内存超过限制。";
    const auto w = field ( 256 ), h = field ( 257 ), orientation = field ( 274, 1 );
    if ( !w || !h || w > 65535 || h > 65535 || orientation < 1 || orientation > 8 )
        return true;
    const auto rows    = qMin ( h, field ( 278, h ) );
    const auto offsets = values ( 273 ), lengths = values ( 279 );
    if ( !rows || offsets.size () != ( h + rows - 1 ) / rows || offsets.size () != lengths.size () )
        return true;
    const qint64 pixels = qint64 ( w ) * h, stride = w * c * 4;
    const auto   limit = QImageReader::allocationLimit ();
    if ( pixels > 128LL * 1024 * 1024 || ( limit > 0 && pixels * 16 > ( qint64 ( limit ) << 20 ) ) )
        return true;
    for ( int i = 0; i < offsets.size (); ++i )
    {
        const auto bytes = stride * qMin ( rows, h - i * rows );
        if ( lengths[ i ] != bytes || offsets[ i ] < 8 || offsets[ i ] > file.size () - bytes )
            return true;
    }
    QImage image ( w, h, QImage::Format_RGBX32FPx4 );
    if ( image.isNull () )
        return true;
    QByteArray row ( stride, Qt::Uninitialized );
    for ( unsigned y = 0; y < h; ++y )
    {
        if ( cancelled ( cancel ) )
        {
            out.error = "已取消";
            return true;
        }
        if ( ( !( y % rows ) && !file.seek ( offsets[ y / rows ] ) ) || file.read ( row.data (), stride ) != stride )
            return true;
        auto* dst = image.scanLine ( y );
        for ( unsigned x = 0; x < w; ++x, dst += 16 )
        {
            const auto    p = row.constData () + 4 * x * c;
            const quint32 rgba[] =
                { number ( p ), number ( p + ( c == 3 ? 4 : 0 ) ), number ( p + ( c == 3 ? 8 : 0 ) ), 0x3f800000u };
            std::memcpy ( dst, rgba, sizeof ( rgba ) );
        }
    }
    out.image =
        original ? std::move ( image ) : floatPreview ( image, autoRotate ? orientation : 1, thumbSide, cancel );
    if ( out.image.isNull () )
        return true;
    out.error.clear ();
    out.format         = "TIFF";
    out.floatChannels  = c;
    out.rawOrientation = orientation;
    if ( !original && !thumbSide )
    {
        out.profile = out.image.colorSpace ().description ();
        out.meta.emplaceBack ( "浮点 TIFF", QString ( "%1 通道 · 32 位原值" ).arg ( c ) );
        out.meta.emplaceBack ( "显示转换", "线性样本 · SDR 预览" );
    }
    return true;
}
} // namespace view
