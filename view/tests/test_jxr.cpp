// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "operations.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

namespace view
{
class JxrTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir root;
    QString       cards;
    QByteArray    sample;

    static void verify ( const QImage& image, int w = 96 )
    {
        QCOMPARE ( image.size (), QSize ( w, w * 2 / 3 ) );
        QCOMPARE ( image.pixelColor ( w / 4, w / 6 ), QColor ( 255, 0, 0 ) );
        QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 6 ), QColor ( 0, 0, 255 ) );
        QCOMPARE ( image.pixelColor ( w / 4, w / 2 ), QColor ( 255, 0, 0, 64 ) );
        QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 2 ), QColor ( 0, 0, 255, 64 ) );
    }
    void check ( const QString& path, bool archived )
    {
        auto library = scan ( { path } );
        QVERIFY2 ( library.error.isEmpty (), qPrintable ( library.error ) );
        QCOMPARE ( library.entries.size (), 3 );
        Conversion options;
        options.destination = root.filePath ( "out" );
        options.format      = "auto";
        for ( const auto& entry : library.entries )
        {
            QCOMPARE ( entry.inArchive (), archived );
            const auto photo = readPhoto ( entry );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            verify ( photo.image );
            verify ( readPhoto ( entry, true, 24 ).image, 24 );
            verify ( previewOne ( entry, options ).image );
            auto result = convertOne ( entry, options );
            QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
            QVERIFY ( result.path.endsWith ( ".png" ) );
            verify ( QImage ( result.path ) );
        }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( root.isValid () );
        cards = root.filePath ( "色卡" );
        QVERIFY ( QDir ().mkpath ( cards ) );
        QVERIFY ( QDir ().mkpath ( root.filePath ( "out" ) ) );
        QFile file ( QFINDTESTDATA ( "jxrdds/pattern.jxr" ) );
        QVERIFY ( file.open ( QIODevice::ReadOnly ) );
        sample = file.readAll ();
        for ( auto name : { "1 图.JxR", "2.hdp", "3.WDP" } )
        {
            QVERIFY ( supported ( name ) );
            QVERIFY ( QFile::copy ( file.fileName (), cards + "/" + name ) );
        }
    }
    void disk ()
    {
        check ( cards, false );
    }
    void cbz ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        const auto archive = root.filePath ( "图像 [1].cbz" );
        QProcess   p;
        p.setWorkingDirectory ( cards );
        p.start ( codecPath (), { "a", "-tzip", archive, "*" } );
        QVERIFY ( p.waitForFinished ( 15000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        check ( archive, true );
    }
    void direction ()
    {
        // The synthetic fixture has its first IFD at 8 and the orientation
        // (BC02, little-endian LONG) as its second entry.
        QCOMPARE ( sample.mid ( 22, 2 ), QByteArray::fromHex ( "02bc" ) );
        auto data  = sample;
        data[ 30 ] = 4;
        for ( bool rotate : { false, true } )
        {
            QBuffer buffer ( &data );
            QVERIFY ( buffer.open ( QIODevice::ReadOnly ) );
            QImageReader reader ( &buffer );
            reader.setAutoTransform ( rotate );
            QVERIFY ( reader.canRead () );
            QCOMPARE ( reader.size (), QSize ( 96, 64 ) );
            QCOMPARE ( reader.size (), QSize ( 96, 64 ) );
            const auto image = reader.read ();
            if ( !rotate )
                verify ( image );
            else
            {
                QCOMPARE ( image.size (), QSize ( 64, 96 ) );
                QCOMPARE ( image.pixelColor ( 12, 12 ), QColor ( 255, 0, 0, 64 ) );
                QCOMPARE ( image.pixelColor ( 52, 72 ), QColor ( 0, 0, 255 ) );
            }
        }
    }
    void incompletePlanes ()
    {
        for ( auto length : { 3, 95, 310, int ( sample.size () ) - 1 } )
        {
            const auto data = sample.left ( length );
            QVERIFY ( QImage::fromData ( data, "jxr" ).isNull () );
        }
    }
};
} // namespace view
QTEST_GUILESS_MAIN ( view::JxrTest )
#include "test_jxr.moc"
