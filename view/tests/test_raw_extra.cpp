// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "converter.h"
#include "design.h"
#include "window.h"

#include <cstring>
#include <QAction>
#include <QBuffer>
#include <QColorSpace>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageIOPlugin>
#include <QImageReader>
#include <QLineEdit>
#include <QPluginLoader>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <span>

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
    // All cards represent the same six linear colors. The original Bayer
    // cards also encode camera gains of 2 and 1.5 for red and blue.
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

class RawExtraTest final : public QObject
{
    Q_OBJECT
    struct Sample
    {
        const char* name;
        QSize       size;
        const char* sha256;
    };
    QTemporaryDir dir;
    QString       cards;
    // Optional additional fixtures are external. Never fetch files in tests.
    Photo readBytes ( const QByteArray& data )
    {
        QFile file ( dir.filePath ( "bytes.dng" ) );
        if ( !file.open ( QIODevice::WriteOnly ) || file.write ( data ) != data.size () )
            qFatal ( "Cannot write test file" );
        file.close ();
        return readPhoto ( { file.fileName () } );
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
        QImageReader::setAllocationLimit ( 512 );
        cards = qEnvironmentVariable ( "ASTRA_RAW_TEST_GENERATED" );
        QVERIFY ( QDir ().mkpath ( dir.filePath ( "out" ) ) );
    }

    // Exercise the original-value batch mode even on a clean checkout.
    void originalFloat ()
    {
        const quint32 bits[] =
            { 0, 0x80000000, 0x3f800000, 0xc0000000, 0x45800000, 0x3eaaaaab, 0x7f800000, 0xff800000, 0x7fc00007, 1 };
        for ( int channels : { 1, 3 } )
        {
            Photo raw;
            raw.floatChannels  = channels;
            raw.rawOrientation = 6;
            raw.image          = QImage ( 10, 4, QImage::Format_RGBX32FPx4 );
            for ( int y = 0; y < 4; ++y )
                for ( int x = 0; x < 10; ++x )
                {
                    auto* dst = raw.image.scanLine ( y ) + 16 * x;
                    for ( int k = 0; k < 3; ++k )
                        std::memcpy ( dst + k * 4, &bits[ ( x + y + k % channels ) % 10 ], 4 );
                    const float alpha = 1;
                    std::memcpy ( dst + 12, &alpha, 4 );
                }
            QFile src ( dir.filePath ( QString ( "raw%1.tiff" ).arg ( channels ) ) );
            QVERIFY ( src.open ( QIODevice::WriteOnly ) );
            QVERIFY ( writeFloatTiff ( src, raw ).isEmpty () );
            src.close ();
            const Entry e{ src.fileName () };
            QCOMPARE ( readPhoto ( e ).image.size (), QSize ( 4, 10 ) );
            Conversion options;
            options.format         = "tiff32f";
            options.destination    = dir.filePath ( "out" );
            options.rotate         = 1;
            options.effects.mirror = true;
            options.resize         = Resize::Stretch;
            options.size           = { 22, 17 };
            const auto result      = convertOne ( e, options );
            QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
            const auto back = readFloatOriginal ( { result.path } );
            QCOMPARE ( back.floatChannels, channels );
            QCOMPARE ( back.rawOrientation, 6 );
            QCOMPARE ( back.image.size (), raw.image.size () );
            QCOMPARE ( back.image.format (), raw.image.format () );
            QVERIFY ( !std::memcmp ( back.image.constBits (), raw.image.constBits (), raw.image.sizeInBytes () ) );
            QVERIFY ( src.open ( QIODevice::ReadWrite ) );
            QVERIFY ( src.resize ( src.size () - 1 ) );
            src.close ();
            QVERIFY ( !convertOne ( e, options ).error.isEmpty () );
        }
    }
    // Opt-in offline integration tests. The CC0 camera files are not
    // distributed. Use the corresponding numeric IDs from raw.pixls.us and
    // place them in the respective folders with the exact filenames below.
    void cameraSamples ()
    {
        const auto folder = qEnvironmentVariable ( "ASTRA_RAW_TEST_CARDS" );
        if ( folder.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_CARDS to test the public camera files" );
        QVERIFY ( !codecPath ().isEmpty () );
        const Sample samples[] = {
            { "1346.CR2", { 4386, 2920 }, "b30089172973388d03e192a14a63f750e22914dfc01db5713b6b3bce3c9baeee" },
            { "4543.CR3", { 6742, 4498 }, "1b3efe0664a28a0decb53e225cbfecdbc0dd27d85abdc4683fc2a4add5129b4d" },
            { "2238.NEF", { 4948, 3280 }, "c5ca0333a7cda8a2fc33fb2157d18dfa89f1844548dc49c2fd2e67f502f72e25" },
            { "967.ARW", { 6024, 4024 }, "891b098c6cad16f01af4cbbe229d89652008b0108ad343079a4fc688b320fa14" },
            { "865.RAF", { 6032, 4028 }, "f756ad5be551a8b3e1b503a8a6f7e8e637fba519c0b0f8c79dd58e94b0287602" }
        };
        checkCameras ( folder, samples );
    }
    void cameraVariants ()
    {
        const auto folder = qEnvironmentVariable ( "ASTRA_RAW_TEST_VARIANTS" );
        if ( folder.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_VARIANTS for additional camera files" );
        QVERIFY ( !codecPath ().isEmpty () );
        const Sample variants[] = {
            { "785.CR2", { 4104, 2736 }, "cc72b582b2907cccbeead1ea6f5a59233a9f387b4eb9cca5bd37afbfbe0c9124" },
            { "786.CR2", { 2736, 1824 }, "dd166060ef873a2356f9a41a991b875d09229692cf219073e65dc906e42e042f" },
            { "4660.CR3", { 5496, 3670 }, "4775df76433b1e5844bc7a42b95d93efc8438c0a4cd9681e120e23fe3e3007e8" },
            { "4662.CR3", { 5496, 3670 }, "81fab349ae9080fd0172583b7fd5ea36806e95ffa434909d2ccc6527dde34ee6" },
            { "898.NEF", { 6032, 4032 }, "f90deb2819863f5a6ca9913c255fdd83a94963f4284eb88df9d389da7a6c7665" },
            { "968.ARW", { 6024, 4024 }, "c9a827adf0cd6fd14e47b1d6400c87ecc3e558642831e1ba34e310426ce01fd8" },
            { "1028.ARW", { 5472, 3656 }, "a919c8535eed68577f1745fb9674ccf333962628ccdec6d48a6f635208467f6c" },
            { "864.RAF", { 6032, 4032 }, "aaa648429eeee8e1bea05fccfeeb2ea54ee7052e23db0ee02f049e5b23cecaef" }
        };
        checkCameras ( folder, variants );
    }
    // Only the checksums and filenames of the opt-in CC0 fixtures are shipped.
    void adobeDng ()
    {
        const auto folder = qEnvironmentVariable ( "ASTRA_RAW_TEST_ADOBE" );
        if ( folder.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_ADOBE for Adobe DNG compatibility checks" );
        const Sample files[] = {
            { "1023.DNG", { 5760, 3840 }, "159326856c29073e845c3c5a9ecf98c6474f43ca15798a88ad5e2baecd0664b7" },
            { "7023.DNG", { 5496, 3670 }, "090e01f9a7a860b2f2f0ead770b8a9ba3b17ea98dc1997835c6bda2fc0a2ae54" },
            { "dng_jpegxl_lossless_16bit_linear_tiles.dng",
                { 8214, 5478 },
                "60111b11ec589deb8771538d9b9729c47ed1e8df63ee854475af609a1b9de796" },
            { "dng_jpegxl_lossless_16bit_mosaic_tiles.dng",
                { 8214, 5478 },
                "c1716178aa6fc4b4d2715dec8d6da95e27a0409f74f4c6de1b2da39a5a7ccc8b" },
            { "dng_jpegxl_lossy_16bit_linear_tiles.dng",
                { 8192, 5464 },
                "21adc5c88d0dd723dc9ca76173b3f1b1515c2aff9abbbb657fc7dfb494c1507d" },
            { "dng_jpegxl_lossy_16bit_mosaic_tiles.dng",
                { 8213, 5477 },
                "c732845369dc775a8ff67f1a8f24236e0038329ac96ecc4831f550d025cecdbd" },
            { "HDR_DNG17_FLOAT16_JXL_TILES_1.dng",
                { 6000, 4000 },
                "970eba58e04fb392f5675c5a7d9d6a644c26e76037dac4bd4b53fa80a83d5d60" },
            { "HDR_DNG17_FLOAT16_JXL_TILES_2.dng",
                { 6000, 4000 },
                "9d17b1febd3627b52bbea1363c0c50b5eb6d76c1f9a6e3f5d4b797d0f799c1a0" }
        };
        checkCameras ( folder, files );
        // Damage the enhanced layer only. A main-image fallback must no
        // longer report the enhanced layer as decoded.
        QFile input ( QDir ( folder ).filePath ( "7023.DNG" ) );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        auto bytes = input.readAll ();
        QCOMPARE ( bytes.mid ( 24469600, 2 ), QByteArray::fromHex ( "ff0a" ) );
        bytes.replace ( 24469600, 2, "XX" );
        QFile temp ( dir.filePath ( "fallback.dng" ) );
        QVERIFY ( temp.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( temp.write ( bytes ), bytes.size () );
        temp.close ();
        const auto fallback = readPhoto ( { temp.fileName () } );
        QVERIFY2 ( fallback.error.isEmpty (), qPrintable ( fallback.error ) );
        QCOMPARE ( fallback.image.size (), QSize ( 5496, 3670 ) );
        QVERIFY ( !fallback.meta.contains ( { "DNG 图层", "JPEG XL 增强图" } ) );
    }

private:
    void checkCameras ( const QString& folder, std::span<const Sample> samples )
    {
        Conversion cfg;
        cfg.destination = dir.filePath ( "out" );
        cfg.resize      = Resize::Inside;
        cfg.size        = { 640, 640 };
        QImage reference;
        for ( const auto& sample : samples )
        {
            const QString name = sample.name;
            QFile         source ( QDir ( folder ).filePath ( name ) );
            QVERIFY2 ( source.open ( QIODevice::ReadOnly ), qPrintable ( name ) );
            QCryptographicHash verify ( QCryptographicHash::Sha256 );
            QVERIFY ( verify.addData ( &source ) );
            QCOMPARE ( verify.result ().toHex (), QByteArray ( sample.sha256 ) );
            source.close ();
            const Entry disk{ source.fileName (), {}, source.size () };
            const auto  cbz = dir.filePath ( name + ".cbz" );
            QProcess    zip;
            zip.setWorkingDirectory ( folder );
            zip.start ( codecPath (), { "a", "-tzip", "-mx=0", cbz, name } );
            QVERIFY ( zip.waitForFinished ( 15000 ) );
            QCOMPARE ( zip.exitCode (), 0 );
            const auto collection = scan ( { cbz } );
            QVERIFY2 ( collection.error.isEmpty (), qPrintable ( collection.error ) );
            QCOMPARE ( collection.entries.size (), 1 );
            const auto& member = collection.entries.front ();
            QVERIFY ( member.inArchive () );
            QCOMPARE ( member.label (), name );
            QByteArray pixels;
            QImage     thumbnail;
            for ( const auto& entry : { disk, member } )
            {
                const auto photo = readPhoto ( entry );
                QVERIFY2 ( photo.error.isEmpty (), qPrintable ( name + " " + photo.error ) );
                const auto& im = photo.image;
                QCOMPARE ( photo.format, QFileInfo ( name ).suffix ().toUpper () );
                if ( name == "7023.DNG" )
                    QVERIFY ( photo.meta.contains ( { "DNG 图层", "JPEG XL 增强图" } ) );
                if ( name.startsWith ( "HDR_" ) )
                    QCOMPARE ( photo.floatChannels, 3 );
                QCOMPARE ( im.size (), sample.size );
                QCOMPARE ( im.depth (), 64 );
                QCOMPARE ( im.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
                const auto digest = QCryptographicHash::hash (
                    QByteArrayView ( reinterpret_cast<const char*> ( im.constBits () ), im.sizeInBytes () ),
                    QCryptographicHash::Sha256
                )
                                        .toHex ();
                const int  side  = name.endsWith ( ".dng" ) ? 200 : 320;
                const auto small = readPhoto ( entry, true, side );
                QVERIFY2 ( small.error.isEmpty (), qPrintable ( small.error ) );
                QCOMPARE ( small.image.size (), sample.size.scaled ( side, side, Qt::KeepAspectRatio ) );
                if ( entry.inArchive () )
                {
                    QCOMPARE ( digest, pixels );
                    QCOMPARE ( small.image, thumbnail );
                }
                else
                {
                    pixels    = digest;
                    thumbnail = small.image;
                }
                qInfo () << name << ( entry.inArchive () ? "CBZ" : "disk" ) << im.size () << im.depth () << digest
                         << "thumb" << small.image.size ();
            }
            const auto result = convertOne ( member, cfg );
            QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
            const QImage png ( result.path );
            QCOMPARE ( png.width (), 640 );
            QCOMPARE ( png.height (), qRound ( 640. * sample.size.height () / sample.size.width () ) );
            if ( name.startsWith ( "dng_jpegxl_" ) )
            {
                // Same scene, different encodings and slightly different
                // active areas. Catch unshuffled mosaics and pink highlights.
                const auto scene = png.scaled ( 48, 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
                if ( reference.isNull () )
                    reference = scene;
                double error = 0;
                for ( int y = 0; y < 32; ++y )
                    for ( int x = 0; x < 48; ++x )
                    {
                        const auto u = reference.pixel ( x, y ), v = scene.pixel ( x, y );
                        error += qAbs ( qRed ( u ) - qRed ( v ) ) + qAbs ( qGreen ( u ) - qGreen ( v ) )
                               + qAbs ( qBlue ( u ) - qBlue ( v ) );
                    }
                error /= 48 * 32 * 3;
                qInfo () << name << "RGB mean absolute difference" << error;
                QVERIFY ( error < 5 );
            }
            if ( name.startsWith ( "HDR_" ) )
            {
                Conversion fp;
                fp.destination      = cfg.destination;
                fp.format           = "tiff32f";
                const auto exported = convertOne ( member, fp );
                QVERIFY2 ( exported.error.isEmpty (), qPrintable ( exported.error ) );
                const auto original  = readFloatOriginal ( disk );
                const auto roundtrip = readFloatOriginal ( { exported.path } );
                QCOMPARE ( original.floatChannels, 3 );
                QCOMPARE ( original.image.size (), sample.size );
                QCOMPARE ( roundtrip.floatChannels, 3 );
                QCOMPARE ( roundtrip.rawOrientation, original.rawOrientation );
                QCOMPARE ( roundtrip.image.sizeInBytes (), original.image.sizeInBytes () );
                QVERIFY ( !std::memcmp (
                    roundtrip.image.constBits (),
                    original.image.constBits (),
                    original.image.sizeInBytes ()
                ) );
                qInfo () << name << "exact FP32 samples" << sample.size.width () * sample.size.height () * 3;
            }
            // The camera JPEG and RAW processor use different tone curves.
            // Check scene alignment and contrast rather than matching RGB.
            const auto a = thumbnail.scaled ( 24, 16, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
            const auto b = png.scaled ( a.size (), Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
            double     x = 0, y = 0, xx = 0, yy = 0, xy = 0;
            for ( int row = 0; row < a.height (); ++row )
                for ( int col = 0; col < a.width (); ++col )
                {
                    const double u = qGray ( a.pixel ( col, row ) ), v = qGray ( b.pixel ( col, row ) );
                    x += u;
                    y += v;
                    xx += u * u;
                    yy += v * v;
                    xy += u * v;
                }
            const int n = a.width () * a.height ();
            QVERIFY ( xx - x * x / n > n * 4 && yy - y * y / n > n * 4 );
            const auto correlation = ( xy - x * y / n ) / qSqrt ( ( xx - x * x / n ) * ( yy - y * y / n ) );
            qInfo () << name << "PNG" << png.size () << "thumbnail/export correlation" << correlation;
            QVERIFY ( correlation > 0.7 );
        }
    }
private slots:
    void jpegXlAndFloat ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        const auto folder = dir.filePath ( "hdr" );
        QVERIFY ( QDir ().mkpath ( folder ) );
        const auto shots = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        for (
            auto name :
            { "lossy.dng",
                "xl8.dng",
                "xl12.dng",
                "xlSub.dng",
                "xl16.dng",
                "xl16lossy.dng",
                "xl12lossy.dng",
                "xl16float.dng",
                "xlfplossy.dng",
                "xl16hdr.dng",
                "xlhdrCfa.dng",
                "zip32hdr.dng",
                "float16.dng",
                "float24.dng",
                "float32.dng",
                "float32rgb.dng" }
        )
        {
            const auto src = QDir ( cards ).filePath ( name );
            QVERIFY ( QFile::copy ( src, folder + "/" + name ) );
        }
        auto files = scan ( { folder } );
        QCOMPARE ( files.entries.size (), 16 );
        QList<Entry> inputs = files.entries;
        if ( !codecPath ().isEmpty () )
        {
            QProcess zip;
            zip.setWorkingDirectory ( folder );
            const auto cbz = dir.filePath ( "samples.cbz" );
            zip.start ( codecPath (), { "a", "-tzip", cbz, "*" } );
            QVERIFY ( zip.waitForFinished ( 15000 ) );
            QCOMPARE ( zip.exitCode (), 0 );
            auto archive = scan ( { cbz } );
            QCOMPARE ( archive.entries.size (), 16 );
            inputs += archive.entries;
        }
        for ( const auto& e : inputs )
        {
            const auto name     = e.label ();
            const bool hdr      = name.contains ( "hdr" );
            const bool floating = hdr || name.contains ( "float" ) || name == "xlfplossy.dng";
            const bool mono     = name == "xlhdrCfa.dng" || name == "float24.dng" || name == "float32.dng";
            const int  angle    = name == "xl16hdr.dng" || name == "xl16float.dng" || name == "float16.dng" ? 90
                                : name == "xl16.dng" || name == "zip32hdr.dng" || name == "float32.dng"     ? -90
                                                                                                            : 0;
            const auto display  = readPhoto ( e );
            qInfo () << name << ( e.inArchive () ? "CBZ" : "disk" ) << display.image.size () << display.floatChannels;
            QVERIFY2 ( display.error.isEmpty (), qPrintable ( display.error ) );
            QCOMPARE ( display.floatChannels, floating ? ( mono ? 1 : 3 ) : 0 );
            QCOMPARE ( display.image.depth (), 64 );
            QCOMPARE ( display.image.size (), angle ? QSize ( 128, 192 ) : QSize ( 192, 128 ) );
            const auto reduced = readPhoto ( e, true, 48 );
            QCOMPARE ( reduced.image.size (), angle ? QSize ( 32, 48 ) : QSize ( 48, 32 ) );
            if ( !hdr )
            {
                checkCard ( display.image, { 192, 128 }, angle );
                checkCard ( reduced.image, { 48, 32 }, angle );
            }
            Conversion cfg;
            cfg.destination = dir.filePath ( "out" );
            auto png        = convertOne ( e, cfg );
            QVERIFY2 ( png.error.isEmpty (), qPrintable ( png.error ) );
            QCOMPARE ( QImage ( png.path ).size (), display.image.size () );
            const auto path = dir.filePath ( name + ".tif" );
            if ( !floating )
            {
                QVERIFY ( !saveFloatTiff ( e, path ).isEmpty () );
                QVERIFY ( !QFile::exists ( path ) );
                continue;
            }
            const auto raw = readFloatOriginal ( e );
            QVERIFY2 ( raw.error.isEmpty (), qPrintable ( raw.error ) );
            QCOMPARE ( raw.image.format (), QImage::Format_RGBX32FPx4 );
            QCOMPARE ( raw.image.size (), QSize ( 192, 128 ) );
            QCOMPARE ( raw.rawOrientation, angle == 90 ? 6 : angle == -90 ? 8 : 1 );
            if ( hdr )
            {
                auto pixel = [ & ] ( int x, int y, int channel )
                {
                    return reinterpret_cast<const float*> ( raw.image.constScanLine ( y ) )[ 4 * x + channel ];
                };
                QCOMPARE ( pixel ( 0, 0, 0 ), -.25f );
                QCOMPARE ( pixel ( 1, 0, 1 ), 2.5f );
                QCOMPARE ( pixel ( 1, 1, 2 ), 5.75f );
                QCOMPARE ( pixel ( 1, 9, 2 ), -.5f );
            }
            auto error = saveFloatTiff ( e, path );
            QVERIFY2 ( error.isEmpty (), qPrintable ( error ) );
            QFile tiff ( path );
            QVERIFY ( tiff.open ( QIODevice::ReadOnly ) );
            const auto b = tiff.readAll ();
            QVERIFY ( b.startsWith ( QByteArray ( "II*\0", 4 ) ) );
            auto tag = [ & ] ( int key ) -> quint32
            {
                for ( int i = 10; i + 12 <= b.size () && i < 10 + 13 * 12; i += 12 )
                    if ( qFromLittleEndian<quint16> ( b.constData () + i ) == key )
                        return qFromLittleEndian<quint32> ( b.constData () + i + 8 );
                return 0;
            };
            QCOMPARE ( tag ( 274 ), raw.rawOrientation );
            QCOMPARE ( tag ( 277 ), raw.floatChannels );
            const auto offset = tag ( 273 );
            QCOMPARE ( b.size () - offset, 192 * 128 * raw.floatChannels * 4 );
            for ( int y = 0; y < 128; ++y )
                for ( int x = 0; x < 192; ++x )
                {
                    const auto* in  = raw.image.constScanLine ( y ) + x * 16;
                    const auto* out = b.constData () + offset + ( y * 192 + x ) * raw.floatChannels * 4;
                    QVERIFY ( !std::memcmp ( in, out, raw.floatChannels * 4 ) );
                }
            const Entry tiffEntry{ path };
            const auto  back = readFloatOriginal ( tiffEntry );
            QVERIFY2 ( back.error.isEmpty (), qPrintable ( back.error ) );
            QCOMPARE ( back.floatChannels, raw.floatChannels );
            QCOMPARE ( back.rawOrientation, raw.rawOrientation );
            QCOMPARE ( back.image.size (), raw.image.size () );
            QCOMPARE ( back.image.format (), raw.image.format () );
            QVERIFY ( !std::memcmp ( back.image.constBits (), raw.image.constBits (), raw.image.sizeInBytes () ) );
            const auto shown = readPhoto ( tiffEntry );
            QCOMPARE ( shown.format, QString ( "TIFF" ) );
            QCOMPARE ( shown.image.size (), display.image.size () );
            QCOMPARE ( readPhoto ( tiffEntry, true, 48 ).image.size (), reduced.image.size () );
            QCOMPARE ( readPhoto ( tiffEntry, true, 0, {}, false ).image.size (), raw.image.size () );
            cfg.format         = "tiff32f";
            cfg.effects.flip   = true;
            cfg.rotate         = 1;
            cfg.resize         = Resize::Stretch;
            cfg.size           = { 12, 8 };
            const auto preview = previewOne ( tiffEntry, cfg );
            QCOMPARE ( preview.image.size (), raw.image.size () );
            QVERIFY ( preview.filename.endsWith ( ".tif" ) );
            const auto batch = convertOne ( e, cfg );
            QVERIFY2 ( batch.error.isEmpty (), qPrintable ( batch.error ) );
            const auto again = convertOne ( { batch.path }, cfg );
            QVERIFY2 ( again.error.isEmpty (), qPrintable ( again.error ) );
            QVERIFY ( again.path != batch.path );
            for ( const auto& file : { batch.path, again.path } )
            {
                QFile reread ( file );
                QVERIFY ( reread.open ( QIODevice::ReadOnly ) );
                QVERIFY ( reread.readAll () == b );
            }
            qInfo () << name << "FP32 exact samples" << 192 * 128 * raw.floatChannels << "two batch passes";
            if ( !shots.isEmpty () && !e.inArchive () )
            {
                QVERIFY ( QDir ().mkpath ( shots ) );
                QFile copy ( QDir ( shots ).filePath ( name + ".tif" ) );
                QVERIFY ( copy.open ( QIODevice::WriteOnly ) );
                QCOMPARE ( copy.write ( b ), b.size () );
            }
        }
    }
    void floatTiffErrors ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        Conversion cfg;
        cfg.destination = dir.filePath ( "refuse" );
        cfg.format      = "tiff32f";
        QVERIFY ( QDir ().mkpath ( cfg.destination ) );
        QVERIFY ( !convertOne ( { cards + "/bayer.dng" }, cfg ).error.isEmpty () );
        auto cancelled = std::make_shared<std::atomic_bool> ( true );
        QVERIFY ( !convertOne ( { cards + "/float16.dng" }, cfg, cancelled ).error.isEmpty () );
        const auto name = dir.filePath ( "broken.tiff" );
        QVERIFY ( saveFloatTiff ( { cards + "/float16.dng" }, name ).isEmpty () );
        QFile broken ( name );
        QVERIFY ( broken.open ( QIODevice::ReadWrite ) );
        QVERIFY ( broken.resize ( broken.size () - 1 ) );
        broken.close ();
        QVERIFY ( !readPhoto ( { name } ).error.isEmpty () );
        QVERIFY ( !convertOne ( { name }, cfg ).error.isEmpty () );
        QImage image ( 80, 80, QImage::Format_RGB32 );
        image.fill ( Qt::green );
        QVERIFY ( image.save ( name, "PNG" ) ); // A rendered file with a misleading extension.
        QVERIFY ( !convertOne ( { name }, cfg ).error.isEmpty () );
        QVERIFY ( QDir ( cfg.destination ).entryList ( QDir::Files | QDir::Hidden ).isEmpty () );
    }

    void floatBatchDialog ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        const auto shots = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        const auto input = dir.filePath ( "batch-input" ), target = dir.filePath ( "batch-output" );
        QVERIFY ( QDir ().mkpath ( input ) );
        const auto rgb = QDir ( cards ).filePath ( "xl16hdr.dng" );
        QVERIFY ( QFile::copy ( rgb, input + "/rgb.dng" ) );
        QVERIFY ( saveFloatTiff ( { cards + "/float32.dng" }, input + "/mono.tiff" ).isEmpty () );
        auto entries = scan ( { input } ).entries;
        QCOMPARE ( entries.size (), 2 );
        if ( !codecPath ().isEmpty () )
        {
            QProcess zip;
            zip.setWorkingDirectory ( input );
            const auto archive = dir.filePath ( "float.cbz" );
            zip.start ( codecPath (), { "a", "-tzip", archive, "mono.tiff" } );
            QVERIFY ( zip.waitForFinished ( 15000 ) );
            QCOMPARE ( zip.exitCode (), 0 );
            auto files = scan ( { archive } );
            QCOMPARE ( files.entries.size (), 1 );
            QVERIFY ( files.entries.first ().inArchive () );
            entries.append ( files.entries.first () );
        }
        Effects effect;
        effect.flip = true;
        Converter dialog ( nullptr, entries, 0, effect, true );
        dialog.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &dialog ) );
        auto* fmt     = dialog.findChild<QComboBox*> ( "format" );
        auto* dest    = dialog.findChild<QLineEdit*> ( "destination" );
        auto* prefix  = dialog.findChild<QLineEdit*> ( "prefix" );
        auto* all     = dialog.findChild<QPushButton*> ( "all" );
        auto* start   = dialog.findChild<QPushButton*> ( "convertStart" );
        auto* quality = dialog.findChild<QSpinBox*> ( "quality" );
        QVERIFY ( fmt && dest && prefix && all && start && quality );
        dest->setText ( target );
        prefix->setText ( "raw-" );
        fmt->setCurrentIndex ( fmt->findData ( "tiff32f" ) );
        QVERIFY ( !quality->isEnabled () );
        QTest::mouseClick ( all, Qt::LeftButton );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY_WITH_TIMEOUT ( dialog.findChild<QPushButton*> ( "showOutput" )->isVisible (), 15000 );
        const auto results = scan ( { target } );
        QCOMPARE ( results.entries.size (), entries.size () );
        for ( const auto& result : results.entries )
        {
            const auto source = result.label ().contains ( "rgb" ) ? rgb : cards + "/float32.dng";
            const auto a = readFloatOriginal ( { source } ), b = readFloatOriginal ( result );
            QCOMPARE ( a.floatChannels, b.floatChannels );
            QVERIFY ( a.floatChannels > 0 );
            QCOMPARE ( a.rawOrientation, b.rawOrientation );
            QCOMPARE ( a.image.sizeInBytes (), b.image.sizeInBytes () );
            QVERIFY ( !std::memcmp ( a.image.constBits (), b.image.constBits (), a.image.sizeInBytes () ) );
            qInfo () << result.label () << "FP32 GUI batch exact";
        }
        if ( !shots.isEmpty () )
        {
            QDir ().mkpath ( shots );
            auto* list = dialog.findChild<QTreeWidget*> ();
            QVERIFY ( list );
            const auto rgbRows = list->findItems ( "rgb.dng", Qt::MatchExactly );
            QCOMPARE ( rgbRows.size (), 1 );
            list->setCurrentItem ( rgbRows.first () );
            auto* preview = dialog.findChild<QWidget*> ( "convertPreview" );
            QVERIFY ( preview );
            QTRY_VERIFY_WITH_TIMEOUT ( preview->accessibleDescription ().contains ( "raw-rgb.tif" ), 5000 );
            QVERIFY ( dialog.grab ().save ( QDir ( shots ).filePath ( "float-batch.png" ) ) );
        }
        fmt->setCurrentIndex ( fmt->findData ( "jpg" ) );
        QVERIFY ( quality->isEnabled () );
        dialog.close ();
    }

    void adobeLayoutCards ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        // Self-made six-patch charts encoded with the inverse cubic curve.
        // The CFA card also stores its four Bayer fields in separate quadrants.
        for ( auto name : { "xlFields.dng", "xlCurves.dng" } )
        {
            QFile input ( QDir ( cards ).filePath ( name ) );
            QVERIFY ( input.open ( QIODevice::ReadOnly ) );
            auto bytes = input.readAll ();
            checkCard ( readBytes ( bytes ).image, { 192, 128 }, 0 );
            const auto op = bytes.indexOf ( QByteArray::fromHex ( "00000008010300000000000000000044" ) );
            QVERIFY ( op >= 0 );
            auto invalid = bytes;
            qToBigEndian<quint32> ( 0xffffffffu, invalid.data () + op + 12 );
            QVERIFY ( readBytes ( invalid ).image.isNull () );
            if ( QString ( name ) == "xlFields.dng" )
            {
                const auto column = bytes.indexOf ( QByteArray::fromHex ( "43cd04000100000002000000" ) );
                QVERIFY ( column >= 0 );
                qToLittleEndian<quint32> ( 0, bytes.data () + column + 8 );
                QVERIFY ( readBytes ( bytes ).image.isNull () );
            }
        }
    }

    void damagedJxl ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        QFile f ( QDir ( cards ).filePath ( "xl16hdr.dng" ) );
        QVERIFY ( f.open ( QIODevice::ReadOnly ) );
        auto       data  = f.readAll ();
        const auto table = data.indexOf ( QByteArray::fromHex ( "4401040004000000" ) );
        QVERIFY ( table >= 0 && table + 12 <= data.size () );
        const auto off = qFromLittleEndian<quint32> ( data.constData () + table + 8 );
        QVERIFY ( off + 16LL <= data.size () );
        const auto block = qFromLittleEndian<quint32> ( data.constData () + off + 4 );
        QVERIFY ( block + 2LL <= data.size () );
        auto invalid = data;
        invalid.replace ( block, 2, "XX" );
        QVERIFY ( readBytes ( invalid ).image.isNull () );
        invalid = data;
        qToLittleEndian<quint32> ( 0xfffffff0, invalid.data () + off + 4 );
        QVERIFY ( readBytes ( invalid ).image.isNull () );
        QVERIFY ( readBytes ( data.chopped ( 8 ) ).image.isNull () );
    }
#ifdef Q_OS_WIN
    void lateSubIfd ()
    {
        // Probe the plugin directly so a fallback TIFF plugin cannot mask
        // a missed raw marker or an incorrect claim on a normal preview.
        QPluginLoader loader ( QCoreApplication::applicationDirPath () + "/../imageformats/AstraImageFormats.dll" );
        auto*         plugin = qobject_cast<QImageIOPlugin*> ( loader.instance () );
        QVERIFY2 ( plugin, qPrintable ( loader.errorString () ) );
        QByteArray tiff = QByteArray::fromHex (
            "49492a0008000000"
            "0100"
            "4a0104000200000020000000"
        );
        tiff.resize ( 100000, 0 );
        auto put = [ & ] ( int p, quint32 value )
        {
            qToLittleEndian ( value, tiff.data () + p );
        };
        put ( 32, 80 );
        put ( 36, 90000 );
        auto photometric = QByteArray::fromHex (
            "0100"
            "060103000100000002000000"
        );
        tiff.replace ( 80, photometric.size (), photometric );
        tiff.replace ( 90000, photometric.size (), photometric );
        auto accepts = [ & ]
        {
            QByteArray storage = "prefix" + tiff;
            QBuffer    input ( &storage );
            if ( !input.open ( QIODevice::ReadOnly ) || !input.seek ( 6 ) )
                return false;
            const auto flags = plugin->capabilities ( &input, "nef" );
            return input.pos () == 6 && flags.testFlag ( QImageIOPlugin::CanRead );
        };
        QVERIFY ( !accepts () ); // two ordinary RGB directories
        put ( 90010, 32803 );    // second directory now contains CFA samples
        QVERIFY ( accepts () );
        put ( 36, 0xffffffff );
        QVERIFY ( !accepts () );
        put ( 14, 1 );
        put ( 18, 90000 ); // single direct SubIFD offset, like ARW
        QVERIFY ( accepts () );
    }
#endif
    void damagedTiles ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        for ( auto name : { "lossy.dng", "float16.dng", "float24.dng", "float32.dng", "float32rgb.dng" } )
        {
            QFile f ( cards + "/" + name );
            QVERIFY ( f.open ( QIODevice::ReadOnly ) );
            auto b = f.readAll ();
            // Destroy the second of four tiles while leaving the first
            // one and all the metadata valid. No partial bitmap is valid.
            const auto tag = b.indexOf ( QByteArray::fromHex ( "4401040004000000" ) );
            QVERIFY ( tag > 0 && tag + 12 <= b.size () );
            const auto offsets = qFromLittleEndian<quint32> ( b.constData () + tag + 8 );
            QVERIFY ( offsets + 8LL <= b.size () );
            const auto second = qFromLittleEndian<quint32> ( b.constData () + offsets + 4 );
            QVERIFY ( second + 8LL <= b.size () );
            b.replace ( second, 8, QByteArray ( 8, 0 ) );
            QVERIFY2 ( readBytes ( b ).image.isNull (), name );
        }
    }
    void floatSaveDialog ()
    {
        if ( cards.isEmpty () )
            QSKIP ( "Set ASTRA_RAW_TEST_GENERATED to the synthetic card directory" );
        // Keep the file dialog local to the test process and the isolated folder.
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, dir.path () );
        QApplication::setAttribute ( Qt::AA_DontUseNativeDialogs );
        const auto source = dir.filePath ( "sample.dng" );
        QVERIFY ( QFile::copy ( QDir ( cards ).filePath ( "xl16hdr.dng" ), source ) );
        Window window ( dir.filePath ( "float-test.ini" ) );
        window.show ();
        window.open ( { source } );
        QTRY_VERIFY ( window.loaded () );
        auto action = window.findChild<QAction*> ( "saveAs" );
        QVERIFY ( action && action->isEnabled () );
        bool   selected = false;
        QTimer timer;
        timer.setInterval ( 80 );
        connect (
            &timer,
            &QTimer::timeout,
            [ & ]
            {
                auto* modal  = QApplication::activeModalWidget ();
                auto* dialog = qobject_cast<QFileDialog*> ( modal );
                if ( !dialog || selected )
                {
                    if ( modal )
                        modal->close ();
                    return;
                }
                const auto names = dialog->nameFilters ().filter ( "DNG" );
                if ( names.size () != 1 )
                {
                    dialog->reject ();
                    return;
                }
                dialog->selectNameFilter ( names.front () );
                dialog->setDirectory ( dir.path () );
                auto* edit = dialog->findChild<QLineEdit*> ( "fileNameEdit" );
                if ( !edit )
                {
                    dialog->reject ();
                    return;
                }
                edit->setText ( "sensor.tif" );
                selected          = dialog->selectedNameFilter () == names.front ();
                const auto folder = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
                if ( !folder.isEmpty () )
                {
                    QDir ().mkpath ( folder );
                    auto* combo = dialog->findChild<QComboBox*> ( "fileTypeCombo" );
                    if ( combo )
                        combo->grab ().save ( QDir ( folder ).filePath ( "raw-filter.png" ) );
                }
                QMetaObject::invokeMethod ( dialog, "accept", Qt::DirectConnection );
            }
        );
        timer.start ();
        action->trigger ();
        timer.stop ();
        window.close ();
        QVERIFY ( selected );
        const auto filename  = dir.filePath ( "sensor.tif" );
        const auto reference = dir.filePath ( "direct.tif" );
        QVERIFY ( saveFloatTiff ( { source }, reference ).isEmpty () );
        QFile actual ( filename ), expected ( reference );
        QVERIFY ( actual.open ( QIODevice::ReadOnly ) );
        QVERIFY ( expected.open ( QIODevice::ReadOnly ) );
        QCOMPARE ( actual.readAll (), expected.readAll () );
    }
};
} // namespace view
QTEST_MAIN ( view::RawExtraTest )
#include "test_raw_extra.moc"
