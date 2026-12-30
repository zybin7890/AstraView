// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "operations.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

namespace view
{
namespace
{
QByteArray pixels ( const QImage& image )
{
    const auto raw = image.convertToFormat ( QImage::Format_RGBA8888 );
    return QCryptographicHash::hash (
        QByteArrayView ( reinterpret_cast<const char*> ( raw.constBits () ), raw.sizeInBytes () ),
        QCryptographicHash::Sha256
    )
        .toHex ();
}
void checkTexture ( const QImage& image )
{
    const auto w = image.width ();
    QCOMPARE ( image.height (), w * 2 / 3 );
    QCOMPARE ( image.pixelColor ( w / 4, w / 6 ), QColor ( 255, 0, 0 ) );
    QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 6 ), QColor ( 0, 0, 255 ) );
    QCOMPARE ( image.pixelColor ( w / 4, w / 2 ), QColor ( 255, 0, 0, 64 ) );
    QCOMPARE ( image.pixelColor ( 3 * w / 4, w / 2 ), QColor ( 0, 0, 255, 64 ) );
}
} // namespace

class LinuxRasterTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir temporary;
    QString       folder;
    void          pipeline ( const QString& path, bool archive )
    {
        const auto inputs = scan ( { path } );
        QVERIFY2 ( inputs.error.isEmpty (), qPrintable ( inputs.error ) );
        QCOMPARE ( inputs.entries.size (), 5 );
        Conversion settings;
        settings.destination = temporary.filePath ( "export" );
        settings.format      = "auto";
        for ( const Entry& entry : inputs.entries )
        {
            const auto name = entry.label ();
            qInfo () << name << ( archive ? "CBZ" : "disk" );
            QCOMPARE ( entry.inArchive (), archive );
            const bool  bc7 = name == "BC7.dds", motion = name == "sequence.bpg", bpg = name.endsWith ( ".bpg" );
            const QSize expected = bpg ? QSize ( 93, 67 ) : bc7 ? QSize ( 128, 64 ) : QSize ( 96, 64 );
            const auto  photo    = readPhoto ( entry, false );
            QVERIFY2 ( photo.error.isEmpty (), qPrintable ( photo.error ) );
            QCOMPARE ( photo.format, bpg ? "BPG" : "DDS" );
            QCOMPARE ( photo.animated, motion );
            QCOMPARE ( photo.frames, motion ? 3 : 1 );
            QCOMPARE ( photo.image.size (), expected );
            const auto thumb = readPhoto ( entry, true, 24 );
            QCOMPARE ( thumb.image.size (), expected.scaled ( 24, 24, Qt::KeepAspectRatio ) );
            if ( bc7 )
            {
                // Independently decoded reference for all eight BC7 modes.
                QCOMPARE (
                    pixels ( photo.image ),
                    QByteArray ( "8e77d6a4485e1e5e1ec866e52b581008a9b20906636cebf88ab5dad7c377ce83" )
                );
            }
            else if ( !bpg )
            {
                checkTexture ( photo.image );
                checkTexture ( thumb.image );
            }
            else
            {
                QCOMPARE ( photo.image.pixelColor ( 43, 27 ), QColor ( "#D42137" ) );
                QCOMPARE ( photo.image.pixelColor ( 42, 3 ).alpha (), 126 );
                if ( motion && archive )
                {
                    QBuffer buffer;
                    buffer.setData ( photo.compressed );
                    QVERIFY ( buffer.open ( QIODevice::ReadOnly ) );
                    QImageReader reader ( &buffer );
                    QCOMPARE ( reader.imageCount (), 3 );
                    QVERIFY ( reader.jumpToImage ( 2 ) );
                    QCOMPARE ( reader.read ().pixelColor ( 42, 29 ), QColor ( "#475AFF" ) );
                    QCOMPARE ( reader.nextImageDelay (), 200 );
                }
            }
            const auto preview = previewOne ( entry, settings );
            QVERIFY2 ( preview.error.isEmpty (), qPrintable ( preview.error ) );
            QCOMPARE ( pixels ( preview.image ), pixels ( photo.image ) );
            const auto result = convertOne ( entry, settings );
            QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
            QVERIFY ( result.path.endsWith ( ".png" ) );
            QCOMPARE ( pixels ( QImage ( result.path ) ), pixels ( photo.image ) );
        }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( temporary.isValid () );
        folder = temporary.filePath ( "色卡" );
        QVERIFY ( QDir ().mkpath ( folder ) );
        QVERIFY ( QDir ().mkpath ( temporary.filePath ( "export" ) ) );
        for ( const auto& name : QStringList{ "RGBA.dds", "DXT5.dds", "BC7.dds", "alpha.bpg", "sequence.bpg" } )
        {
            QVERIFY ( supported ( name ) );
            const auto source = ( name.endsWith ( ".dds" ) ? "jxrdds/" : "../../codecs/bpg/fixtures/" ) + name;
            QVERIFY ( QFile::copy ( QFINDTESTDATA ( source ), folder + "/" + name ) );
        }
    }
    void files ()
    {
        pipeline ( folder, false );
    }
    void archive ()
    {
        const auto exe = codecPath ();
        if ( exe.isEmpty () )
            QSKIP ( "7-Zip unavailable" );
        const auto path = temporary.filePath ( "测试 [1].cbz" );
        QProcess   pack;
        pack.setWorkingDirectory ( folder );
        pack.start ( exe, { "a", "-tzip", path, "*" } );
        QVERIFY ( pack.waitForFinished ( 15000 ) );
        QCOMPARE ( pack.exitCode (), 0 );
        pipeline ( path, true );
    }
    void corruptedDds ()
    {
        QFile input ( folder + "/BC7.dds" );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        QFile invalid ( temporary.filePath ( "truncated.dds" ) );
        QVERIFY ( invalid.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( invalid.write ( input.read ( 149 ) ), 149 );
        invalid.close ();
        Entry entry;
        entry.path       = invalid.fileName ();
        const auto photo = readPhoto ( entry );
        QCOMPARE ( photo.format, "DDS" );
        QVERIFY ( photo.image.isNull () );
        QVERIFY ( !photo.error.isEmpty () );
        QVERIFY ( readPhoto ( entry, false, 24 ).image.isNull () );
    }
};
} // namespace view
QTEST_GUILESS_MAIN ( view::LinuxRasterTest )
#include "test_linux_rasters.moc"
