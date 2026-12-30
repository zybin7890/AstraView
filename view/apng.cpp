// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "rasters.h"

#include <QColorSpace>
#include <QImageReader>
#include <QPainter>
#include <QScopeGuard>
#include <QtEndian>
#include <QVariant>
#include <zlib.h>

namespace view
{
namespace
{
// PNG Third Edition, sections 4.9 and 11.3.6. Keep offsets to compressed
// frames. Qt's PNG decoder handles filtering, palettes, Adam7 and color data.
quint32 number ( const QByteArray& bytes, int at = 0 )
{
    return qFromBigEndian<quint32> ( bytes.constData () + at );
}
quint32 checksum ( const QByteArray& type, QByteArrayView data )
{
    auto crc = crc32 ( 0, reinterpret_cast<const Bytef*> ( type.constData () ), 4 );
    if ( !data.empty () )
        crc = crc32 ( crc, reinterpret_cast<const Bytef*> ( data.data () ), uInt ( data.size () ) );
    return quint32 ( crc );
}
struct Chunk
{
    qint64     pos    = 0;
    quint32    length = 0;
    QByteArray type;
    bool       locate ( QIODevice* device, qint64& offset, qint64 limit )
    {
        if ( limit - offset < 12 || !device->seek ( offset ) )
            return false;
        const auto header = device->read ( 8 );
        if ( header.size () != 8 )
            return false;
        length = number ( header );
        if ( length > 0x7fffffff || length > limit - offset - 12 )
            return false;
        type   = header.mid ( 4 );
        pos    = offset + 8;
        offset = pos + length + 4;
        return true;
    }
    bool fetch ( QIODevice* device, QByteArray& data ) const
    {
        if ( !device->seek ( pos ) )
            return false;
        data           = device->read ( length );
        const auto crc = device->read ( 4 );
        return data.size () == length && crc.size () == 4 && number ( crc ) == checksum ( type, data );
    }
};
void append ( QByteArray& png, const QByteArray& type, QByteArrayView data )
{
    char value[ 4 ];
    qToBigEndian<quint32> ( quint32 ( data.size () ), value );
    png.append ( value, 4 );
    png.append ( type );
    if ( !data.empty () )
        png.append ( data.data (), data.size () );
    qToBigEndian<quint32> ( checksum ( type, data ), value );
    png.append ( value, 4 );
}
struct Frame
{
    QRect     area;
    int       delay = 0, dispose = 0, blend = 0, restart = 0;
    bool      usesDefault = false;
    qsizetype first = 0, count = 0;
    qint64    bytes = 0;
};
struct Sequence
{
    QByteArray   header, shared;
    QSize        size;
    int          repeats = 0;
    QList<Frame> frames;
    QList<Chunk> parts;

    bool parse ( QIODevice* device )
    {
        if ( !device || device->isSequential () || device->peek ( 8 ) != pngSignature )
            return false;
        const auto start = device->pos (), limit = device->size ();
        auto       restore = qScopeGuard (
            [ & ]
            {
                device->seek ( start );
            }
        );
        qint64 offset = start + 8;
        Chunk  chunk;
        if ( !chunk.locate ( device, offset, limit ) || chunk.type != "IHDR" || chunk.length != 13
             || !chunk.fetch ( device, header ) )
            return false;
        const quint32 w = number ( header ), h = number ( header, 4 );
        if ( !w || !h || quint64 ( w ) * h > 128ULL * 1024 * 1024 )
            return false;
        size                = QSize ( int ( w ), int ( h ) );
        quint32    expected = 0, serial = 0;
        bool       seenData = false, doneData = false;
        QByteArray data;
        for ( int n = 0; n < 1000000 && chunk.locate ( device, offset, limit ); ++n )
        {
            const auto& type = chunk.type;
            if ( seenData && type != "IDAT" )
                doneData = true;
            if ( type == "acTL" )
            {
                if ( seenData || expected || chunk.length != 8 || !chunk.fetch ( device, data ) )
                    return false;
                expected         = number ( data );
                const auto plays = number ( data, 4 );
                if ( !expected || expected > 1000000 || plays > 0x7fffffff )
                    return false;
                repeats = plays ? int ( plays ) - 1 : -1;
            }
            else if ( type == "fcTL" )
            {
                if ( frames.size () >= expected || ( !frames.empty () && !frames.last ().bytes ) || chunk.length != 26
                     || !chunk.fetch ( device, data ) || number ( data ) != serial++ )
                    return false;
                const auto width = number ( data, 4 ), height = number ( data, 8 );
                const auto x = number ( data, 12 ), y = number ( data, 16 );
                if ( !width || !height || width > w || height > h || x > w - width || y > h - height )
                    return false;
                if ( !seenData && ( w != width || h != height ) )
                    return false;
                Frame frame;
                frame.area            = QRect ( int ( x ), int ( y ), int ( width ), int ( height ) );
                frame.usesDefault     = !seenData;
                frame.first           = parts.size ();
                const int numerator   = qFromBigEndian<quint16> ( data.constData () + 20 );
                int       denominator = qFromBigEndian<quint16> ( data.constData () + 22 );
                if ( !denominator )
                    denominator = 100;
                frame.delay   = qMax ( 1, ( numerator * 1000 + denominator / 2 ) / denominator );
                frame.dispose = uchar ( data[ 24 ] );
                frame.blend   = uchar ( data[ 25 ] );
                if ( frame.dispose > 2 || frame.blend > 1 )
                    return false;
                if ( frames.empty () && frame.dispose == 2 )
                    frame.dispose = 1;
                // A full source frame is independent unless the following frame
                // must restore the previous canvas.
                if ( !frame.blend && frame.area.size () == size && frame.dispose != 2 )
                    frame.restart = int ( frames.size () );
                else if ( !frames.isEmpty () )
                    frame.restart = frames.last ().restart;
                frames.append ( frame );
            }
            else if ( type == "IDAT" || type == "fdAT" )
            {
                const bool idat = type == "IDAT";
                if ( idat )
                {
                    if ( !expected || doneData )
                        return false;
                    seenData = true;
                    if ( frames.empty () )
                        continue; // Standalone poster, never part of the animation.
                }
                else
                {
                    if ( !seenData || frames.empty () || chunk.length < 4 )
                        return false;
                    const auto seq = device->read ( 4 );
                    if ( seq.size () != 4 || number ( seq ) != serial++ )
                        return false;
                }
                auto& frame = frames.last ();
                if ( frame.usesDefault != idat )
                    return false;
                frame.bytes += chunk.length - ( idat ? 0 : 4 );
                if ( frame.bytes > 256LL * 1024 * 1024 )
                    return false;
                ++frame.count;
                parts.append ( chunk );
            }
            else if ( type == "IEND" )
            {
                return seenData && !frames.empty () && frames.size () == expected && frames.last ().bytes
                    && chunk.length == 0 && chunk.fetch ( device, data );
            }
            else if (
                !seenData
                && ( type == "PLTE" || type == "tRNS" || type == "sRGB" || type == "iCCP" || type == "gAMA"
                     || type == "cHRM" || type == "sBIT" || type == "pHYs" || type == "cICP" )
            )
            {
                if ( shared.size () + chunk.length > 16 * 1024 * 1024 || !chunk.fetch ( device, data ) )
                    return false;
                append ( shared, type, data );
            }
            else if ( !( type[ 0 ] & 0x20 ) )
                return false; // Unknown critical chunk.
        }
        return false;
    }
    QImage decode ( QIODevice* device, const Frame& frame ) const
    {
        QByteArray ihdr = header;
        qToBigEndian<quint32> ( frame.area.width (), ihdr.data () );
        qToBigEndian<quint32> ( frame.area.height (), ihdr.data () + 4 );
        QByteArray png ( pngSignature );
        png.reserve ( 45 + shared.size () + frame.bytes + frame.count * 12 );
        append ( png, "IHDR", ihdr );
        png.append ( shared );
        QByteArray part;
        for ( qsizetype i = 0; i < frame.count; ++i )
        {
            auto& chunk = parts.at ( frame.first + i );
            if ( !chunk.fetch ( device, part ) )
                return {};
            append ( png, "IDAT", QByteArrayView ( part ).sliced ( frame.usesDefault ? 0 : 4 ) );
        }
        append ( png, "IEND", {} );
        return QImage::fromData ( png, "PNG" );
    }
};

class ApngHandler final : public QImageIOHandler
{
    mutable Sequence sequence;
    mutable bool     checked = false, valid = false;
    QImage           canvas, backup;
    int              current = -1, next = 0;

    bool loaded () const
    {
        if ( !checked )
        {
            checked = true;
            valid   = sequence.parse ( device () );
        }
        return valid;
    }
    bool compose ( int index )
    {
        const auto& frame = sequence.frames.at ( index );
        const auto  patch = sequence.decode ( device (), frame );
        if ( patch.size () != frame.area.size () )
            return false;
        const auto fmt = sequence.header[ 8 ] == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
        if ( !frame.blend && frame.area.size () == sequence.size && frame.dispose != 2 )
        {
            canvas  = patch.convertToFormat ( fmt );
            backup  = {};
            current = index;
            return !canvas.isNull ();
        }
        if ( index == 0 )
        {
            if ( !allocateImage ( sequence.size, fmt, &canvas ) )
                return false;
            canvas.setColorSpace ( patch.colorSpace () );
            canvas.fill ( Qt::transparent );
            backup = {};
        }
        else
        {
            auto& last = sequence.frames.at ( index - 1 );
            if ( last.dispose )
            {
                QPainter painter ( &canvas );
                painter.setCompositionMode ( QPainter::CompositionMode_Source );
                if ( last.dispose == 1 )
                    painter.fillRect ( last.area, Qt::transparent );
                else
                    painter.drawImage ( last.area.topLeft (), backup );
                backup = {};
            }
        }
        if ( frame.dispose == 2 )
        {
            backup = canvas.copy ( frame.area );
            if ( backup.isNull () )
                return false;
        }
        QPainter painter ( &canvas );
        if ( !frame.blend )
            painter.setCompositionMode ( QPainter::CompositionMode_Source );
        painter.drawImage ( frame.area.topLeft (), patch );
        current = index;
        return true;
    }

public:
    bool canRead () const override
    {
        return next < imageCount ();
    }
    int imageCount () const override
    {
        return loaded () ? int ( sequence.frames.size () ) : 0;
    }
    int currentImageNumber () const override
    {
        return current;
    }
    bool jumpToImage ( int i ) override
    {
        if ( i < 0 || i >= imageCount () )
            return false;
        next = i;
        return true;
    }
    bool jumpToNextImage () override
    {
        return jumpToImage ( current + 1 );
    }
    int loopCount () const override
    {
        return imageCount () > 1 ? sequence.repeats : 0;
    }
    int nextImageDelay () const override
    {
        return current >= 0 ? sequence.frames.at ( current ).delay : 0;
    }
    bool supportsOption ( ImageOption opt ) const override
    {
        if ( opt == Animation )
            return !device () || device ()->size () == 0 || imageCount () > 1;
        return opt == Size;
    }
    QVariant option ( ImageOption opt ) const override
    {
        if ( opt == Size && loaded () )
            return sequence.size;
        if ( opt == Animation )
            return supportsOption ( Animation );
        return {};
    }
    bool read ( QImage* image ) override
    {
        if ( !image || !canRead () )
            return false;
        const auto restart = sequence.frames.at ( next ).restart;
        if ( next < current || current < restart - 1 )
            current = restart - 1;
        while ( current < next )
        {
            if ( !compose ( current + 1 ) )
            {
                valid = false;
                return false;
            }
        }
        *image = canvas;
        ++next;
        return true;
    }
};
} // namespace

bool hasAnimationControl ( QIODevice* device )
{
    if ( !device || device->isSequential () || device->peek ( 8 ) != pngSignature )
        return false;
    const auto start = device->pos (), limit = device->size ();
    auto       restore = qScopeGuard (
        [ & ]
        {
            device->seek ( start );
        }
    );
    qint64 offset = start + 33;
    Chunk  chunk;
    for ( int n = 0; n < 1000000 && chunk.locate ( device, offset, limit ); ++n )
    {
        if ( chunk.type == "acTL" )
            return chunk.length == 8;
        if ( chunk.type == "IDAT" || chunk.type == "IEND" )
            break;
    }
    return false;
}
QImage pngPoster ( QIODevice* device, int thumbSide )
{
    if ( !device || !device->seek ( 0 ) || device->peek ( 8 ) != pngSignature )
        return {};
    QImageReader reader ( device, "png" );
    reader.setAutoDetectImageFormat ( false );
    const auto size = reader.size ();
    if ( size.isEmpty () || qint64 ( size.width () ) * size.height () > 128LL * 1024 * 1024 )
        return {};
    if ( thumbSide > 0 && qMax ( size.width (), size.height () ) > thumbSide )
        reader.setScaledSize (
            size.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio ).expandedTo ( QSize ( 1, 1 ) )
        );
    return reader.read ();
}
QImageIOHandler* animatedPngReader ()
{
    return new ApngHandler;
}
} // namespace view
