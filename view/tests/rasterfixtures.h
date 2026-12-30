// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QBuffer>
#include <QDataStream>
#include <QPainter>
#include <QtEndian>
#include <zlib.h>

namespace view::fixtures
{
inline QByteArray be32 ( quint32 n )
{
    QByteArray bytes ( 4, Qt::Uninitialized );
    qToBigEndian<quint32> ( n, bytes.data () );
    return bytes;
}
inline QByteArray chunk ( const QByteArray& type, const QByteArray& data )
{
    const auto body = type + data;
    return be32 ( data.size () ) + body
         + be32 ( crc32 ( 0, reinterpret_cast<const Bytef*> ( body.data () ), uInt ( body.size () ) ) );
}
inline QImage panel ( const QSize size, QColor tint, QColor spot )
{
    QImage image ( size, QImage::Format_RGBA8888 );
    image.fill ( tint );
    QPainter paint ( &image );
    paint.setRenderHint ( QPainter::Antialiasing );
    paint.setPen ( Qt::NoPen );
    paint.setBrush ( spot );
    paint.drawEllipse ( QPointF ( size.width () / 2., size.height () / 2. ), 47., 47. );
    paint.setBrush ( Qt::NoBrush );
    paint.setPen ( QPen ( spot, 3 ) );
    paint.drawEllipse ( QPointF ( size.width () / 2., size.height () / 2. ), 57., 57. );
    return image;
}
inline QByteArray deflate ( const QImage& image )
{
    QByteArray rows;
    for ( int i = 0; i < image.height (); ++i )
    {
        rows.append ( '\0' );
        rows.append ( reinterpret_cast<const char*> ( image.constScanLine ( i ) ), image.width () * 4 );
    }
    return qCompress ( rows ).mid ( 4 );
}

// First frame either uses IDAT or follows an unrelated magenta still image.
// Split every fdAT payload inside its zlib header to exercise arbitrary chunking.
inline QByteArray apng ( bool poster = false, quint32 plays = 0, bool badSequence = false )
{
    const QSize size ( 420, 260 );
    const auto  base = panel ( size, QColor ( 26, 62, 99 ), QColor ( "#80c5ff" ) );
    auto        png  = QByteArray ( "\x89PNG\r\n\x1a\n" )
                     + chunk ( "IHDR", be32 ( 420 ) + be32 ( 260 ) + QByteArray::fromHex ( "0806000000" ) );
    png += chunk ( "sRGB", QByteArray ( 1, '\0' ) );
    png += chunk ( "acTL", be32 ( 4 ) + be32 ( plays ) );
    if ( poster )
        png += chunk ( "IDAT", deflate ( panel ( size, Qt::magenta, Qt::white ) ) );
    quint32 serial = 0;
    auto    add    = [ & ] ( int x, const QImage& image, int num, int den, int dispose, int blend )
    {
        QByteArray  control;
        QDataStream out ( &control, QIODevice::WriteOnly );
        out << serial++ << quint32 ( image.width () ) << quint32 ( image.height () ) << quint32 ( x ) << quint32 ( 0 )
            << quint16 ( num ) << quint16 ( den ) << quint8 ( dispose ) << quint8 ( blend );
        png += chunk ( "fcTL", control );
        const auto data = deflate ( image );
        if ( !poster && serial == 1 )
        {
            png += chunk ( "IDAT", data.left ( 1 ) );
            png += chunk ( "IDAT", data.mid ( 1 ) );
        }
        else
        {
            if ( badSequence )
                ++serial;
            png += chunk ( "fdAT", be32 ( serial++ ) + data.left ( 1 ) );
            png += chunk ( "fdAT", be32 ( serial++ ) + data.mid ( 1 ) );
        }
    };
    add ( 0, poster ? base.copy ( 0, 0, 280, 260 ) : base, 18, 100, 0, 0 );
    add ( 0, panel ( { 140, 260 }, QColor ( 244, 116, 25, 128 ), QColor ( "#ffdf92" ) ), 32, 0, 2, 1 );
    add ( 140, panel ( { 140, 260 }, QColor ( 37, 220, 163, 198 ), QColor ( "#dbfdee" ) ), 6, 25, 1, 0 );
    add ( 280, panel ( { 140, 260 }, Qt::transparent, QColor ( "#fcb834" ) ), 1, 8, 0, 0 );
    return png + chunk ( "IEND", {} );
}
inline QByteArray indexedPng ()
{
    auto png = QByteArray ( "\x89PNG\r\n\x1a\n" )
             + chunk ( "IHDR", be32 ( 3 ) + be32 ( 1 ) + QByteArray::fromHex ( "0803000000" ) );
    png += chunk ( "PLTE", QByteArray::fromHex ( "ff000000ff000000ff" ) );
    png += chunk ( "tRNS", QByteArray::fromHex ( "ff8000" ) );
    png += chunk ( "acTL", be32 ( 3 ) + be32 ( 1 ) );
    auto control = [] ( quint32 serial, int width, int x, const char* timing )
    {
        return chunk (
            "fcTL",
            be32 ( serial ) + be32 ( width ) + be32 ( 1 ) + be32 ( x ) + be32 ( 0 ) + QByteArray::fromHex ( timing )
        );
    };
    png += control ( 0, 3, 0, "000000000200" );
    png += chunk ( "IDAT", qCompress ( QByteArray::fromHex ( "00000102" ) ).mid ( 4 ) );
    png += control ( 1, 1, 1, "0001000a0001" );
    png += chunk ( "fdAT", be32 ( 2 ) + qCompress ( QByteArray::fromHex ( "0001" ) ).mid ( 4 ) );
    png += control ( 3, 3, 0, "0001000a0000" );
    png += chunk ( "fdAT", be32 ( 4 ) + qCompress ( QByteArray::fromHex ( "00020100" ) ).mid ( 4 ) );
    return png + chunk ( "IEND", {} );
}
inline QByteArray qoi ( quint32 w, quint32 h, QByteArray data, bool linear = false )
{
    return "qoif" + be32 ( w ) + be32 ( h ) + '\x04' + char ( linear ) + data + QByteArray ( "\0\0\0\0\0\0\0\1", 8 );
}
inline QByteArray qoiPanel ()
{
    auto       image = panel ( { 210, 130 }, QColor ( "#196e85" ), QColor ( "#e4ffbc" ) );
    QByteArray data;
    for ( int y = 0; y < image.height (); ++y )
        for ( int x = 0; x < image.width (); ++x )
            data.append ( '\xff' ).append ( reinterpret_cast<const char*> ( image.constScanLine ( y ) + x * 4 ), 4 );
    return qoi ( image.width (), image.height (), data );
}
} // namespace view::fixtures
