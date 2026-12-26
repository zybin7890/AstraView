#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <QImageWriter>
#include <QMovie>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#ifdef ASTRA_BPG_STATIC_TEST
#include <QtPlugin>
Q_IMPORT_PLUGIN ( AstraBpgPlugin )
#endif

namespace
{
QString fixture ( const QString& name )
{
    return QStringLiteral ( ASTRA_BPG_FIXTURES "/" ) + name + ".bpg";
}
QByteArray bytes ( const QString& name )
{
    QFile input ( fixture ( name ) );
    if ( !input.open ( QIODevice::ReadOnly ) )
        return {};
    return input.readAll ();
}
bool nearColor ( QColor pixel, QColor ref, int tolerance )
{
    return std::abs ( pixel.red () - ref.red () ) <= tolerance
        && std::abs ( pixel.green () - ref.green () ) <= tolerance
        && std::abs ( pixel.blue () - ref.blue () ) <= tolerance
        && std::abs ( pixel.alpha () - ref.alpha () ) <= tolerance;
}
} // namespace

class BpgTest final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase ()
    {
        QVERIFY ( QImageReader::supportedImageFormats ().contains ( "bpg" ) );
        QVERIFY ( QMovie::supportedFormats ().contains ( "bpg" ) );
        QVERIFY ( !QImageWriter::supportedImageFormats ().contains ( "bpg" ) );
        QVERIFY ( !bytes ( "sequence" ).isEmpty () );
    }
    void pixels_data ()
    {
        QTest::addColumn<QString> ( "name" );
        QTest::addColumn<int> ( "depth" );
        QTest::addColumn<bool> ( "alpha" );
        QTest::addColumn<int> ( "tolerance" );
        QTest::newRow ( "rgb-lossless" ) << QString ( "rgb" ) << 32 << false << 0;
        QTest::newRow ( "alpha-lossless" ) << QString ( "alpha" ) << 32 << true << 0;
        QTest::newRow ( "bt601-420" ) << QString ( "yuv" ) << 32 << false << 5;
        QTest::newRow ( "bt709-limited-422" ) << QString ( "tenbit" ) << 64 << false << 5;
        QTest::newRow ( "ycgco-12bit-444" ) << QString ( "twelve" ) << 64 << false << 5;
    }
    void pixels ()
    {
        QFETCH ( QString, name );
        QFETCH ( int, depth );
        QFETCH ( bool, alpha );
        QFETCH ( int, tolerance );
        QImageReader reader ( fixture ( name ) );
        QVERIFY ( reader.canRead () );
        QCOMPARE ( reader.format (), QByteArray ( "bpg" ) );
        QCOMPARE ( reader.size (), QSize ( 93, 67 ) );
        QCOMPARE ( reader.imageCount (), 1 );
        QVERIFY ( !reader.supportsAnimation () );
        const auto out = reader.read ();
        QVERIFY2 ( !out.isNull (), qPrintable ( reader.errorString () ) );
        QCOMPARE ( out.size (), QSize ( 93, 67 ) );
        QCOMPARE ( out.depth (), depth );
        QCOMPARE ( out.hasAlphaChannel (), alpha );
        QCOMPARE ( out.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QVERIFY ( nearColor ( out.pixelColor ( 43, 27 ), QColor ( "#D42137" ), tolerance ) );
        QVERIFY ( nearColor ( out.pixelColor ( 90, 59 ), QColor ( 47, 172, 231 ), tolerance ) );
        if ( alpha )
        {
            QCOMPARE ( out.pixelColor ( 0, 0 ).alpha (), 0 );
            QCOMPARE ( out.pixelColor ( 42, 3 ).alpha (), 126 );
            QCOMPARE ( out.pixelColor ( 92, 9 ).alpha (), 20 );
        }
        QVERIFY ( !reader.canRead () );
    }
    void thumbnail ()
    {
        auto    data = QByteArray ( "prefix" ) + bytes ( "alpha" );
        QBuffer stream ( &data );
        QVERIFY ( stream.open ( QIODevice::ReadOnly ) );
        QVERIFY ( stream.seek ( 6 ) );
        QImageReader reader ( &stream );
        reader.setDecideFormatFromContent ( true );
        QVERIFY ( reader.canRead () );
        QCOMPARE ( stream.pos (), 6 );
        QCOMPARE ( reader.size (), QSize ( 93, 67 ) );
        reader.setScaledSize ( QSize ( 14, 10 ) );
        const auto out = reader.read ();
        QCOMPARE ( out.size (), QSize ( 14, 10 ) );
        QVERIFY ( out.hasAlphaChannel () );
        QVERIFY ( nearColor ( out.pixelColor ( 5, 6 ), QColor ( "#D42137" ), 1 ) );
    }
    void premultiplied ()
    {
        QImageReader reader ( fixture ( "premul" ) );
        const auto   image = reader.read ();
        QVERIFY ( !image.isNull () );
        QVERIFY ( image.hasAlphaChannel () );
        // The encoder requests linear gamma when associating PNG alpha. The
        // transparent strip must recover the same colour as the opaque body.
        QColor expected = image.pixelColor ( 42, 20 );
        QVERIFY ( expected.red () > 150 && expected.green () < 50 && expected.blue () < 60 );
        expected.setAlpha ( 126 );
        QVERIFY2 (
            nearColor ( image.pixelColor ( 42, 3 ), expected, 5 ),
            qPrintable ( image.pixelColor ( 42, 3 ).name ( QColor::HexArgb ) )
        );
        expected.setAlpha ( 240 );
        QVERIFY2 (
            nearColor ( image.pixelColor ( 80, 1 ), expected, 4 ),
            qPrintable ( image.pixelColor ( 80, 1 ).name ( QColor::HexArgb ) )
        );
    }
    void constantRate ()
    {
        QImageReader reader ( fixture ( "regular" ) );
        QCOMPARE ( reader.loopCount (), -1 );
        QCOMPARE ( reader.imageCount (), 3 );
        for ( const auto color : { QColor ( "#D42137" ), QColor ( "#1BBA65" ), QColor ( "#475AFF" ) } )
        {
            const auto image = reader.read ();
            QVERIFY ( !image.isNull () );
            QVERIFY ( nearColor ( image.pixelColor ( 48, 35 ), color, 6 ) );
            QCOMPARE ( reader.nextImageDelay (), 50 );
        }
    }
    void frames ()
    {
        auto    data = bytes ( "sequence" );
        QBuffer stream ( &data );
        QVERIFY ( stream.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &stream, "bpg" );
        QCOMPARE ( reader.imageCount (), 3 );
        QVERIFY ( reader.supportsAnimation () );
        QCOMPARE ( reader.loopCount (), 2 );
        const QColor colors[] = { QColor ( "#D42137" ), QColor ( "#1BBA65" ), QColor ( "#475AFF" ) };
        const int    delays[] = { 80, 120, 200 };
        for ( const int index : { 0, 1, 2, 1, 0, 2 } )
        {
            if ( index != reader.currentImageNumber () + 1 )
                QVERIFY ( reader.jumpToImage ( index ) );
            const QImage image = reader.read ();
            QVERIFY2 ( !image.isNull (), qPrintable ( reader.errorString () ) );
            QCOMPARE ( reader.currentImageNumber (), index );
            QCOMPARE ( reader.nextImageDelay (), delays[ index ] );
            QCOMPARE ( image.pixelColor ( 48, 35 ), colors[ index ] );
            QCOMPARE ( image.pixelColor ( 33, 1 ).alpha (), 99 );
        }
        QVERIFY ( !reader.jumpToImage ( 3 ) );
        QVERIFY ( !reader.canRead () );
    }
    void movie ()
    {
        QMovie     movie ( fixture ( "sequence" ) );
        QSignalSpy frames ( &movie, &QMovie::frameChanged );
        QSignalSpy done ( &movie, &QMovie::finished );
        QVERIFY ( movie.isValid () );
        QCOMPARE ( movie.frameCount (), 3 );
        movie.start ();
        QTRY_COMPARE_WITH_TIMEOUT ( done.count (), 1, 4000 );
        QCOMPARE ( frames.size (), 9 );
        for ( int i = 0; i < 9; ++i )
            QCOMPARE ( frames[ i ][ 0 ].toInt (), i % 3 );
    }
    void archive ()
    {
        const auto codec = qEnvironmentVariable ( "ASTRA_BPG_7Z" );
        if ( codec.isEmpty () )
            QSKIP ( "Set ASTRA_BPG_7Z to verify ZIP extraction" );
        QTemporaryDir directory;
        QVERIFY ( directory.isValid () );
        QProcess zip;
        zip.setWorkingDirectory ( directory.path () );
        zip.start ( codec, { "a", "-tzip", "-mx=7", "-y", "images.zip", fixture ( "sequence" ) } );
        QVERIFY ( zip.waitForFinished ( 15000 ) );
        QCOMPARE ( zip.exitCode (), 0 );
        zip.readAllStandardOutput ();
        zip.start ( codec, { "x", "-so", "-spd", "--", "images.zip", "sequence.bpg" } );
        QVERIFY ( zip.waitForFinished ( 15000 ) );
        QCOMPARE ( zip.exitCode (), 0 );
        auto data = zip.readAllStandardOutput ();
        QCOMPARE ( data, bytes ( "sequence" ) );
        QBuffer stream ( &data );
        QVERIFY ( stream.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &stream );
        QCOMPARE ( reader.imageCount (), 3 );
        QVERIFY ( reader.jumpToImage ( 2 ) );
        QCOMPARE ( reader.read ().pixelColor ( 42, 29 ), QColor ( "#475AFF" ) );
    }
    void rejectedInputs ()
    {
        auto original  = bytes ( "rgb" );
        auto malformed = [] ( QByteArray data )
        {
            QBuffer buffer ( &data );
            if ( !buffer.open ( QIODevice::ReadOnly ) )
                return false;
            QImageReader reader ( &buffer, "bpg" );
            return !reader.canRead () && reader.read ().isNull ();
        };
        QVERIFY ( malformed ( original.left ( 9 ) ) );
        QVERIFY ( malformed ( original.left ( 13 ) ) );
        QVERIFY ( malformed ( QByteArray ( "junk" ) + original ) );
        auto oversized = original;
        oversized.replace ( 6, 1, QByteArray::fromHex ( "818001" ) ); // 16385 wide
        QVERIFY ( malformed ( oversized ) );
        auto unknownDepth = original;
        unknownDepth[ 4 ] = char ( 0x67 );
        QVERIFY ( malformed ( unknownDepth ) );
        auto missingTime = original;
        missingTime[ 5 ] |= 1;
        QVERIFY ( malformed ( missingTime ) );
        auto injectedSps  = original;
        injectedSps[ 12 ] = char ( 33 << 1 );
        QVERIFY ( malformed ( injectedSps ) );
        auto truncated = original;
        truncated.replace ( 8, 1, QByteArray::fromHex ( "818000" ) );
        QVERIFY ( malformed ( truncated ) );
        auto      cutMovie    = bytes ( "sequence" );
        const int secondFrame = cutMovie.indexOf ( QByteArray::fromHex ( "0000010209" ) );
        QVERIFY ( secondFrame > 0 );
        QVERIFY ( malformed ( cutMovie.first ( secondFrame ) ) );
        QImageReader large ( fixture ( "alpha" ) );
        large.setScaledSize ( QSize ( 30000, 30000 ) );
        QVERIFY ( large.read ().isNull () );
    }
};

QTEST_MAIN ( BpgTest )
#include "tests.moc"
