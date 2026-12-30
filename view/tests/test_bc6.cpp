// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "operations.h"

#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QtCore/qfloat16.h>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

namespace view
{
namespace
{
QByteArray surface ( int width, int height, int type )
{
    const int  length = 16 * ( ( width + 3 ) / 4 ) * ( ( height + 3 ) / 4 );
    QByteArray bytes ( 148 + length, 0 );
    bytes.replace ( 0, 4, "DDS " );
    bytes.replace ( 84, 4, "DX10" );
    auto put = [ & ] ( int offset, quint32 value )
    {
        qToLittleEndian ( value, bytes.data () + offset );
    };
    put ( 4, 124 );
    put ( 8, 0x81007 );
    put ( 12, height );
    put ( 16, width );
    put ( 20, length );
    put ( 76, 32 );
    put ( 80, 4 );
    put ( 108, 0x1000 );
    put ( 128, type );
    put ( 132, 3 );
    put ( 140, 1 );
    return bytes;
}

QByteArray allModes ( int type )
{
    // One row per prefix, including all four reserved ones, one column
    // per partition. The input bytes are independent of the decoder.
    auto          bytes   = surface ( 128, 72, type );
    constexpr int codes[] = { 0, 1, 2, 6, 10, 14, 18, 22, 26, 30, 3, 7, 11, 15, 19, 23, 27, 31 };
    quint32       state   = 0xcafed00d;
    auto*         p       = reinterpret_cast<uchar*> ( bytes.data () + 148 );
    for ( int code : codes )
        for ( int part = 0; part < 32; ++part, p += 16 )
        {
            for ( int j = 0; j < 16; ++j )
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                p[ j ] = uchar ( state >> 24 );
            }
            p[ 0 ] = uchar ( ( p[ 0 ] & ( code < 2 ? 252 : 224 ) ) | code );
            if ( ( code & 3 ) != 3 )
            {
                p[ 9 ]  = uchar ( ( p[ 9 ] & 31 ) | ( part << 5 ) );
                p[ 10 ] = uchar ( ( p[ 10 ] & 252 ) | ( part >> 3 ) );
            }
        }
    return bytes;
}

QByteArray card ( bool sign )
{
    // A mode 11 block with all indices zero is a constant colour.
    // Exercise cropped edge blocks, negative channels and two super-whites.
    auto      bytes    = surface ( 15, 7, sign ? 96 : 95 );
    const int levels[] = { sign ? 214 : 429, sign ? 247 : 495, sign ? 280 : 561, sign ? 313 : 627 };
    for ( int i = 0; i < 8; ++i )
    {
        int           r = levels[ i % 4 ], g = i < 4 ? r : sign ? ( 1024 - 247 ) : 0, b = i < 4 ? r : 0;
        const quint64 block = 3 | ( quint64 ( r ) << 5 ) | ( quint64 ( g ) << 15 ) | ( quint64 ( b ) << 25 );
        qToLittleEndian ( block, bytes.data () + 148 + 16 * i );
    }
    return bytes;
}
} // namespace

class Bc6Test final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString       save ( const QString& name, const QByteArray& bytes )
    {
        QFile f ( dir.filePath ( name ) );
        return f.open ( QIODevice::WriteOnly ) && f.write ( bytes ) == bytes.size () ? f.fileName () : QString ();
    }
    void check ( const Entry& entry, bool sign )
    {
        const auto photo = readPhoto ( entry, false );
        QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
        QCOMPARE ( photo.format, "DDS" );
        QCOMPARE ( photo.image.size (), QSize ( 15, 7 ) );
        QCOMPARE ( photo.image.format (), QImage::Format_RGBA64 );
        QCOMPARE ( photo.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        const auto& raw = photo.hdrSource;
        QCOMPARE ( raw.format (), QImage::Format_RGBX16FPx4 );
        QCOMPARE ( raw.text ( "DdsBc6h" ), sign ? "SF16" : "UF16" );
        const auto* in = reinterpret_cast<const qfloat16*> ( raw.constScanLine ( 6 ) );
        QCOMPARE ( float ( in[ 1 ] ), sign ? -0.99267578125f : 0.f );
        QVERIFY ( float ( in[ 14 * 4 ] ) > 15.f );
        const auto* row = reinterpret_cast<const QRgba64*> ( photo.image.constScanLine ( 0 ) );
        for ( int i = 0; i < 4; ++i )
        {
            constexpr int unsignedSteps[] = { 35230, 57725, 63699, 65082 };
            constexpr int signedSteps[]   = { 35096, 57662, 63685, 65079 };
            QVERIFY ( qAbs ( int ( row[ 4 * i ].red () ) - ( sign ? signedSteps : unsignedSteps )[ i ] ) <= 2 );
        }
        const auto red = photo.image.pixelColor ( 0, 6 );
        QVERIFY ( red.red () > 120 && red.green () == 0 && red.blue () == 0 );
        const auto frame = hdr::convert ( raw, {}, hdr::Output::ScRgb );
        QVERIFY ( !frame.isNull () );
        const auto* sc = reinterpret_cast<const qfloat16*> ( frame.constScanLine ( 6 ) );
        QVERIFY ( float ( sc[ 14 * 4 ] ) > 39.f );
        QVERIFY ( sign ? float ( sc[ 1 ] ) < -2.f : float ( sc[ 1 ] ) == 0.f );
        const auto thumb = readPhoto ( entry, true, 8 );
        QCOMPARE ( thumb.image.size (), QSize ( 8, 3 ) );
        QCOMPARE ( thumb.image.format (), QImage::Format_RGBA64 );
        QVERIFY ( thumb.hdrSource.isNull () );
        QVERIFY ( thumb.image.pixelColor ( 7, 0 ).red () > thumb.image.pixelColor ( 2, 0 ).red () );
        Conversion options;
        options.destination = dir.path ();
        options.format      = "png";
        const auto result   = convertOne ( entry, options );
        QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
        QCOMPARE ( QImage ( result.path ).convertToFormat ( QImage::Format_RGBA64 ), photo.image );
        qInfo () << entry.label () << "CBZ" << entry.inArchive () << "SDR" << row[ 0 ].red () << row[ 4 ].red ()
                 << row[ 8 ].red () << row[ 12 ].red ();
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
    }
    void reference ()
    {
        // D3D11 WARP, Texture2D.Load into R16G16B16A16_FLOAT, row-major.
        for ( int type : { 94, 95, 96 } )
        {
            const auto path  = save ( QString ( "mode%1.dds" ).arg ( type ), allModes ( type ) );
            const auto photo = readPhoto ( { path } );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            const auto& img = photo.hdrSource;
            QCOMPARE ( img.size (), QSize ( 128, 72 ) );
            const QByteArrayView pixels ( reinterpret_cast<const char*> ( img.constBits () ), img.sizeInBytes () );
            QCOMPARE (
                QCryptographicHash::hash ( pixels, QCryptographicHash::Sha256 ).toHex (),
                type == 96 ? QByteArray ( "51a209821a40671a8640b2e0d756c28d273a26bdc0b54a65f69e28c3a72f4b33" )
                           : QByteArray ( "69272ceef65df8f2cf5d5415697f4a76063755f0f712b1a93346f48bcbe28e77" )
            );
        }
    }
    void disk ()
    {
        for ( bool sign : { false, true } )
            check ( { save ( sign ? "有符号.dds" : "无符号.DDS", card ( sign ) ) }, sign );
    }
    void archive ()
    {
        const auto exe = codecPath ();
        if ( exe.isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        QVERIFY ( !save ( "signed.dds", card ( true ) ).isEmpty () );
        QVERIFY ( !save ( "unsigned.dds", card ( false ) ).isEmpty () );
        const auto path = dir.filePath ( "纹理 [HDR].cbz" );
        QProcess   pack;
        pack.setWorkingDirectory ( dir.path () );
        pack.start ( exe, { "a", "-tzip", path, "signed.dds", "unsigned.dds" } );
        QVERIFY ( pack.waitForFinished ( 15000 ) );
        QCOMPARE ( pack.exitCode (), 0 );
        const auto files = scan ( { path } );
        QVERIFY2 ( files.error.isEmpty (), qPrintable ( files.error ) );
        QCOMPARE ( files.entries.size (), 2 );
        for ( const auto& entry : files.entries )
        {
            QVERIFY ( entry.inArchive () );
            check ( entry, entry.label () == "signed.dds" );
        }
    }
    void truncated ()
    {
        auto bytes = card ( true );
        bytes.chop ( 1 );
        const auto path = save ( "bad.dds", bytes );
        QVERIFY ( !path.isEmpty () );
        QVERIFY ( readPhoto ( { path } ).image.isNull () );
        QVERIFY ( readPhoto ( { path }, false, 8 ).image.isNull () );
    }
};
} // namespace view
QTEST_GUILESS_MAIN ( view::Bc6Test )
#include "test_bc6.moc"
