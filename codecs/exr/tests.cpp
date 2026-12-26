#include <array>
#include <bit>
#include <cmath>
#include <OpenEXR/openexr.h>
#include <QBuffer>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QImageWriter>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

namespace
{
using Color = std::array<float, 4>;

Color pixel ( int x, int y )
{
    if ( x == 0 && y == 0 )
        return { .25f, .09f, .125f, .5f };
    if ( x == 1 && y == 0 )
        return { 0, 0, 0, 0 };
    if ( x == 2 && y == 0 )
        return { 2.f, -.25f, 0.f, 1.f };
    if ( x == 3 && y == 0 )
        return { .18f, .5f, .12345f, 1.f };
    return { float ( x % 16 ) / 16.f, float ( y % 8 ) / 8.f, .25f, 1.f };
}

struct Spec
{
    QSize             size{ 37, 35 };
    exr_pixel_type_t  type        = EXR_PIXEL_HALF;
    exr_compression_t compression = EXR_COMPRESSION_ZIP;
    bool              tiled = false, gray = false, alpha = true, p3 = false;
    QByteArray        layer;
    QPoint            origin;
};

bool writeFixture ( const QString& path, const Spec& spec )
{
    // OpenEXR's encoder lives exclusively in the test executable.
    exr_context_t ctx = nullptr;
    if ( exr_start_write ( &ctx, path.toUtf8 ().constData (), EXR_WRITE_FILE_DIRECTLY, nullptr ) )
        return false;
    const auto close = qScopeGuard (
        [ & ]
        {
            if ( ctx )
                exr_finish ( &ctx );
        }
    );
    int        part = 0;
    const auto w = spec.size.width (), h = spec.size.height ();
    if ( exr_add_part ( ctx, nullptr, spec.tiled ? EXR_STORAGE_TILED : EXR_STORAGE_SCANLINE, &part )
         || exr_initialize_required_attr_simple ( ctx, part, w, h, spec.compression ) )
        return false;
    if ( !spec.origin.isNull () )
    {
        const auto       x = spec.origin.x (), y = spec.origin.y ();
        exr_attr_box2i_t area{ { x, y }, { x + w - 1, y + h - 1 } };
        if ( exr_set_data_window ( ctx, part, &area ) || exr_set_display_window ( ctx, part, &area ) )
            return false;
    }
    if ( spec.p3 )
    {
        const exr_attr_chromaticities_t chroma{ .68f, .32f, .265f, .69f, .15f, .06f, .3127f, .329f };
        if ( exr_attr_set_chromaticities ( ctx, part, "chromaticities", &chroma ) )
            return false;
    }
    int bw = w, bh = 0;
    if ( spec.tiled )
    {
        bw = 8;
        bh = 5;
        if ( exr_set_tile_descriptor ( ctx, part, bw, bh, EXR_TILE_ONE_LEVEL, EXR_TILE_ROUND_DOWN ) )
            return false;
    }
    const auto names = spec.gray ? QByteArray ( "Y" ) : QByteArray ( "RGB" );
    for ( const auto key : names + ( spec.alpha ? "A" : "" ) )
    {
        const auto channel = spec.layer + key;
        if ( exr_add_channel ( ctx, part, channel.constData (), spec.type, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1 ) )
            return false;
    }
    if ( exr_write_header ( ctx ) )
        return false;
    if ( !spec.tiled && exr_get_scanlines_per_chunk ( ctx, part, &bh ) )
        return false;
    for ( int y = 0; y < h; y += bh )
        for ( int x = 0; x < w; x += bw )
        {
            exr_chunk_info_t chunk{};
            if ( spec.tiled )
            {
                if ( exr_write_tile_chunk_info ( ctx, part, x / bw, y / bh, 0, 0, &chunk ) )
                    return false;
            }
            else if ( exr_write_scanline_chunk_info ( ctx, part, spec.origin.y () + y, &chunk ) )
                return false;
            exr_encode_pipeline_t pipe = EXR_ENCODE_PIPELINE_INITIALIZER;
            if ( exr_encoding_initialize ( ctx, part, &chunk, &pipe ) )
                return false;
            const auto release = qScopeGuard (
                [ & ]
                {
                    exr_encoding_destroy ( ctx, &pipe );
                }
            );
            QList<quint32> values ( chunk.width * chunk.height * 4 );
            for ( int dy = 0; dy < chunk.height; ++dy )
                for ( int dx = 0; dx < chunk.width; ++dx )
                {
                    auto rgba = pixel ( x + dx, y + dy );
                    for ( int k = 0; k < 4; ++k )
                    {
                        const auto v = rgba[ k ];
                        values[ ( dy * chunk.width + dx ) * 4 + k ] =
                            spec.type == EXR_PIXEL_UINT
                                ? quint32 ( std::clamp ( double ( v ), 0., 1. ) * 4294967295. + .5 )
                                : std::bit_cast<quint32> ( v );
                    }
                }
            for ( int k = 0; k < pipe.channel_count; ++k )
            {
                auto&      channel = pipe.channels[ k ];
                const auto c       = QByteArray ( channel.channel_name ).back ();
                const int  idx     = c == 'Y' ? 1 : QByteArray ( "RGBA" ).indexOf ( c );
                if ( idx < 0 )
                    return false;
                channel.user_data_type         = spec.type == EXR_PIXEL_UINT ? EXR_PIXEL_UINT : EXR_PIXEL_FLOAT;
                channel.user_bytes_per_element = 4;
                channel.user_pixel_stride      = 16;
                channel.user_line_stride       = chunk.width * 16;
                channel.encode_from_ptr        = reinterpret_cast<const uint8_t*> ( values.constData () + idx );
            }
            if ( exr_encoding_choose_default_routines ( ctx, part, &pipe ) || exr_encoding_run ( ctx, part, &pipe ) )
                return false;
        }
    return exr_finish ( &ctx ) == EXR_ERR_SUCCESS;
}

int expected ( float value )
{
    value = std::clamp ( value, 0.f, 1.f );
    return qRound (
        65535. * ( value <= .0031308 ? 12.92 * value : 1.055 * std::pow ( double ( value ), 1. / 2.4 ) - .055 )
    );
}
} // namespace

class ExrTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir tmp;
    QString       file;
    QByteArray    bytes;

    void verify ( const QImage& img )
    {
        QCOMPARE ( img.size (), QSize ( 37, 35 ) );
        QCOMPARE ( img.depth (), 64 );
        QCOMPARE ( img.format (), QImage::Format_RGBA64 );
        QCOMPARE ( img.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QVERIFY ( img.hasAlphaChannel () );
        const auto first = img.pixelColor ( 0, 0 ).rgba64 ();
        QVERIFY ( qAbs ( int ( first.red () ) - expected ( .5f ) ) <= 3 );
        QVERIFY ( qAbs ( int ( first.green () ) - expected ( .18f ) ) <= 24 );
        QVERIFY ( qAbs ( int ( first.blue () ) - expected ( .25f ) ) <= 3 );
        QVERIFY ( qAbs ( int ( first.alpha () ) - 32768 ) <= 1 );
        QCOMPARE ( img.pixelColor ( 1, 0 ).alpha (), 0 );
        QCOMPARE ( img.pixelColor ( 2, 0 ), QColor ( 255, 0, 0 ) );
        const auto gray = img.pixelColor ( 3, 0 );
        QCOMPARE ( gray.red (), 118 );
        QCOMPARE ( gray.green (), 188 );
        QVERIFY ( qAbs ( int ( gray.rgba64 ().blue () ) - expected ( .12345f ) ) < 16 );
        QVERIFY ( gray.rgba64 ().blue () % 257 != 0 );
        for ( int y : { 1, 4, 5, 15, 16, 17, 31, 32, 34 } )
            for ( int x : { 0, 1, 7, 8, 26, 36 } )
            {
                const auto sample = pixel ( x, y );
                const auto p      = img.pixelColor ( x, y ).rgba64 ();
                QVERIFY ( qAbs ( int ( p.red () ) - expected ( sample[ 0 ] ) ) <= 4 );
                QVERIFY ( qAbs ( int ( p.green () ) - expected ( sample[ 1 ] ) ) <= 4 );
                QVERIFY ( qAbs ( int ( p.blue () ) - expected ( sample[ 2 ] ) ) <= 4 );
                QCOMPARE ( p.alpha (), 65535 );
            }
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( tmp.isValid () );
        QVERIFY ( QImageReader::supportedImageFormats ().contains ( "exr" ) );
        QVERIFY ( !QImageWriter::supportedImageFormats ().contains ( "exr" ) );
        file = tmp.filePath ( QStringLiteral ( "透明 逆光 한글 🌗.exr" ) );
        QVERIFY ( writeFixture ( file, {} ) );
        QFile input ( file );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        bytes = input.readAll ();
        QVERIFY ( bytes.size () > 100 );
        const auto dir = qEnvironmentVariable ( "ASTRA_EXR_FIXTURES" );
        if ( !dir.isEmpty () )
        {
            QVERIFY ( QDir ().mkpath ( dir ) );
            QFile output ( QDir ( dir ).filePath ( "reference.exr" ) );
            QVERIFY ( output.open ( QIODevice::WriteOnly ) );
            QCOMPARE ( output.write ( bytes ), bytes.size () );
        }
    }
    void header ()
    {
        QImageReader in ( file );
        QVERIFY ( in.canRead () );
        QCOMPARE ( in.format (), QByteArray ( "exr" ) );
        QCOMPARE ( in.size (), QSize ( 37, 35 ) );
        QCOMPARE ( in.imageFormat (), QImage::Format_RGBA64 );
        QCOMPARE ( in.imageCount (), 1 );
        QVERIFY ( in.supportsOption ( QImageIOHandler::ScaledSize ) );
        auto img = in.read ();
        verify ( img );
        QCOMPARE ( img.text ( "OpenEXR Source" ), "HALF" );
        QVERIFY ( !in.canRead () );
        QCOMPARE ( in.size (), QSize ( 37, 35 ) );
    }
    void buffer ()
    {
        QByteArray tagged = "prefix" + bytes;
        QBuffer    storage ( &tagged );
        QVERIFY ( storage.open ( QIODevice::ReadOnly ) );
        QVERIFY ( storage.seek ( 6 ) );
        QImageReader detected ( &storage );
        QVERIFY ( detected.canRead () );
        QCOMPARE ( detected.format (), QByteArray ( "exr" ) );
        QCOMPARE ( detected.size (), QSize ( 37, 35 ) );
        QCOMPARE ( storage.pos (), 6 );
        verify ( detected.read () );
    }
    void archive ()
    {
        const auto codec = qEnvironmentVariable ( "ASTRA_EXR_7Z" );
        if ( codec.isEmpty () )
            QSKIP ( "Set ASTRA_EXR_7Z to exercise the viewer's ZIP-to-QBuffer path" );
        QProcess zip;
        zip.setWorkingDirectory ( tmp.path () );
        zip.start ( codec, { "a", "-tzip", "-mx=7", "-y", "images.zip", QFileInfo ( file ).fileName () } );
        QVERIFY ( zip.waitForFinished ( 15000 ) );
        QCOMPARE ( zip.exitCode (), 0 );
        zip.readAllStandardOutput ();
        zip.start ( codec, { "x", "-so", "-spd", "--", "images.zip", QFileInfo ( file ).fileName () } );
        QVERIFY ( zip.waitForFinished ( 15000 ) );
        QCOMPARE ( zip.exitCode (), 0 );
        auto payload = zip.readAllStandardOutput ();
        QCOMPARE ( payload, bytes );
        QBuffer device ( &payload );
        QVERIFY ( device.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &device, "exr" );
        QVERIFY ( reader.canRead () );
        QCOMPARE ( reader.size (), QSize ( 37, 35 ) );
        verify ( reader.read () );
    }
    void layouts_data ()
    {
        QTest::addColumn<int> ( "type" );
        QTest::addColumn<int> ( "method" );
        QTest::addColumn<bool> ( "tiles" );
        QTest::newRow ( "half scanline none" ) << int ( EXR_PIXEL_HALF ) << int ( EXR_COMPRESSION_NONE ) << false;
        QTest::newRow ( "float scanline zip" ) << int ( EXR_PIXEL_FLOAT ) << int ( EXR_COMPRESSION_ZIP ) << false;
        QTest::newRow ( "float scanline piz" ) << int ( EXR_PIXEL_FLOAT ) << int ( EXR_COMPRESSION_PIZ ) << false;
        QTest::newRow ( "uint scanline rle" ) << int ( EXR_PIXEL_UINT ) << int ( EXR_COMPRESSION_RLE ) << false;
        QTest::newRow ( "half edge tiles zip" ) << int ( EXR_PIXEL_HALF ) << int ( EXR_COMPRESSION_ZIP ) << true;
        QTest::newRow ( "float edge tiles zips" ) << int ( EXR_PIXEL_FLOAT ) << int ( EXR_COMPRESSION_ZIPS ) << true;
    }
    void layouts ()
    {
        QFETCH ( int, type );
        QFETCH ( int, method );
        QFETCH ( bool, tiles );
        Spec spec;
        spec.type        = exr_pixel_type_t ( type );
        spec.compression = exr_compression_t ( method );
        spec.tiled       = tiles;
        spec.origin      = { -5, 13 };
        spec.layer       = "ViewLayer.Combined.";
        const auto path  = tmp.filePath ( "layers.exr" );
        QVERIFY ( writeFixture ( path, spec ) );
        QImageReader in ( path );
        QVERIFY ( in.canRead () );
        auto img = in.read ();
        verify ( img );
        QCOMPARE ( img.text ( "OpenEXR Layer" ), "ViewLayer.Combined" );
        QCOMPARE (
            img.text ( "OpenEXR Source" ),
            type == EXR_PIXEL_HALF    ? "HALF"
            : type == EXR_PIXEL_FLOAT ? "FLOAT"
                                      : "UINT"
        );
    }
    void grayscale ()
    {
        Spec spec;
        spec.gray       = true;
        spec.alpha      = false;
        const auto path = tmp.filePath ( "gray.exr" );
        QVERIFY ( writeFixture ( path, spec ) );
        const auto img = QImageReader ( path ).read ();
        QVERIFY ( !img.hasAlphaChannel () );
        QCOMPARE ( img.format (), QImage::Format_RGBX64 );
        for ( const auto& pos : { QPoint ( 3, 0 ), QPoint ( 5, 2 ) } )
        {
            const auto gray = img.pixelColor ( pos ).rgba64 ();
            QCOMPARE ( gray.green (), gray.red () );
            QCOMPARE ( gray.blue (), gray.red () );
            QVERIFY ( qAbs ( int ( gray.red () ) - expected ( pixel ( pos.x (), pos.y () )[ 1 ] ) ) <= 3 );
        }
    }
    void primaries ()
    {
        Spec spec;
        spec.p3         = true;
        spec.type       = EXR_PIXEL_FLOAT;
        const auto path = tmp.filePath ( "p3.exr" );
        QVERIFY ( writeFixture ( path, spec ) );
        const auto img = QImageReader ( path ).read ();
        QCOMPARE ( img.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        const auto p = img.pixelColor ( 0, 0 );
        // Display P3 linear (.5, .18, .25) maps to approximately
        // (.572, .167, .251) in linear sRGB before encoding.
        QVERIFY ( qAbs ( p.red () - 199 ) <= 1 );
        QVERIFY ( qAbs ( p.green () - 113 ) <= 1 );
        QVERIFY ( qAbs ( p.blue () - 137 ) <= 1 );
        QCOMPARE ( p.alpha (), 128 );
    }
    void thumbnails ()
    {
        QImageReader in ( file );
        in.setScaledSize ( QSize ( 9, 7 ) );
        QCOMPARE ( in.size (), QSize ( 37, 35 ) );
        const auto image = in.read ();
        QCOMPARE ( image.size (), QSize ( 9, 7 ) );
        QCOMPARE ( image.format (), QImage::Format_RGBA64 );
        Spec spec;
        spec.size       = { 2, 1 };
        const auto path = tmp.filePath ( "mix.exr" );
        QVERIFY ( writeFixture ( path, spec ) );
        QImageReader mix ( path );
        mix.setScaledSize ( { 1, 1 } );
        auto sample = mix.read ();
        QCOMPARE ( sample.size (), QSize ( 1, 1 ) );
        const auto color = sample.pixelColor ( 0, 0 );
        QCOMPARE ( color.alpha (), 64 );
        QCOMPARE ( color.red (), 188 );
        QCOMPARE ( color.green (), 118 );
        QCOMPARE ( color.blue (), 137 );
    }
    void invalid ()
    {
        const auto limit   = QImageReader::allocationLimit ();
        const auto restore = qScopeGuard (
            [ limit ]
            {
                QImageReader::setAllocationLimit ( limit );
            }
        );
        for (
            auto damaged :
            { QByteArray ( "not an image" ), bytes.left ( 4 ), bytes.left ( 60 ), bytes.left ( bytes.size () - 1 ) }
        )
        {
            QBuffer io ( &damaged );
            QVERIFY ( io.open ( QIODevice::ReadOnly ) );
            QImageReader in ( &io, "exr" );
            QVERIFY ( in.read ().isNull () );
        }
        QImageReader huge ( file );
        huge.setScaledSize ( { 100000, 100000 } );
        QVERIFY ( huge.read ().isNull () );
        QImageReader::setAllocationLimit ( 1 );
        QImageReader overBudget ( file );
        overBudget.setScaledSize ( { 512, 512 } );
        QVERIFY ( overBudget.read ().isNull () );
    }
    void boundedThumbnail ()
    {
        Spec spec;
        spec.size       = { 2048, 1088 };
        const auto path = tmp.filePath ( "large.exr" );
        QVERIFY ( writeFixture ( path, spec ) );
        const auto limit   = QImageReader::allocationLimit ();
        const auto restore = qScopeGuard (
            [ limit ]
            {
                QImageReader::setAllocationLimit ( limit );
            }
        );
        QImageReader::setAllocationLimit ( 1 );
        QImageReader in ( path );
        QCOMPARE ( in.size (), spec.size );
        in.setScaledSize ( { 128, 68 } );
        const auto thumb = in.read ();
        QCOMPARE ( thumb.size (), QSize ( 128, 68 ) );
        QCOMPARE ( thumb.depth (), 64 );
        const auto sample = thumb.pixelColor ( 50, 20 );
        QCOMPARE ( sample.alpha (), 255 );
        QCOMPARE ( sample.red (), qRound ( expected ( 7.5f / 16.f ) / 257. ) );
        QCOMPARE ( sample.green (), qRound ( expected ( 3.5f / 8.f ) / 257. ) );
    }
};
QTEST_GUILESS_MAIN ( ExrTest )
#include "tests.moc"
