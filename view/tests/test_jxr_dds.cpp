// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "window.h"

#include <QApplication>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

namespace view
{
namespace
{
// Original red/blue test cards with an alpha step, encoded by WIC and Pillow.
void checkPattern ( const QImage& image, int w = 96 )
{
    QCOMPARE ( image.size (), QSize ( w, w * 2 / 3 ) );
    QCOMPARE ( image.pixelColor ( w / 4, w / 6 ), QColor ( 255, 0, 0 ) );
    QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 6 ), QColor ( 0, 0, 255 ) );
    QCOMPARE ( image.pixelColor ( w / 4, w / 2 ), QColor ( 255, 0, 0, 64 ) );
    QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 2 ), QColor ( 0, 0, 255, 64 ) );
}
void put ( QByteArray& data, int offset, quint32 value )
{
    qToLittleEndian ( value, data.data () + offset );
}
QByteArray dds ( int w, int h, QByteArray code, QByteArray payload )
{
    QByteArray data ( 128, 0 );
    data.replace ( 0, 4, "DDS " );
    put ( data, 4, 124 );
    put ( data, 8, 0x1007 );
    put ( data, 12, h );
    put ( data, 16, w );
    put ( data, 76, 32 );
    put ( data, 80, 4 );
    data.replace ( 84, 4, code );
    put ( data, 108, 0x1000 );
    return data + payload;
}
} // namespace

class TextureTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString       cards, archive;
    void          pipeline ( const QString& input )
    {
        auto collection = scan ( { input } );
        QVERIFY2 ( collection.error.isEmpty (), qPrintable ( collection.error ) );
        QCOMPARE ( collection.entries.size (), 5 );
        Conversion settings;
        settings.destination = dir.filePath ( "out" );
        settings.format      = "auto";
        for ( const auto& entry : collection.entries )
        {
            QVERIFY ( supported ( entry.label () ) );
            qInfo () << entry.label () << "archive" << entry.inArchive ();
            const auto photo = readPhoto ( entry );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            checkPattern ( photo.image );
            checkPattern ( readPhoto ( entry, true, 24 ).image, 24 );
            const auto preview = previewOne ( entry, settings );
            QVERIFY2 ( preview.error.isEmpty (), qPrintable ( preview.error ) );
            checkPattern ( preview.image );
            const auto result = convertOne ( entry, settings );
            QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
            QVERIFY ( result.path.endsWith ( ".png" ) );
            checkPattern ( QImage ( result.path ) );
        }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
        QImageReader::setAllocationLimit ( 512 );
        cards   = dir.filePath ( "合成样本" );
        archive = dir.filePath ( "图像 [1].cbz" );
        QVERIFY ( QDir ().mkpath ( cards ) );
        QVERIFY ( QDir ().mkpath ( dir.filePath ( "out" ) ) );
        auto jxr = QFINDTESTDATA ( "jxrdds/pattern.jxr" );
        QVERIFY ( QFile::copy ( jxr, cards + "/1 图.JxR" ) );
        QVERIFY ( QFile::copy ( jxr, cards + "/2.wdp" ) );
        QVERIFY ( QFile::copy ( jxr, cards + "/3.HDP" ) );
        QVERIFY ( QFile::copy ( QFINDTESTDATA ( "jxrdds/DXT5.dds" ), cards + "/4.dds" ) );
        QVERIFY ( QFile::copy ( QFINDTESTDATA ( "jxrdds/RGBA.dds" ), cards + "/5.DDS" ) );
    }
    void disk ()
    {
        pipeline ( cards );
    }
    void archiveAndBatch ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        QProcess p;
        p.setWorkingDirectory ( cards );
        p.start ( codecPath (), { "a", "-tzip", archive, "*" } );
        QVERIFY ( p.waitForFinished ( 15000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        pipeline ( archive );
    }
    void contentProbe ()
    {
        for ( auto name : QDir ( cards ).entryList ( QDir::Files ) )
        {
            QFile f ( cards + "/" + name );
            QVERIFY ( f.open ( QIODevice::ReadOnly ) );
            auto    bytes = f.readAll ();
            QBuffer buffer ( &bytes );
            QVERIFY ( buffer.open ( QIODevice::ReadOnly ) );
            QImageReader reader ( &buffer );
            QVERIFY ( reader.canRead () );
            QCOMPARE ( reader.size (), QSize ( 96, 64 ) );
            QCOMPARE ( reader.format (), bytes.startsWith ( "DDS " ) ? QByteArray ( "dds" ) : QByteArray ( "jxr" ) );
            checkPattern ( reader.read () );
            QVERIFY ( QImage::fromData ( bytes.left ( 32 ) ).isNull () );
        }
    }
    void blocks ()
    {
        auto pixel = [] ( QByteArray code, QByteArray hex )
        {
            return QImage::fromData ( dds ( 3, 2, code, QByteArray::fromHex ( hex ) ) );
        };
        auto bc1 = pixel ( "DXT1", "0000ffffe4000000" );
        QCOMPARE ( bc1.size (), QSize ( 3, 2 ) );
        QCOMPARE ( bc1.pixelColor ( 2, 0 ), QColor ( 127, 127, 127 ) );
        QCOMPARE ( pixel ( "DXT1", "0000ffffffffffff" ).pixelColor ( 0, 0 ).alpha (), 0 );
        QCOMPARE ( pixel ( "DXT3", "444444444444444400f8ffff00000000" ).pixelColor ( 0, 0 ), QColor ( 255, 0, 0, 68 ) );
        QCOMPARE (
            pixel ( "DXT5", "ff00 020000000000 1f00000000000000" ).pixelColor ( 0, 0 ),
            QColor ( 0, 0, 255, 218 )
        );
        QCOMPARE ( pixel ( "ATI1", "55ff000000000000" ).pixelColor ( 0, 0 ), QColor ( 85, 85, 85 ) );
        QCOMPARE ( pixel ( "ATI2", "55ff000000000000 33ff000000000000" ).pixelColor ( 0, 0 ), QColor ( 85, 51, 0 ) );
        auto dx = dds ( 1, 1, "DX10", QByteArray ( 20, 0 ) + QByteArray::fromHex ( "11223344" ) );
        put ( dx, 128, 28 );
        put ( dx, 132, 3 );
        put ( dx, 140, 1 );
        QCOMPARE ( QImage::fromData ( dx ).pixelColor ( 0, 0 ), QColor ( 17, 34, 51, 68 ) );
        put ( dx, 144, 3 );
        QCOMPARE ( QImage::fromData ( dx ).pixelColor ( 0, 0 ).alpha (), 255 );
        put ( dx, 128, 0xffffffff );
        QVERIFY ( QImage::fromData ( dx ).isNull () );
    }
    void bc7Modes ()
    {
        // 64 original blocks per mode, including every two- and three-subset
        // partition. Expected pixels decoded independently using Pillow.
        QImage img ( QFINDTESTDATA ( "jxrdds/BC7.dds" ) );
        QCOMPARE ( img.size (), QSize ( 128, 64 ) );
        const auto           raw = img.convertToFormat ( QImage::Format_RGBA8888 );
        const QByteArrayView pixels ( reinterpret_cast<const char*> ( raw.constBits () ), raw.sizeInBytes () );
        QCOMPARE (
            QCryptographicHash::hash ( pixels, QCryptographicHash::Sha256 ).toHex (),
            QByteArray ( "8e77d6a4485e1e5e1ec866e52b581008a9b20906636cebf88ab5dad7c377ce83" )
        );
    }
    void pitchAndErrors ()
    {
        auto rgb = dds ( 1, 2, "    ", QByteArray::fromHex ( "00f80000 1f000000" ) );
        put ( rgb, 8, 0x100f );
        put ( rgb, 20, 4 );
        put ( rgb, 80, 0x40 );
        put ( rgb, 88, 16 );
        put ( rgb, 92, 0xf800 );
        put ( rgb, 96, 0x7e0 );
        put ( rgb, 100, 0x1f );
        QCOMPARE ( QImage::fromData ( rgb ).pixelColor ( 0, 0 ), QColor ( Qt::red ) );
        QCOMPARE ( QImage::fromData ( rgb ).pixelColor ( 0, 1 ), QColor ( Qt::blue ) );
        put ( rgb, 96, 0xffff );
        QVERIFY ( QImage::fromData ( rgb ).isNull () );
        put ( rgb, 96, 0x7e0 );
        put ( rgb, 20, 0xffffffff );
        QVERIFY ( QImage::fromData ( rgb ).isNull () );
        QVERIFY ( QImage::fromData ( dds ( 5, 5, "DXT5", QByteArray ( 63, 0 ) ) ).isNull () );
        QVERIFY ( QImage::fromData ( dds ( 65535, 65535, "DXT1", QByteArray ( 8, 0 ) ) ).isNull () );
        QVERIFY ( QImage::fromData ( dds ( 1, 1, "DX10", QByteArray ( 19, 0 ) ) ).isNull () );
    }
    void viewer ()
    {
        Window window ( dir.filePath ( "selftest.ini" ) );
        window.show ();
        window.open ( { cards + "/1 图.JxR" } );
        QTRY_VERIFY ( window.loaded () );
        checkPattern ( window.surface ()->displayed () );
        window.navigate ( 3 );
        QTRY_VERIFY ( window.loaded () );
        QVERIFY ( window.fileLabel ().endsWith ( ".dds" ) );
        checkPattern ( window.surface ()->displayed () );
        auto path = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        if ( !path.isEmpty () )
        {
            QDir ().mkpath ( path );
            QVERIFY ( window.grab ().save ( QDir ( path ).filePath ( "dds.png" ) ) );
        }
        window.close ();
    }
};
} // namespace view
QTEST_MAIN ( view::TextureTest )
#include "test_jxr_dds.moc"
