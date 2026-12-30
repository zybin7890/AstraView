// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "window.h"

#include <QBuffer>
#include <QColorSpace>
#include <QDir>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

namespace view
{
namespace
{
void near ( const QColor& actual, QColor expected, int tolerance = 3 )
{
    QVERIFY2 (
        qAbs ( actual.red () - expected.red () ) <= tolerance
            && qAbs ( actual.green () - expected.green () ) <= tolerance
            && qAbs ( actual.blue () - expected.blue () ) <= tolerance,
        qPrintable ( actual.name () + " expected " + expected.name () )
    );
}

void checkCard ( const QImage& img, QSize sensor, int angle, bool neutral = true )
{
    const auto size = angle ? sensor.transposed () : sensor;
    QCOMPARE ( img.size (), size );
    // The test source uses linear RGB patches, with the stored R and B
    // samples divided by the camera's declared gains of 2 and 1.5.
    constexpr QRgb colors[] = { 0xffe74538, 0xff38da45, 0xff3038da, 0xff262626, 0xff898989, 0xffe7e7e7 };
    for ( int i = 0; i < 6; ++i )
    {
        int    x     = sensor.width () * ( 1 + 2 * ( i % 3 ) ) / 6;
        int    y     = sensor.height () * ( 1 + 2 * ( i / 3 ) ) / 4;
        QPoint point = angle == 90  ? QPoint ( sensor.height () - 1 - y, x )
                     : angle == -90 ? QPoint ( y, sensor.width () - 1 - x )
                                    : QPoint ( x, y );
        if ( neutral )
            near ( img.pixelColor ( point ), QColor ( colors[ i ] ) );
        else if ( i == 4 )
            near ( img.pixelColor ( point ), QColor ( 99, 137, 113 ) );
    }
}
} // namespace

class CameraRawTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString       cards;
    void          pipeline ( const QString& path, bool archive )
    {
        auto c = scan ( { path } );
        QVERIFY2 ( c.error.isEmpty (), qPrintable ( c.error ) );
        QCOMPARE ( c.entries.size (), 4 );
        Conversion cfg;
        cfg.destination = dir.filePath ( "out" );
        cfg.format      = "auto";
        for ( auto& entry : c.entries )
        {
            auto name = entry.label ();
            qInfo () << name << archive;
            QVERIFY ( supported ( name ) );
            QCOMPARE ( entry.inArchive (), archive );
            const bool portrait   = name.contains ( "portrait" );
            const bool compressed = name.contains ( "compressed" );
            const bool neutral    = !name.contains ( "uncorrected" );
            const auto size       = compressed ? QSize ( 384, 256 ) : QSize ( 192, 128 );
            const int  angle      = portrait ? 90 : compressed ? -90 : 0;
            auto       photo      = readPhoto ( entry );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            QCOMPARE ( photo.format, QString ( "DNG" ) );
            QCOMPARE ( photo.frames, 1 );
            QCOMPARE ( photo.image.depth (), 64 );
            QCOMPARE ( photo.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
            checkCard ( photo.image, size, angle, neutral );
            auto raw = readPhoto ( entry, true, 0, {}, false );
            checkCard ( raw.image, size, 0, neutral );
            if ( neutral )
            {
                auto gray = raw.image.pixelColor ( size.width () / 2, size.height () * 3 / 4 ).rgba64 ();
                QVERIFY ( gray.green () % 257 != 0 ); // not an expanded eight-bit code
            }
            auto reduced = readPhoto ( entry, true, 48 );
            QVERIFY2 ( reduced.error.isEmpty (), qPrintable ( reduced.error ) );
            if ( portrait )
            {
                // The camera JPEG is deliberately pink/cyan. The full-size
                // path and export must still show the six sensor patches.
                QCOMPARE ( reduced.image.size (), QSize ( 32, 48 ) );
                near ( reduced.image.pixelColor ( 16, 12 ), QColor ( 236, 30, 209 ) );
                near ( reduced.image.pixelColor ( 16, 36 ), QColor ( 30, 207, 229 ) );
                checkCard ( readPhoto ( entry, true, 144 ).image, QSize ( 144, 96 ), 90 );
            }
            else
                checkCard ( reduced.image, QSize ( 48, 32 ), angle, neutral );
            const auto preview = previewOne ( entry, cfg );
            QVERIFY2 ( preview.error.isEmpty (), qPrintable ( preview.error ) );
            checkCard ( preview.image, size, angle, neutral );
            auto converted = convertOne ( entry, cfg );
            QVERIFY2 ( converted.error.isEmpty (), qPrintable ( converted.error ) );
            QVERIFY ( converted.path.endsWith ( ".png" ) );
            QImage png ( converted.path );
            checkCard ( png, size, angle, neutral );
            QCOMPARE ( png.depth (), 64 );
        }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
        QImageReader::setAllocationLimit ( 512 );
        cards = dir.filePath ( "相机卡" );
        QVERIFY ( QDir ().mkpath ( cards ) );
        QVERIFY ( QDir ().mkpath ( dir.filePath ( "out" ) ) );
        for ( auto name : { "bayer.dng", "portrait.DNG", "compressed.dng", "uncorrected.dng" } )
        {
            auto from = QFINDTESTDATA ( QString ( "raw/" ) + name );
            QVERIFY ( QFile::copy ( from, cards + "/" + name ) );
        }
    }
    void disk ()
    {
        pipeline ( cards, false );
    }
    void archive ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        const auto archive = dir.filePath ( "自制 [RAW].cbz" );
        QProcess   p;
        p.setWorkingDirectory ( cards );
        p.start ( codecPath (), { "a", "-tzip", archive, "*" } );
        QVERIFY ( p.waitForFinished ( 15000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        pipeline ( archive, true );
    }
    void failuresAndSniffing ()
    {
        QFile f ( cards + "/portrait.DNG" );
        QVERIFY ( f.open ( QIODevice::ReadOnly ) );
        auto bytes = f.readAll ();
#ifdef Q_OS_LINUX
        // Linux selects LibRaw in the viewer, before the system's Qt plugins.
        auto decode = [ this ] ( const QByteArray& data, int side = 0 )
        {
            QFile sample ( dir.filePath ( "probe.dng" ) );
            if ( !sample.open ( QIODevice::WriteOnly ) || sample.write ( data ) != data.size () )
            {
                QTest::qFail ( "Cannot write test card", __FILE__, __LINE__ );
                return QImage{};
            }
            sample.close ();
            Entry entry{ sample.fileName (), {}, data.size (), {}, { } };
            return readPhoto ( entry, true, side, {}, false ).image;
        };
        checkCard ( decode ( bytes ), QSize ( 192, 128 ), 0 );
#else
        QBuffer device ( &bytes );
        QVERIFY ( device.open ( QIODevice::ReadOnly ) );
        QImageReader r ( &device, "dng" );
        QCOMPARE ( r.size (), QSize ( 192, 128 ) );
        QCOMPARE ( r.transformation (), QImageIOHandler::TransformationRotate90 );
        r.setAutoTransform ( true );
        checkCard ( r.read (), QSize ( 192, 128 ), 90 );
        auto decode = [] ( QByteArray data, int side = 0 )
        {
            if ( !side )
                return QImage::fromData ( data, "dng" );
            QBuffer damaged ( &data );
            if ( !damaged.open ( QIODevice::ReadOnly ) )
                return QImage{};
            QImageReader fallback ( &damaged, "dng" );
            fallback.setScaledSize ( QSize ( side, side * 2 / 3 ) );
            return fallback.read ();
        };
#endif
        QVERIFY ( decode ( bytes.left ( 32 ) ).isNull () );
        // Removing APP0 alone leaves a decodable JPEG. Remove the complete
        // preview, keeping TIFF offsets and the raw strip intact.
        const auto start = bytes.indexOf ( QByteArray::fromHex ( "ffd8ffe0" ) );
        const auto end   = bytes.indexOf ( QByteArray::fromHex ( "ffd9" ), start );
        QVERIFY ( start > 0 && end > start );
        bytes.replace ( start, end - start + 2, QByteArray ( end - start + 2, 0 ) );
        checkCard ( decode ( bytes, 48 ), QSize ( 48, 32 ), 0 );
        QFile raw ( cards + "/bayer.dng" );
        QVERIFY ( raw.open ( QIODevice::ReadOnly ) );
        auto b = raw.readAll ();
        QVERIFY ( decode ( b.left ( 900 ) ).isNull () );
        const int width = b.indexOf ( QByteArray::fromHex ( "0001040001000000c0000000" ) );
        QVERIFY ( width > 0 );
        b.replace ( width + 8, 4, QByteArray::fromHex ( "ffff0000" ) );
        QVERIFY ( decode ( b ).isNull () );
    }
#ifdef Q_OS_LINUX
    void qtFallbackAndLimits ()
    {
        Entry entry;
        entry.path = dir.filePath ( "实际为 PNG.dng" );
        QImage card ( 31, 17, QImage::Format_RGB32 );
        card.fill ( QColor ( 40, 90, 140 ) );
        QVERIFY ( card.save ( entry.path, "PNG" ) );
        auto decoded = readPhoto ( entry );
        QVERIFY2 ( decoded.error.isEmpty (), qPrintable ( decoded.error ) );
        QCOMPARE ( decoded.image.size (), card.size () );
        QCOMPARE ( decoded.image.pixelColor ( 9, 8 ), card.pixelColor ( 9, 8 ) );
        // A sparse file with a valid image prefix must hit the input limit.
        QFile tooLarge ( entry.path );
        QVERIFY ( tooLarge.open ( QIODevice::ReadWrite ) );
        QVERIFY ( tooLarge.resize ( ( 256LL << 20 ) + 1 ) );
        tooLarge.close ();
        auto rejected = readPhoto ( entry );
        QVERIFY ( rejected.image.isNull () );
        QVERIFY ( rejected.error.contains ( "256 MiB" ) );
    }
#endif
    void viewer ()
    {
        Window window ( dir.filePath ( "selftest.ini" ) );
        window.show ();
        window.open ( { cards + "/portrait.DNG" } );
        QTRY_VERIFY ( window.loaded () );
        checkCard ( window.surface ()->displayed (), QSize ( 192, 128 ), 90 );
        auto path = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        if ( !path.isEmpty () )
        {
            QDir ().mkpath ( path );
            QVERIFY ( window.grab ().save ( QDir ( path ).filePath ( "raw.png" ) ) );
        }
        window.close ();
    }
};
} // namespace view
QTEST_MAIN ( view::CameraRawTest )
#include "test_raw.moc"
