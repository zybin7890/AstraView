// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "window.h"

#include <cmath>
#include <QBuffer>
#include <QColorSpace>
#include <QDir>
#include <qfloat16.h>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

namespace view
{
namespace
{
// Original cards in raster order. Check the four quadrants far from edges
// to allow for the chroma filtering of independently encoded 4:2:0 tiles.
void check ( const QImage& img, QSize size, int order = 1234 )
{
    QCOMPARE ( img.size (), size );
    const QColor colors[] = { { 220, 36, 32 }, { 20, 208, 42 }, { 35, 54, 215 }, { 220, 194, 42 } };
    for ( int i = 3; i >= 0; --i, order /= 10 )
    {
        auto expected = colors[ order % 10 - 1 ];
        auto actual   = img.pixelColor ( img.width () * ( i % 2 ? 3 : 1 ) / 4, img.height () * ( i / 2 ? 3 : 1 ) / 4 );
        QVERIFY ( qAbs ( actual.red () - expected.red () ) <= 4 );
        QVERIFY ( qAbs ( actual.green () - expected.green () ) <= 4 );
        QVERIFY ( qAbs ( actual.blue () - expected.blue () ) <= 4 );
        QCOMPARE ( actual.alpha (), 255 );
    }
}
} // namespace

class HeifTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString       cards;
    void          pipeline ( const QString& path, bool archive )
    {
        auto c = scan ( { path } );
        QVERIFY2 ( c.error.isEmpty (), qPrintable ( c.error ) );
        QCOMPARE ( c.entries.size (), 5 );
        Conversion cfg;
        cfg.destination  = dir.filePath ( "out" );
        cfg.format       = "auto";
        cfg.preserveExif = true;
        cfg.manageColor  = false;
        for ( auto& entry : c.entries )
        {
            auto name = entry.label ();
            qInfo () << name << archive;
            QCOMPARE ( entry.inArchive (), archive );
            QVERIFY ( supported ( name ) );
            const bool  grid = name.contains ( "grid" ), portrait = name.contains ( "exif" );
            const int   order = grid || portrait ? 3142 : name.contains ( "mirror" ) ? 2143 : 1234;
            const QSize size  = grid ? QSize ( 120, 184 ) : portrait ? QSize ( 96, 160 ) : QSize ( 160, 96 );
            auto        photo = readPhoto ( entry, false );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            QCOMPARE ( photo.frames, 1 );
            QVERIFY ( !photo.animated );
            check ( photo.image, size, order );
            QVERIFY ( photo.meta.contains ( { "制造商", "AstraCard" } ) );
            QCOMPARE ( photo.exif.size (), 48 );
            if ( name.contains ( "ten" ) )
            {
                QCOMPARE ( photo.image.colorSpace (), QColorSpace ( QColorSpace::DisplayP3 ) );
                auto managed = readPhoto ( entry, true );
                QCOMPARE ( managed.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
                QCOMPARE ( managed.image, photo.image.convertedToColorSpace ( QColorSpace::SRgb ) );
            }
            if ( name.contains ( "single" ) )
                QVERIFY ( photo.image.colorSpace ().description ().contains ( "sRGB" ) );
            auto raw = readPhoto ( entry, false, 0, {}, false );
            check ( raw.image, grid ? QSize ( 184, 120 ) : QSize ( 160, 96 ) );
            auto thumb = readPhoto ( entry, false, 40 );
            check ( thumb.image, size.scaled ( 40, 40, Qt::KeepAspectRatio ), order );
            auto preview = previewOne ( entry, cfg );
            QVERIFY2 ( preview.error.isEmpty (), qPrintable ( preview.error ) );
            check ( preview.image, size, order );
            auto png = convertOne ( entry, cfg );
            QVERIFY2 ( png.error.isEmpty (), qPrintable ( png.error ) );
            QVERIFY ( png.path.endsWith ( ".png" ) );
            check ( QImage ( png.path ), size, order );
            QFile file ( png.path );
            QVERIFY ( file.open ( QIODevice::ReadOnly ) );
            auto encoded = file.readAll ();
            QVERIFY ( readExif ( encoded ).contains ( { "制造商", "AstraCard" } ) );
            const auto exif = exifPayload ( encoded );
            QCOMPARE ( exif.size (), 48 );
            QCOMPARE ( qFromLittleEndian<quint16> ( exif.constData () + 30 ), 1 );
        }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
        QImageReader::setAllocationLimit ( 512 );
        cards = dir.filePath ( "自制图" );
        QVERIFY ( QDir ().mkpath ( cards ) );
        QVERIFY ( QDir ().mkpath ( dir.filePath ( "out" ) ) );
        for ( auto file : { "grid.heic", "exif.heif", "mirror.hif", "single.heic", "ten.heif" } )
        {
            auto from = QFINDTESTDATA ( QString ( "heif/" ) + file );
            QVERIFY ( QFile::copy ( from, cards + "/" + file ) );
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
        auto     archive = dir.filePath ( "合成 [测试].cbz" );
        QProcess p;
        p.setWorkingDirectory ( cards );
        p.start ( codecPath (), { "a", "-tzip", archive, "*" } );
        QVERIFY ( p.waitForFinished ( 15000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        pipeline ( archive, true );
    }
    void contentAndErrors ()
    {
        QFile f ( cards + "/grid.heic" );
        QVERIFY ( f.open ( QIODevice::ReadOnly ) );
        auto    bytes = f.readAll ();
        QBuffer b ( &bytes );
        QVERIFY ( b.open ( QIODevice::ReadOnly ) );
        QImageReader r ( &b );
#ifdef Q_OS_LINUX
        // Match the viewer's explicit key. A KDE reader may otherwise claim
        // this stream and report the already-rotated output dimensions.
        r.setFormat ( "astra-heif" );
#endif
        r.setAutoTransform ( true );
        QVERIFY ( r.canRead () );
        QCOMPARE ( r.size (), QSize ( 184, 120 ) );
        QCOMPARE ( r.transformation (), QImageIOHandler::TransformationRotate90 );
        check ( r.read (), QSize ( 120, 184 ), 3142 );
        QVERIFY ( QImage::fromData ( bytes.left ( 32 ) ).isNull () );
        const auto mdat = bytes.indexOf ( "mdat" );
        QVERIFY ( mdat > 0 );
        QVERIFY ( QImage::fromData ( bytes.left ( mdat + 10 ) ).isNull () );
        auto broken = bytes;
        auto grid   = broken.lastIndexOf ( QByteArray::fromHex ( "0000010100b80078" ) );
        QVERIFY ( grid > 0 );
        broken.replace ( grid + 4, 4, QByteArray::fromHex ( "ffffffff" ) );
        QVERIFY ( QImage::fromData ( broken ).isNull () );
    }
    void phoneGrid ()
    {
        // 8 x 6 tiles of 512 x 512, cropped at the right and bottom.
        const auto   file = QFINDTESTDATA ( "heif/phone.heic" );
        QImageReader reader ( file );
#ifdef Q_OS_LINUX
        reader.setFormat ( "astra-heif" );
#endif
        reader.setAutoTransform ( true );
        QCOMPARE ( reader.size (), QSize ( 4032, 3024 ) );
        check ( reader.read (), QSize ( 3024, 4032 ), 3142 );
        QImageReader thumb ( file );
#ifdef Q_OS_LINUX
        thumb.setFormat ( "astra-heif" );
#endif
        thumb.setAutoTransform ( true );
        thumb.setScaledSize ( { 160, 120 } );
        check ( thumb.read (), QSize ( 120, 160 ), 3142 );
    }
    void embeddedThumbnail ()
    {
        QFile f ( cards + "/single.heic" );
        QVERIFY ( f.open ( QIODevice::ReadOnly ) );
        auto       bytes = f.readAll ();
        const auto mdat  = bytes.indexOf ( "mdat" );
        QVERIFY ( mdat > 0 );
        // In this card the first sample is the primary image. Corrupt its
        // NAL length but leave the independently encoded thumbnail intact.
        bytes.replace ( mdat + 4, 4, QByteArray::fromHex ( "ffffffff" ) );
        QVERIFY ( QImage::fromData ( bytes ).isNull () );
        QBuffer device ( &bytes );
        QVERIFY ( device.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &device );
#ifdef Q_OS_LINUX
        reader.setFormat ( "astra-heif" );
#endif
        reader.setScaledSize ( { 40, 24 } );
        check ( reader.read (), QSize ( 40, 24 ) );
    }
#ifdef ASTRA_VIEW_HEIF_GAIN
    void gainMap_data ()
    {
        QTest::addColumn<QString> ( "name" );
        QTest::addColumn<double> ( "headroom" );
        QTest::addColumn<bool> ( "p3" );
        QTest::newRow ( "MakerNote + Exif rotation" ) << QString ( "gain1.heic" ) << 8.0 << false;
        QTest::newRow ( "XMP + irot + Display P3" ) << QString ( "gain2.heic" ) << 4.532783 << true;
    }
    void gainMap ()
    {
        QFETCH ( QString, name );
        QFETCH ( double, headroom );
        QFETCH ( bool, p3 );
        const auto path = QFINDTESTDATA ( "heif/" + name );
        QVERIFY ( !path.isEmpty () );
        const Entry entry{ path };
        const auto  photo = readPhoto ( entry, true );
        const auto  raw   = readPhoto ( entry, false, 0, {}, false );
        QVERIFY2 ( photo.gain.valid (), qPrintable ( photo.error ) );
        QVERIFY ( raw.gain.valid () );
        QCOMPARE ( photo.gain.title (), "Apple HDR HEIC" );
        QCOMPARE ( photo.image, photo.gain.sdr );
        QVERIFY ( photo.gain.apple );
        // Both files also have unrelated primary XMP with headroom 99.1234.
        QVERIFY ( std::abs ( std::exp2 ( photo.gain.capacityMax ) - headroom ) < .00001 );
        QCOMPARE ( photo.gain.samples.format (), QImage::Format_Grayscale8 );
        QCOMPARE ( photo.gain.samples.size (), QSize ( 48, 80 ) );
        QCOMPARE ( photo.gain.base.size (), QSize ( 96, 160 ) );
        QCOMPARE ( raw.gain.samples.size (), QSize ( 80, 48 ) );
        QCOMPARE ( raw.gain.base.size (), QSize ( 160, 96 ) );
        const auto rotate = QTransform ().rotate ( 90 );
        QCOMPARE ( photo.gain.base, raw.gain.base.transformed ( rotate ) );
        QCOMPARE ( photo.gain.samples, raw.gain.samples.transformed ( rotate ) );
        constexpr int codes[] = { 0, 20, 21, 128, 255 };
        for ( int i = 0; i < 5; ++i )
            QCOMPARE ( raw.gain.samples.constScanLine ( 8 )[ i * 16 + 8 ], codes[ i ] );
        if ( p3 )
        {
            QCOMPARE ( photo.gain.base.colorSpace (), QColorSpace ( QColorSpace::DisplayP3 ) );
            QCOMPARE ( photo.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
            QCOMPARE ( photo.image, photo.gain.base.convertedToColorSpace ( QColorSpace::SRgb ) );
        }
        constexpr hdr::Mapping enabled{ 203, 0, true };
        const auto             frame = hdr::compose ( raw.gain, enabled, hdr::Output::ScRgb, nullptr, 80 );
        QCOMPARE ( frame.format (), QImage::Format_RGBA16FPx4 );
        QCOMPARE (
            hdr::compose ( photo.gain, enabled, hdr::Output::ScRgb, nullptr, 80 ),
            frame.transformed ( rotate )
        );
        if ( !p3 )
        {
            // Decode the actual SDR code; HEVC limited-range conversion rounds
            // differently between decoders. Check both sides of the Rec.709 knee.
            const double     code     = raw.image.pixelColor ( 16, 16 ).red () / 255.;
            const double     base     = std::pow ( ( code + .055 ) / 1.055, 2.4 );
            constexpr double factor[] = { 1, 1.12200436, 1.12772295, 2.83037055, 8 };
            const auto       row      = reinterpret_cast<const qfloat16*> ( frame.constScanLine ( 16 ) );
            for ( int i = 0; i < 5; ++i )
                QVERIFY ( std::abs ( float ( row[ ( i * 32 + 16 ) * 4 ] ) - base * factor[ i ] ) < .001 );
        }
        const auto thumb = readPhoto ( entry, true, 40 );
        QCOMPARE ( thumb.image.size (), QSize ( 24, 40 ) );
        QVERIFY ( !thumb.gain.valid () );
        Conversion cfg;
        cfg.destination      = dir.filePath ( "out" );
        cfg.format           = "png";
        cfg.manageColor      = true;
        const auto converted = convertOne ( entry, cfg );
        QVERIFY2 ( converted.error.isEmpty (), qPrintable ( converted.error ) );
        QCOMPARE (
            QImage ( converted.path ).convertToFormat ( QImage::Format_RGB32 ),
            photo.image.convertToFormat ( QImage::Format_RGB32 )
        );
    }
    void gainArchive ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        const auto file = QFINDTESTDATA ( "heif/gain2.heic" );
        const auto path = dir.filePath ( "高光 [测试].cbz" );
        QProcess   p;
        p.setWorkingDirectory ( QFileInfo ( file ).absolutePath () );
        p.start ( codecPath (), { "a", "-tzip", path, "gain2.heic" } );
        QVERIFY ( p.waitForFinished ( 15000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        const auto archive = scan ( { path } );
        QCOMPARE ( archive.entries.size (), 1 );
        const auto member = readPhoto ( archive.entries.first () );
        const auto disk   = readPhoto ( Entry{ file } );
        QVERIFY ( member.gain.valid () );
        QCOMPARE ( member.gain.samples, disk.gain.samples );
        QCOMPARE ( hdr::compose ( member.gain, { 203, 0, true } ), hdr::compose ( disk.gain, { 203, 0, true } ) );
    }
    void rejectedGain ()
    {
        for ( const auto& name : { "gain1.heic", "gain2.heic" } )
        {
            QFile f ( QFINDTESTDATA ( QString ( "heif/" ) + name ) );
            QVERIFY ( f.open ( QIODevice::ReadOnly ) );
            const auto good = f.readAll ();
            const auto base = readPhoto ( Entry{ f.fileName () } ).image;
            QVERIFY ( !base.isNull () );
            for (
                const auto& key :
                { QByteArray ( "aux:hdrgainmap" ),
                    QByteArray ( "HDRGainMapVersion" ),
                    QByteArray ( good.contains ( "Apple iOS" ) ? "Apple iOS" : "4.532783" ) }
            )
            {
                auto bytes = good;
                auto pos   = bytes.lastIndexOf ( key );
                QVERIFY ( pos > 0 );
                bytes[ pos ] = 'X';
                QFile target ( dir.filePath ( "bad.heic" ) );
                QVERIFY ( target.open ( QIODevice::WriteOnly ) );
                QCOMPARE ( target.write ( bytes ), bytes.size () );
                target.close ();
                const auto bad = readPhoto ( Entry{ target.fileName () } );
                QVERIFY ( !bad.gain.valid () );
                QCOMPARE ( bad.image, base );
            }
        }
    }
#endif
    void viewer ()
    {
        Window window ( dir.filePath ( "selftest.ini" ) );
        window.show ();
        window.open ( { cards + "/grid.heic" } );
        QTRY_VERIFY ( window.loaded () );
        check ( window.surface ()->displayed (), QSize ( 120, 184 ), 3142 );
        auto path = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        if ( !path.isEmpty () )
        {
            QDir ().mkpath ( path );
            QVERIFY ( window.grab ().save ( QDir ( path ).filePath ( "heif.png" ) ) );
        }
        window.close ();
    }
};
} // namespace view
QTEST_MAIN ( view::HeifTest )
#include "test_heif.moc"
