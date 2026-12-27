#include "operations.h"

#include "floattiff.h"

#include <cmath>
#include <QBuffer>
#include <QColorSpace>
#include <QDir>
#include <QImageWriter>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QTransform>

namespace view
{
namespace
{
using Weights = QVector<QPair<int, int>>;
QVector<Weights> kernel ( int source, int output, int method )
{
    QVector<Weights> table ( output );
    const double     scale  = double ( source ) / output;
    const double     extent = qMax ( 1., scale );
    const double     radius = ( method == 2 ? 3. : 2. ) * extent;
    auto             sinc   = [] ( double x )
    {
        return std::abs ( x ) < 1.e-9 ? 1. : std::sin ( x ) / x;
    };
    auto value = [ & ] ( double x )
    {
        x = std::abs ( x );
        if ( method == 2 )
        {
            const double t = x * 3.14159265358979323846;
            return x < 3 ? sinc ( t ) * sinc ( t / 3 ) : 0.;
        }
        if ( x <= 1. )
            return ( 1.5 * x - 2.5 ) * x * x + 1.;
        if ( x < 2. )
            return ( ( -.5 * x + 2.5 ) * x - 4 ) * x + 2;
        return 0.;
    };
    for ( int out = 0; out < output; ++out )
    {
        auto   center = ( out + .5 ) * scale - .5;
        int    first = int ( std::ceil ( center - radius ) ), last = int ( std::floor ( center + radius ) );
        auto&  weights = table[ out ];
        double norm    = 0;
        for ( int i = first; i <= last; ++i )
            norm += value ( ( i - center ) / extent );
        int total = 0;
        for ( int i = first; i <= last; ++i )
        {
            const int weight = qRound ( value ( ( i - center ) / extent ) * 16384. / norm );
            if ( !weight )
                continue;
            const int sample = qBound ( 0, i, source - 1 );
            if ( !weights.isEmpty () && weights.last ().first == sample )
                weights.last ().second += weight;
            else
                weights.append ( { sample, weight } );
            total += weight;
        }
        if ( !weights.isEmpty () )
            weights[ weights.size () / 2 ].second += 16384 - total;
    }
    return table;
}
QImage convolve ( const QImage& img, int output, int method, bool horizontal )
{
    const auto source = horizontal ? img.width () : img.height ();
    if ( img.isNull () || source == output )
        return img;
    QImage result (
        horizontal ? output : img.width (),
        horizontal ? img.height () : output,
        QImage::Format_RGBA8888_Premultiplied
    );
    if ( result.isNull () )
        return {};
    const auto weights = kernel ( source, output, method );
    const auto stride  = horizontal ? 4 : img.bytesPerLine ();
    for ( int y = 0; y < result.height (); ++y )
    {
        auto dest = result.scanLine ( y );
        auto row  = img.constScanLine ( horizontal ? y : 0 );
        for ( int x = 0; x < result.width (); ++x, dest += 4 )
        {
            const auto origin = row + ( horizontal ? 0 : x * 4 );
            int        r = 8192, g = 8192, b = 8192, a = 8192;
            for ( const auto& [ i, w ] : weights[ horizontal ? x : y ] )
            {
                auto p = origin + i * stride;
                r += p[ 0 ] * w;
                g += p[ 1 ] * w;
                b += p[ 2 ] * w;
                a += p[ 3 ] * w;
            }
            int alpha = qBound ( 0, a >> 14, 255 );
            dest[ 0 ] = uchar ( qBound ( 0, r >> 14, alpha ) );
            dest[ 1 ] = uchar ( qBound ( 0, g >> 14, alpha ) );
            dest[ 2 ] = uchar ( qBound ( 0, b >> 14, alpha ) );
            dest[ 3 ] = uchar ( alpha );
        }
    }
    result.setColorSpace ( img.colorSpace () );
    return result;
}
} // namespace
QImage resamplePhoto ( const QImage& input, QSize size, int method, int sharpness )
{
    if ( input.isNull () || size.isEmpty () )
        return {};
    QImage frame = input;
    if ( method == 3 )
        return input.scaled ( size, Qt::IgnoreAspectRatio, Qt::FastTransformation );
    if ( method == 0 )
        frame = input.scaled ( size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    else if ( size != input.size () )
    {
        const auto temporaryWidth  = qMin ( input.width (), size.width () * 3 );
        const auto temporaryHeight = qMin ( input.height (), size.height () * 3 );
        if ( temporaryWidth < input.width () || temporaryHeight < input.height () )
            frame = frame.scaled ( temporaryWidth, temporaryHeight, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        frame = frame.convertToFormat ( QImage::Format_RGBA8888_Premultiplied );
        frame = convolve ( frame, size.width (), method, true );
        frame = convolve ( frame, size.height (), method, false );
    }
    if ( sharpness <= 0 || frame.width () < 3 || frame.height () < 3 )
        return frame;
    sharpness   = qMin ( sharpness, 100 );
    frame       = frame.convertToFormat ( QImage::Format_RGBA8888_Premultiplied );
    auto result = frame.copy ();
    auto stride = frame.bytesPerLine ();
    if ( result.isNull () )
        return frame;
    for ( int y = 1; y < frame.height () - 1; ++y )
    {
        auto in  = frame.constScanLine ( y ) + 4;
        auto out = result.scanLine ( y ) + 4;
        for ( int x = 1; x < frame.width () - 1; ++x, in += 4, out += 4 )
        {
            for ( int c = 0; c < 3; ++c )
            {
                int detail = 4 * in[ c ] - in[ c - 4 ] - in[ c + 4 ] - in[ c - stride ] - in[ c + stride ];
                out[ c ]   = uchar ( qBound ( 0, in[ c ] + detail * sharpness / 120, int ( in[ 3 ] ) ) );
            }
        }
    }
    return result;
}
bool Effects::toneActive () const
{
    return tone.light || tone.contrast || tone.saturation || tone.gamma != 100 || tone.grayscale || tone.negative
        || tone.sepia || tone.channel;
}
bool Effects::same ( const Effects& o ) const
{
    return turns == o.turns && flip == o.flip && mirror == o.mirror && tone.light == o.tone.light
        && tone.contrast == o.tone.contrast && tone.saturation == o.tone.saturation && tone.gamma == o.tone.gamma
        && tone.grayscale == o.tone.grayscale && tone.negative == o.tone.negative && tone.sepia == o.tone.sepia
        && tone.channel == o.tone.channel;
}

QImage apply ( const QImage& source, const Effects& effects )
{
    if ( source.isNull () || !effects.active () )
        return source;
    QImage result = source;
    if ( effects.turns % 4 )
        result = result.transformed ( QTransform ().rotate ( ( effects.turns % 4 ) * 90 ) );
    if ( effects.mirror || effects.flip )
    {
#if QT_VERSION >= QT_VERSION_CHECK( 6, 9, 0 )
        Qt::Orientations directions;
        if ( effects.mirror )
            directions |= Qt::Horizontal;
        if ( effects.flip )
            directions |= Qt::Vertical;
        result = result.flipped ( directions );
#else
        result = result.mirrored ( effects.mirror, effects.flip );
#endif
    }
    if ( effects.toneActive () && !result.isNull () )
    {
        result = result.convertToFormat ( QImage::Format_RGBA8888 );
        av_tone_rgba ( result.bits (), result.width (), result.height (), result.bytesPerLine (), effects.tone );
    }
    return result;
}

AvHistogram histogram ( const QImage& image )
{
    if ( image.isNull () )
        return {};
    const auto sampled = image.sizeInBytes () > 16 * 1024 * 1024
                           ? image.scaled ( 2048, 2048, Qt::KeepAspectRatio, Qt::FastTransformation )
                           : image;
    const auto rgba    = sampled.convertToFormat ( QImage::Format_RGBA8888 );
    return av_histogram_rgba ( rgba.constBits (), rgba.width (), rgba.height (), rgba.bytesPerLine () );
}

namespace
{
bool withinLimit ( qint64 w, qint64 h )
{
    return w >= 1 && h >= 1 && w <= 131072 && h <= 131072 && w * h <= 96LL * 1024 * 1024;
}
QImage matte ( const QImage& input, QSize size )
{
    if ( input.isNull () || !withinLimit ( size.width (), size.height () ) )
        return {};
    QImage result ( size, QImage::Format_RGB32 );
    if ( result.isNull () )
        return {};
    result.fill ( Qt::white );
    result.setColorSpace ( input.colorSpace () );
    QPainter painter ( &result );
    painter.drawImage ( ( size.width () - input.width () ) / 2, ( size.height () - input.height () ) / 2, input );
    return result;
}
QString encode (
    QIODevice*        device,
    const QImage&     image,
    const QByteArray& format,
    int               quality,
    const Encoding&   settings = {}
)
{
    if ( image.isNull () )
        return "图像为空或尺寸超出限制。";
    QImage result = image;
    if ( ( format == "jpg" || format == "jpeg" || format == "bmp" ) && image.hasAlphaChannel () )
        result = matte ( image, image.size () );
    QImageWriter writer ( device, format );
    if ( format == "png" && settings.pngCompression >= 0 )
        writer.setCompression ( settings.pngCompression );
    if ( format == "jpg" || format == "jpeg" )
    {
        writer.setOptimizedWrite ( settings.optimizeJpeg );
        writer.setProgressiveScanWrite ( settings.progressiveJpeg );
    }
    if ( format != "png" && format != "bmp" )
        writer.setQuality ( qBound ( 1, quality, 100 ) );
    if ( !writer.write ( result ) )
        return writer.errorString ();
    return {};
}
} // namespace

QImage resizeTo ( const QImage& image, const Conversion& o )
{
    if ( image.isNull () )
        return {};
    if ( o.resize == Resize::Original )
        return image;
    const auto w = o.size.width (), h = o.size.height ();
    if ( !withinLimit ( w, h ) )
        return {};
    double x = double ( w ) / image.width (), y = double ( h ) / image.height ();
    switch ( o.resize )
    {
    case Resize::Inside:
    case Resize::Pad:
        x = y = qMin ( x, y );
        break;
    case Resize::Fill:
        x = y = qMax ( x, y );
        break;
    case Resize::Width:
        y = x;
        break;
    case Resize::Height:
        x = y;
        break;
    case Resize::Stretch:
        break;
    case Resize::Original:
        return image;
    }
    if ( !o.enlarge )
    {
        x = qMin ( 1., x );
        y = qMin ( 1., y );
    }
    const qint64 actualW = qMax ( 1LL, qRound64 ( x * image.width () ) );
    const qint64 actualH = qMax ( 1LL, qRound64 ( y * image.height () ) );
    if ( !withinLimit ( actualW, actualH ) )
        return {};
    auto scaled = resamplePhoto ( image, QSize ( int ( actualW ), int ( actualH ) ), o.sampling, o.sharpness );
    if ( scaled.isNull () )
        return {};
    if ( o.resize == Resize::Fill )
    {
        const auto cw = qMin ( w, scaled.width () ), ch = qMin ( h, scaled.height () );
        return scaled.copy ( ( scaled.width () - cw ) / 2, ( scaled.height () - ch ) / 2, cw, ch );
    }
    if ( o.resize == Resize::Pad )
        return matte ( scaled, o.size );
    return scaled;
}
QString saveImage ( const QImage& image, const QString& path, const QByteArray& fmt, int quality )
{
    QSaveFile file ( path );
    if ( !file.open ( QIODevice::WriteOnly ) )
        return file.errorString ();
    auto error = encode ( &file, image, fmt, quality );
    if ( !error.isEmpty () )
        return error;
    if ( !file.commit () )
        return file.errorString ();
    return {};
}
QString validatedStem ( const QString& stem )
{
    static const QRegularExpression invalid ( R"([\\/:*?"<>|\x00-\x1F])" );
    static const QRegularExpression special (
        R"(^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$))",
        QRegularExpression::CaseInsensitiveOption
    );
    auto safe = stem.left ( 180 ).trimmed ().replace ( invalid, "_" );
    while ( safe.endsWith ( '.' ) || safe.endsWith ( ' ' ) )
        safe.chop ( 1 );
    if ( safe.isEmpty () )
        safe = "图片";
    if ( safe.contains ( special ) )
        safe.prepend ( '_' );
    return safe;
}
namespace
{
QString outputStem ( const Entry& entry, const Conversion& settings )
{
    auto stem = validatedStem ( settings.prefix + QFileInfo ( entry.label () ).completeBaseName () );
#ifdef Q_OS_UNIX
    // A sanitized prefix such as "../" must not turn a visible result into a dotfile.
    if ( stem.startsWith ( '.' ) )
        stem.prepend ( '_' );
#endif
    return stem;
}
QByteArray targetFormat ( const Entry& entry, const Conversion& settings )
{
    if ( settings.format == "tiff32f" )
        return "tif";
    if ( settings.format != "auto" )
        return settings.format;
    auto original = QFileInfo ( entry.label () ).suffix ().toLower ();
    if ( original == "jpeg" )
        original = "jpg";
    if ( original == "tif" )
        original = "tiff";
    return writeFormats ().contains ( original ) ? original.toLatin1 () : QByteArray ( "png" );
}
QImage prepare ( Photo& source, const Conversion& o, const Cancel& cancel )
{
    auto image   = apply ( source.image, o.effects );
    source.image = {};
    if ( o.rotate % 4 )
        image = image.transformed ( QTransform ().rotate ( ( o.rotate % 4 ) * 90 ) );
    if ( cancelled ( cancel ) )
        return {};
    return resizeTo ( image, o );
}
QString encodePrepared (
    QIODevice*        out,
    const QImage&     image,
    const QByteArray& format,
    const Conversion& o,
    const QByteArray& exif
)
{
    if ( o.preserveExif && !exif.isEmpty () && ( format == "png" || format == "jpg" ) )
    {
        QBuffer temp;
        temp.open ( QIODevice::WriteOnly );
        auto err = encode ( &temp, image, format, o.quality, o.encoding );
        if ( !err.isEmpty () )
            return err;
        auto data = mergeExif ( temp.data (), exif, image.size () );
        return out->write ( data ) == data.size () ? QString{} : out->errorString ();
    }
    return encode ( out, image, format, o.quality, o.encoding );
}
} // namespace
Preview previewOne ( const Entry& entry, const Conversion& o, const Cancel& cancel )
{
    Preview result;
    if ( o.format == "tiff32f" )
    {
        const auto raw = readFloatOriginal ( entry, cancel );
        if ( raw.image.isNull () )
        {
            result.error = raw.error;
            return result;
        }
        result.pixels   = raw.image.size ();
        result.filename = outputStem ( entry, o ) + ".tif";
        result.image    = floatPreview ( raw.image, 1, 2900, cancel );
        result.bytes    = -1;
        if ( result.image.isNull () )
            result.error = "无法生成原值预览。";
        return result;
    }

    auto source = readPhoto ( entry, o.manageColor, 0, cancel, o.autoRotate );
    if ( source.image.isNull () )
    {
        result.error = source.error;
        return result;
    }
    auto image = prepare ( source, o, cancel );
    if ( cancelled ( cancel ) )
        return {};
    const auto format = targetFormat ( entry, o );
    result.pixels     = image.size ();
    result.filename   = outputStem ( entry, o ) + "." + QString::fromLatin1 ( format );
    if ( image.isNull () )
    {
        result.error = "尺寸超出限制";
        return result;
    }
    if ( image.sizeInBytes () <= 64LL * 1024 * 1024 )
    {
        QBuffer bytes;
        bytes.open ( QIODevice::WriteOnly );
        result.error = encodePrepared ( &bytes, image, format, o, source.exif );
        result.bytes = bytes.size ();
        if ( cancelled ( cancel ) )
            return {};
        auto compressed = QImage::fromData ( bytes.data (), format.constData () );
        if ( !compressed.isNull () )
            image = std::move ( compressed );
    }
    else
        result.bytes = -1;
    if ( qMax ( image.width (), image.height () ) > 2900 )
        image = image.scaled ( 2900, 2900, Qt::KeepAspectRatio, Qt::SmoothTransformation );
    result.image = image;
    return result;
}
Converted convertOne ( const Entry& entry, const Conversion& o, const Cancel& cancel )
{
    if ( cancelled ( cancel ) )
        return { {}, "已取消" };
    QDir dir ( o.destination );
    if ( o.destination.isEmpty () || !dir.exists () )
        return { {}, "输出文件夹不存在。" };
    const auto format   = targetFormat ( entry, o );
    const bool original = o.format == "tiff32f";
    if ( !original && !writeFormats ().contains ( QString::fromLatin1 ( format ) ) )
        return { {}, "不支持的格式。" };
    auto source =
        original ? readFloatOriginal ( entry, cancel ) : readPhoto ( entry, o.manageColor, 0, cancel, o.autoRotate );
    if ( cancelled ( cancel ) )
        return { {}, "已取消" };
    if ( source.image.isNull () )
        return { {}, source.error };
    auto image = original ? QImage{} : prepare ( source, o, cancel );
    if ( cancelled ( cancel ) )
        return { {}, "已取消" };
    QTemporaryFile tmp ( dir.absoluteFilePath ( ".astraview-XXXXXX" ) );
    if ( !tmp.open () )
        return { {}, tmp.errorString () };
    auto error =
        original ? writeFloatTiff ( tmp, source, cancel ) : encodePrepared ( &tmp, image, format, o, source.exif );
    if ( !error.isEmpty () )
        return { {}, error };
    if ( !tmp.flush () )
        return { {}, tmp.errorString () };
    tmp.close ();
    if ( cancelled ( cancel ) )
        return { {}, "已取消" };
    const auto stem = outputStem ( entry, o );
    for ( int n = 1; n <= 10000; ++n )
    {
        const auto suffix = n == 1 ? QString{} : QString ( " (%1)" ).arg ( n );
        const auto target = dir.absoluteFilePath ( stem + suffix + "." + QString::fromLatin1 ( format ) );
        if ( QFileInfo::exists ( target ) )
            continue;
        // QFile::rename never replaces an existing destination, even on a naming race.
        if ( tmp.rename ( target ) )
        {
            tmp.setAutoRemove ( false );
            return { target, {} };
        }
        if ( !QFileInfo::exists ( target ) )
            return { {}, tmp.errorString () };
    }
    return { {}, "同名文件过多。" };
}
} // namespace view
