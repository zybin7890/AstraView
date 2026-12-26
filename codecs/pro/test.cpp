#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QImageReader>
#include <QTest>

namespace
{
QByteArray fixture ( const char* name )
{
    QFile file ( QString::fromUtf8 ( PHOTO_TEST_SAMPLES ) + "/" + QString::fromLatin1 ( name ) );
    if ( !file.open ( QIODevice::ReadOnly ) )
        return {};
    return file.readAll ();
}
} // namespace
class PhotoFormatsTest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase ()
    {
        QCoreApplication::addLibraryPath ( QCoreApplication::applicationDirPath () + "/../.." );
        auto formats = QImageReader::supportedImageFormats ();
        for ( const auto name : { "jp2", "pcx", "jxl", "j2k" } )
            QVERIFY2 ( formats.contains ( name ), name );
    }
    void gradients_data ()
    {
        QTest::addColumn<QByteArray> ( "file" );
        for ( const auto name : { "bars.jp2", "bars.j2k", "bars.pcx" } )
            QTest::newRow ( name ) << QByteArray ( name );
    }
    void gradients ()
    {
        QFETCH ( QByteArray, file );
        auto bytes = fixture ( file.constData () );
        QVERIFY ( !bytes.isEmpty () );
        QBuffer buffer ( &bytes );
        QVERIFY ( buffer.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &buffer );
        QCOMPARE ( reader.size (), QSize ( 96, 64 ) );
        QCOMPARE ( reader.imageCount (), 1 );
        QVERIFY ( !reader.supportsAnimation () );
        const auto image = reader.read ();
        QCOMPARE ( image.size (), QSize ( 96, 64 ) );
        for ( int y = 0; y < 64; ++y )
            for ( int x = 0; x < 96; ++x )
                QCOMPARE ( image.pixelColor ( x, y ), QColor ( 2 * x, 3 * y, 255 - x ) );
        QVERIFY ( buffer.seek ( 0 ) );
        QImageReader thumbnail ( &buffer );
        thumbnail.setScaledSize ( { 24, 16 } );
        QCOMPARE ( thumbnail.read ().size (), QSize ( 24, 16 ) );
        auto broken = bytes.left ( bytes.size () / 2 );
        QVERIFY ( QImage::fromData ( broken ).isNull () );
    }
    void sixteenBit ()
    {
        auto bytes = fixture ( "static.jxl" );
        QVERIFY ( !bytes.isEmpty () );
        auto image = QImage::fromData ( bytes, "jxl" );
        QCOMPARE ( image.size (), QSize ( 96, 64 ) );
        QCOMPARE ( image.format (), QImage::Format_RGBA64 );
        QVERIFY ( image.colorSpace ().isValid () );
        for ( int y = 0; y < 64; ++y )
            for ( int x = 0; x < 96; ++x )
            {
                auto v = image.pixelColor ( x, y ).rgba64 ();
                QCOMPARE ( v.red (), quint16 ( 58673 ) );
                QCOMPARE ( v.green (), quint16 ( 6613 + x + 256 * y ) );
                QCOMPARE ( v.blue (), v.green () );
                QCOMPARE ( v.alpha (), quint16 ( 16293 ) );
            }
        QVERIFY ( QImage::fromData ( bytes.left ( bytes.size () / 2 ) ).isNull () );
    }
    void animation ()
    {
        auto    bytes = fixture ( "motion.jxl" );
        QBuffer input ( &bytes );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &input );
        QVERIFY ( reader.supportsAnimation () );
        QCOMPARE ( reader.imageCount (), 3 );
        QCOMPARE ( reader.loopCount (), -1 );
        for ( int frame : { 0, 1, 2, 0, 2, 1 } )
        {
            if ( frame != reader.currentImageNumber () + 1 )
                QVERIFY ( reader.jumpToImage ( frame ) );
            auto image = reader.read ();
            QCOMPARE ( image.size (), QSize ( 96, 64 ) );
            QCOMPARE ( reader.currentImageNumber (), frame );
            QCOMPARE ( reader.nextImageDelay (), 100 + frame * 50 );
            const auto color = image.pixelColor ( 47, 31 ).rgba64 ();
            QCOMPARE ( color.alpha (), quint16 ( 16293 + 13713 * frame ) );
            QCOMPARE ( color.red (), quint16 ( frame == 0 ? 58673 : 6613 + 47 + 256 * 31 ) );
            QCOMPARE ( color.blue (), quint16 ( frame == 2 ? 58673 : 6613 + 47 + 256 * 31 ) );
        }
    }
};
QTEST_GUILESS_MAIN ( PhotoFormatsTest )
#include "test.moc"
