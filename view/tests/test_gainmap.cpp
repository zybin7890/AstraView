// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "hdr.h"
#include "operations.h"
#include "window.h"

#include <cmath>
#include <QApplication>
#include <QBuffer>
#include <QColorSpace>
#include <QImageReader>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QtCore/qfloat16.h>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>
#include <tuple>

namespace view::hdr
{
namespace
{
QByteArray be16 ( quint16 n )
{
    char b[ 2 ];
    qToBigEndian ( n, b );
    return { b, 2 };
}
QByteArray be32 ( quint32 n )
{
    char b[ 4 ];
    qToBigEndian ( n, b );
    return { b, 4 };
}
QByteArray app ( char marker, const QByteArray& payload )
{
    return QByteArray ( 1, char ( 0xff ) ) + marker + be16 ( payload.size () + 2 ) + payload;
}
QByteArray xmp ( QByteArray attributes, QByteArray body = {} )
{
    constexpr char id[] = "http://ns.adobe.com/xap/1.0/";
    return app (
        char ( 0xe1 ),
        QByteArray ( id, sizeof ( id ) )
            + R"(<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">)"
              R"(<rdf:Description xmlns:g="http://ns.adobe.com/hdr-gain-map/1.0/" xmlns:c="http://ns.google.com/photos/1.0/container/")"
              R"( xmlns:i="http://ns.google.com/photos/1.0/container/item/" g:Version="1.0" )"
            + attributes + ">" + body + "</rdf:Description></rdf:RDF></x:xmpmeta>"
    );
}
QByteArray iso ( const QByteArray& payload = {} )
{
    constexpr char id[] = "urn:iso:std:iso:ts:21496:-1";
    return app ( char ( 0xe2 ), QByteArray ( id, sizeof ( id ) ) + be16 ( 0 ) + be16 ( 0 ) + payload );
}
QByteArray jpeg ( const QImage& image )
{
    QByteArray bytes;
    QBuffer    output ( &bytes );
    output.open ( QIODevice::WriteOnly );
    return image.save ( &output, "JPEG", 100 ) ? bytes : QByteArray{};
}
QByteArray mpf ( int size, int secondarySize )
{
    // Big-endian TIFF at offset 10, three tags and two 16-byte MP entries.
    QByteArray tiff = QByteArray ( "MM" ) + be16 ( 42 ) + be32 ( 8 ) + be16 ( 3 );
    tiff += be16 ( 0xb000 ) + be16 ( 7 ) + be32 ( 4 ) + "0100";
    tiff += be16 ( 0xb001 ) + be16 ( 4 ) + be32 ( 1 ) + be32 ( 2 );
    tiff += be16 ( 0xb002 ) + be16 ( 7 ) + be32 ( 32 ) + be32 ( 50 ) + be32 ( 0 );
    tiff += be32 ( 0x20030000 ) + be32 ( size ) + be32 ( 0 ) + be32 ( 0 );
    tiff += be32 ( 0 ) + be32 ( secondarySize ) + be32 ( size - 10 ) + be32 ( 0 );
    return app ( char ( 0xe2 ), QByteArray ( "MPF\0", 4 ) + tiff );
}
QByteArray exif90 ()
{
    return app (
        char ( 0xe1 ),
        QByteArray::fromHex ( "45786966000049492a0008000000010012010300010000000600000000000000" )
    );
}
QByteArray pairJpeg (
    QImage     base,
    QImage     map,
    QByteArray metadata,
    bool       useMpf = true,
    bool       rotate = false,
    bool       useIso = false
)
{
    QByteArray second = jpeg ( map );
    second.insert ( 2, metadata );
    QByteArray first = jpeg ( base );
    if ( rotate )
        first.insert ( 2, exif90 () );
    if ( useIso )
        first.insert ( 2, iso () );
    if ( useMpf )
    {
        first.insert ( 2, xmp ( {} ) );
        first.insert ( 2, mpf ( first.size () + mpf ( 0, 0 ).size (), second.size () ) );
    }
    else
    {
        const auto directory =
            QByteArray (
                R"(<c:Directory><rdf:Seq><rdf:li><c:Item i:Semantic="Primary" i:Mime="image/jpeg" i:Padding="3"/></rdf:li>)"
                R"(<rdf:li><c:Item i:Semantic="GainMap" i:Mime="image/jpeg" i:Length=")"
            )
            + QByteArray::number ( second.size () ) + R"("/></rdf:li></rdf:Seq></c:Directory>)";
        first.insert ( 2, xmp ( {}, directory ) );
        first.append ( 3, '\0' );
    }
    return first + second;
}
QImage gray ( QSize size, int code, bool mono = false )
{
    QImage image ( size, mono ? QImage::Format_Grayscale8 : QImage::Format_RGB32 );
    image.fill ( mono ? code : qRgb ( code, code, code ) );
    return image;
}
QByteArray appleXmp ( QByteArray ratio = {}, bool attributes = false )
{
    constexpr char id[] = "http://ns.adobe.com/xap/1.0/";
    QByteArray     xml  = R"(<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">)"
                          R"(<rdf:Description xmlns:p="http://ns.apple.com/pixeldatainfo/1.0/")"
                          R"( xmlns:a="http://ns.apple.com/HDRGainMap/1.0/" )";
    if ( !attributes )
        xml += ">";
    const auto add = [ & ] ( QByteArray key, QByteArray value )
    {
        xml += attributes ? key + "=\"" + value + "\" " : "<" + key + ">" + value + "</" + key + ">";
    };
    add ( "p:AuxiliaryImageType", "urn:com:apple:photo:2020:aux:hdrgainmap" );
    add ( "a:HDRGainMapVersion", ratio.isEmpty () ? "65536" : "131072" );
    if ( !ratio.isEmpty () )
        add ( "a:HDRGainMapHeadroom", ratio );
    if ( attributes )
        xml += ">";
    xml += "</rdf:Description></rdf:RDF>";
    return app ( char ( 0xe1 ), QByteArray ( id, sizeof ( id ) ) + xml );
}
QByteArray makerExif ( int a = 1, int b = 0, int divisor = 1, bool little = false )
{
    auto note = QByteArray ( "Apple iOS\0\0\1MM", 14 ) + be16 ( 2 );
    note += be16 ( 33 ) + be16 ( 10 ) + be32 ( 1 ) + be32 ( 44 );
    note += be16 ( 48 ) + be16 ( 10 ) + be32 ( 1 ) + be32 ( 52 ) + be32 ( 0 );
    note += be32 ( a ) + be32 ( 1 ) + be32 ( b ) + be32 ( divisor );
    const auto tiff = little
                        ? QByteArray::fromHex (
                              "49492a0008000000010069870400010000001a0000000000000001007c9207003c0000002c00000000000000"
                          )
                        : QByteArray::fromHex (
                              "4d4d002a00000008000187690004000000010000001a000000000001927c00070000003c0000002c00000000"
                          );
    return app ( char ( 0xe1 ), QByteArray ( "Exif\0\0", 6 ) + tiff + note );
}
QByteArray applePair (
    const QImage& base,
    const QImage& map,
    QByteArray    packet,
    QByteArray    exif  = {},
    bool          stale = false
)
{
    QByteArray first = jpeg ( base ), second = jpeg ( map );
    first.insert ( 2, exif );
    second.insert ( 2, packet );
    const int start = first.size () + mpf ( 0, 0 ).size ();
    first.insert ( 2, mpf ( start, second.size () ) );
    if ( stale )
        first.replace ( 64, 4, be32 ( start + 70 ) );
    return first + second;
}
QByteArray stepMeta ()
{
    return xmp (
        R"(g:GainMapMin="-1" g:GainMapMax="3" g:Gamma="2" g:OffsetSDR="0.05" g:OffsetHDR="0.025" g:HDRCapacityMin="0.5" g:HDRCapacityMax="2.5")"
    );
}
QByteArray steps ( bool mp = true, bool rotate = false )
{
    auto          map    = gray ( { 40, 8 }, 0, true );
    constexpr int code[] = { 0, 64, 128, 192, 255 };
    for ( int y = 0; y < 8; ++y )
        for ( int x = 0; x < 40; ++x )
            map.scanLine ( y )[ x ] = code[ x / 8 ];
    return pairJpeg ( gray ( { 80, 16 }, 128 ), map, stepMeta (), mp, rotate );
}
float channel ( const QImage& image, int x, int y = 0, int component = 0 )
{
    return float ( reinterpret_cast<const qfloat16*> ( image.constScanLine ( y ) )[ 4 * x + component ] );
}
constexpr Mapping enabled{ 203, 0, true };
} // namespace
class GainMapTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    Entry         write ( const QString& name, const QByteArray& bytes )
    {
        Entry entry;
        entry.path = dir.filePath ( name );
        QFile f ( entry.path );
        if ( !f.open ( QIODevice::WriteOnly ) || f.write ( bytes ) != bytes.size () )
            return {};
        entry.bytes = bytes.size ();
        return entry;
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        QImageReader::setAllocationLimit ( 512 );
        QVERIFY ( QImageReader::supportedImageFormats ().contains ( "jpeg" ) );
    }
    void reference_data ()
    {
        QTest::addColumn<bool> ( "mp" );
        QTest::newRow ( "MPF" ) << true;
        QTest::newRow ( "GContainer + padding" ) << false;
    }
    void reference ()
    {
        QFETCH ( bool, mp );
        auto       bytes = steps ( mp );
        const auto file  = write ( "grid.jpg", bytes );
        const auto photo = readPhoto ( file );
        QVERIFY2 ( photo.gain.valid (), qPrintable ( photo.error ) );
        QCOMPARE ( photo.image, QImage::fromData ( bytes, "JPEG" ) );
        QCOMPARE ( photo.gain.samples.size (), QSize ( 40, 8 ) );
        QCOMPARE ( photo.gain.samples.format (), QImage::Format_Grayscale8 );
        auto full = compose ( photo.gain, enabled, Output::ScRgb );
        auto half = compose ( photo.gain, enabled, Output::ScRgb, nullptr, 203, 203 * std::sqrt ( 8.f ) );
        auto sdr  = compose ( photo.gain, enabled );
        QCOMPARE ( full.format (), QImage::Format_RGBA16FPx4 );
        QCOMPARE ( half.size (), full.size () );
        QCOMPARE ( sdr.format (), QImage::Format_RGBA64 );
        // Independent double-precision references for gain codes 0,64,128,192,255.
        constexpr double sc[]      = { .273873, 1.289473, 2.341696, 3.676558, 5.333531 };
        constexpr double adapted[] = { .413592, .891917, 1.210357, 1.524983, 1.844679 };
        constexpr int    mapped[]  = { 23740, 48537, 57007, 60288, 61982 };
        for ( int i = 0; i < 5; ++i )
        {
            const int  x     = i * 16 + 8;
            const auto value = sdr.pixelColor ( x, 0 ).rgba64 ().red ();
            qInfo () << i << "scRGB" << channel ( full, x ) << "half" << channel ( half, x ) << "SDR" << value;
            QVERIFY ( std::abs ( channel ( full, x ) - sc[ i ] ) < .003 );
            QVERIFY ( std::abs ( channel ( half, x ) - adapted[ i ] ) < .002 );
            QVERIFY ( std::abs ( value - mapped[ i ] ) <= 4 );
        }
        QVERIFY ( channel ( full, 14 ) < channel ( full, 15 ) );
        QVERIFY ( channel ( full, 15 ) < channel ( full, 16 ) );
        QVERIFY ( channel ( full, 16 ) < channel ( full, 17 ) );
        QCOMPARE ( compose ( photo.gain, {} ), photo.image );
        const auto thumb = readPhoto ( file, true, 20 );
        QCOMPARE ( thumb.image.size (), QSize ( 20, 4 ) );
        QVERIFY ( !thumb.gain.valid () );
        std::atomic_bool stop = true;
        QVERIFY ( compose ( photo.gain, enabled, Output::Sdr, &stop ).isNull () );
        QCOMPARE ( photo.gain.cost ( photo.image ), photo.gain.samples.sizeInBytes () );
    }

    void appleReference ()
    {
        const auto    base   = gray ( { 112, 16 }, 128 );
        auto          map    = gray ( { 56, 8 }, 0, true );
        constexpr int code[] = { 0, 20, 21, 64, 128, 192, 255 };
        for ( int y = 0; y < 8; ++y )
            for ( int x = 0; x < 56; ++x )
                map.scanLine ( y )[ x ] = code[ x / 8 ];
        // Independent double-precision values for Rec.709 gain samples around
        // the knee. New XMP overrides the 8x headroom in the old MakerNote.
        constexpr double oldRef[]  = { .547746, .6145734, .6177058, .8492792, 1.5503242, 2.7250846, 4.3819682 };
        constexpr double newRef[]  = { .547746, .5814727, .5830535, .6999248, 1.0537305, 1.6466124, 2.4828138 };
        constexpr double limited[] = { .547746, .5572928, .5577403, .5908222, .6909715, .8587944, 1.095492 };
        constexpr int    mapped[]  = { 32896, 34689, 34771, 40214, 51922, 58307, 61174 };
        for ( bool recent : { false, true } )
        {
            const auto bytes =
                applePair ( base, map, recent ? appleXmp ( "4.532783" ) : appleXmp (), makerExif (), true );
            const auto  file  = write ( recent ? "new.jpg" : "old.jpg", bytes );
            const auto  photo = readPhoto ( file );
            const auto& gain  = photo.gain;
            QVERIFY ( gain.apple && gain.valid () );
            QCOMPARE ( photo.image, QImage::fromData ( bytes, "JPEG" ) );
            QCOMPARE ( compose ( gain, {} ), photo.image );
            QVERIFY ( !readPhoto ( file, true, 24 ).gain.valid () );
            QVERIFY ( std::abs ( gain.capacityMax - ( recent ? std::log2 ( 4.532783 ) : 3. ) ) < 1e-6 );
            const auto full    = compose ( gain, enabled, Output::ScRgb );
            const auto partial = compose ( gain, enabled, Output::ScRgb, nullptr, 203, 406 );
            const auto sdr     = compose ( gain, enabled );
            for ( int i = 0; i < 7; ++i )
            {
                const int x = 16 * i + 8;
                QVERIFY ( std::abs ( channel ( full, x ) - ( recent ? newRef : oldRef )[ i ] ) < .003 );
                QVERIFY ( std::abs ( channel ( partial, x ) - limited[ i ] ) < .001 );
                if ( !recent )
                    QVERIFY ( std::abs ( sdr.pixelColor ( x, 0 ).rgba64 ().red () - mapped[ i ] ) < 5 );
            }
        }
    }
    void appleMetadata ()
    {
        const auto base = gray ( { 80, 16 }, 128 );
        const auto map  = gray ( { 40, 8 }, 128, true );
        for (
            const auto& [ a, b, d, stops ] :
            { std::tuple{ 0, 1, 100, 1.6 },
                std::tuple{ 0, 1, 2, 1.5505 },
                std::tuple{ 1, 0, 1, 3.0 },
                std::tuple{ 1, 1, 1, 2.0 } }
        )
        {
            auto img = applePair ( base, map, appleXmp (), makerExif ( a, b, d, true ) );
            auto p   = readPhoto ( write ( "little.jpg", img ) );
            QVERIFY ( p.gain.apple && std::abs ( p.gain.capacityMax - stops ) < .00001 );
        }
        auto rotated = readPhoto ( write ( "rot.jpg", applePair ( base, map, appleXmp ( "4", true ), exif90 () ) ) );
        QVERIFY ( rotated.gain.apple );
        QCOMPARE ( rotated.gain.samples.size (), QSize ( 8, 40 ) );
        QCOMPARE ( rotated.image.size (), QSize ( 16, 80 ) );
        auto badOffset = makerExif ();
        badOffset.replace ( badOffset.size () - 24, 4, be32 ( 0xfffffff0 ) );
        auto wrongRole = appleXmp ( "2" );
        wrongRole.replace ( "hdrgainmap", "otherimage" );
        auto unknown = appleXmp ( "2" );
        unknown.replace ( "131072", "131073" );
        auto duplicate = appleXmp ( "2", true );
        duplicate.replace ( "p:AuxiliaryImageType", "a:HDRGainMapHeadroom" );
        auto      wrongBoundary = applePair ( base, map, appleXmp ( "2" ), {}, true );
        const int offset        = 10 + qFromBigEndian<quint32> ( wrongBoundary.constData () + 84 );
        wrongBoundary.insert ( offset, ' ' );
        wrongBoundary.replace ( 84, 4, be32 ( offset + 1 - 10 ) );
        for (
            const auto& bytes :
            { applePair ( base, map, appleXmp () ),
                applePair ( base, map, appleXmp (), makerExif ( 1, 0, 0 ) ),
                applePair ( base, map, appleXmp (), badOffset ),
                applePair ( base, map, appleXmp ( "NaN" ), makerExif () ),
                applePair ( base, map, appleXmp ( "1" ) ),
                applePair ( base, map, wrongRole ),
                applePair ( base, map, unknown ),
                applePair ( base, map, duplicate ),
                applePair ( base, gray ( { 40, 8 }, 128 ), appleXmp ( "2" ) ),
                applePair ( base, gray ( { 16, 16 }, 128, true ), appleXmp ( "2" ) ),
                wrongBoundary }
        )
        {
            const auto photo = readPhoto ( write ( "rejected.jpg", bytes ) );
            QVERIFY ( !photo.gain.valid () );
            QCOMPARE ( photo.image, QImage::fromData ( bytes, "JPEG" ) );
            QVERIFY ( !photo.image.isNull () );
        }
    }
    void rgbArrays ()
    {
        auto metadata = xmp (
            R"(g:HDRCapacityMax="3" g:OffsetSDR="0" g:OffsetHDR="0")",
            "<g:GainMapMax><rdf:Seq><rdf:li>1</rdf:li><rdf:li>2</rdf:li><rdf:li>3</rdf:li>"
            "</rdf:Seq></g:GainMapMax><g:Gamma>1</g:Gamma>"
        );
        auto bytes = pairJpeg ( gray ( { 16, 16 }, 128 ), gray ( { 8, 8 }, 255 ), metadata );
        auto p     = readPhoto ( write ( "rgb.jpg", bytes ) );
        QVERIFY ( p.gain.valid () );
        QCOMPARE ( p.gain.samples.format (), QImage::Format_RGB32 );
        const auto frame = compose ( p.gain, enabled, Output::ScRgb, nullptr, 80 );
        for ( int c = 0; c < 3; ++c )
            QVERIFY ( std::abs ( channel ( frame, 0, 0, c ) - .2158605001 * ( 2 << c ) ) < .001 );
        auto map = gray ( { 8, 8 }, 0 );
        map.fill ( qRgb ( 90, 160, 215 ) );
        p = readPhoto ( write ( "rgb-color.jpg", pairJpeg ( gray ( { 16, 16 }, 128 ), map, metadata ) ) );
        QVERIFY ( p.gain.valid () );
        const auto color   = compose ( p.gain, enabled, Output::ScRgb, nullptr, 80 );
        const int  codes[] = { 90, 160, 215 };
        for ( int c = 0; c < 3; ++c )
        {
            auto expected = .2158605001 * std::exp2 ( ( c + 1 ) * codes[ c ] / 255. );
            QVERIFY ( std::abs ( channel ( color, 0, 0, c ) - expected ) < .03 );
        }
    }
    void isoFirst_data ()
    {
        QTest::addColumn<bool> ( "common" );
        QTest::newRow ( "ISO 21496-1" ) << false;
        QTest::newRow ( "older shared divisor" ) << true;
    }
    void isoFirst ()
    {
        QFETCH ( bool, common );
        QByteArray payload ( 1, common ? 0x48 : 0x40 );
        if ( common )
            payload += be32 ( 100 );
        for ( int value : { 0, 200, -100, 200, 100, 0, 0 } )
        {
            payload += be32 ( quint32 ( value ) );
            if ( !common )
                payload += be32 ( 100 );
        }
        auto bytes = pairJpeg (
            gray ( { 24, 16 }, 255 ),
            gray ( { 12, 8 }, 255, true ),
            stepMeta () + iso ( payload ),
            true,
            false,
            true
        );
        auto p = readPhoto ( write ( "iso.jpeg", bytes ) );
        QVERIFY ( p.gain.valid () );
        QVERIFY ( p.gain.iso );
        QCOMPARE ( p.gain.channels[ 0 ].minimum, -1.f );
        QCOMPARE ( p.gain.channels[ 2 ].maximum, 2.f );
        auto full = compose ( p.gain, enabled, Output::ScRgb, nullptr, 160, 640 );
        auto half = compose ( p.gain, enabled, Output::ScRgb, nullptr, 160, 320 );
        auto unit = compose ( p.gain, enabled, Output::ScRgb, nullptr, 160, 160 );
        QCOMPARE ( channel ( full, 1 ), 8.f );
        QCOMPARE ( channel ( half, 1 ), 4.f );
        QCOMPARE ( channel ( unit, 1 ), 2.f );
    }
    void isoRgb ()
    {
        QByteArray payload ( 1, char ( 0xc0 ) );
        for ( int value : { 0, 300 } )
            payload += be32 ( value ) + be32 ( 100 );
        for ( int c = 1; c <= 3; ++c )
            for ( int value : { -100, c * 100, 100, -5, 1 } )
                payload += be32 ( quint32 ( value ) ) + be32 ( 100 );
        auto bytes =
            pairJpeg ( gray ( { 24, 16 }, 255 ), gray ( { 12, 8 }, 255, true ), iso ( payload ), true, false, true );
        auto p = readPhoto ( write ( "iso-rgb.jpeg", bytes ) );
        QVERIFY ( p.gain.valid () );
        QVERIFY ( p.gain.iso );
        auto native = compose ( p.gain, enabled, Output::ScRgb, nullptr, 80 );
        QVERIFY ( !native.isNull () );
        for ( int c = 0; c < 3; ++c )
            QVERIFY ( std::abs ( channel ( native, 0, 0, c ) - ( .95 * ( 2 << c ) - .01 ) ) < .003 );
    }
    void orientation ()
    {
        const auto file    = write ( "rotate.jpg", steps ( true, true ) );
        auto       upright = readPhoto ( file );
        auto       plain   = readPhoto ( file, true, 0, {}, false );
        QCOMPARE ( upright.image.size (), QSize ( 16, 80 ) );
        QCOMPARE ( upright.gain.samples.size (), QSize ( 8, 40 ) );
        QCOMPARE ( readPhoto ( file, true, 40 ).image.size (), QSize ( 8, 40 ) );
        QCOMPARE ( plain.image.size (), QSize ( 80, 16 ) );
        QCOMPARE ( plain.gain.samples.size (), QSize ( 40, 8 ) );
        auto a = compose ( upright.gain, enabled, Output::ScRgb );
        auto b = compose ( plain.gain, enabled, Output::ScRgb );
        for ( int x = 0; x < 80; ++x )
            QCOMPARE ( channel ( a, 5, x ), channel ( b, x ) );
        // Exif first is rotated by Qt itself. Verify the map never rotates twice.
        auto exifFirst = steps ( false, false );
        exifFirst.insert ( 2, exif90 () );
        auto qtRotation = readPhoto ( write ( "exif-first.jpg", exifFirst ) );
        QCOMPARE ( qtRotation.image, upright.image );
        QCOMPARE ( qtRotation.gain.samples, upright.gain.samples );
    }
    void displayP3 ()
    {
        auto base = gray ( { 32, 16 }, 128 );
        base.fill ( qRgb ( 255, 0, 0 ) );
        base.setColorSpace ( QColorSpace::DisplayP3 );
        auto bytes = pairJpeg (
            base,
            gray ( { 16, 8 }, 255, true ),
            xmp ( R"(g:GainMapMax="1" g:HDRCapacityMax="1" g:OffsetSDR="0" g:OffsetHDR="0")" )
        );
        auto file      = write ( "p3.jpg", bytes );
        auto photo     = readPhoto ( file );
        auto unmanaged = readPhoto ( file, false );
        QVERIFY ( photo.gain.valid () );
        QCOMPARE ( photo.gain.base.colorSpace ().primaries (), QColorSpace::Primaries::DciP3D65 );
        QCOMPARE ( compose ( photo.gain, {} ), photo.image );
        QCOMPARE ( compose ( unmanaged.gain, {} ), unmanaged.image );
        auto native = compose ( photo.gain, enabled, Output::ScRgb, nullptr, 80 );
        QCOMPARE ( native, compose ( unmanaged.gain, enabled, Output::ScRgb, nullptr, 80 ) );
        qInfo () << "P3 red in linear sRGB" << channel ( native, 0 ) << channel ( native, 0, 0, 1 )
                 << channel ( native, 0, 0, 2 );
        QVERIFY ( std::abs ( channel ( native, 0 ) - 2.44988f ) < .04f );
        QVERIFY ( std::abs ( channel ( native, 0, 0, 1 ) + .084114f ) < .005f );
        QVERIFY ( std::abs ( channel ( native, 0, 0, 2 ) + .039276f ) < .005f );
    }
    void damagedAndOrdinary ()
    {
        auto bytes   = steps ();
        auto plain   = jpeg ( gray ( { 80, 16 }, 128 ) );
        auto fake    = plain + plain;
        auto invalid = bytes;
        invalid.replace ( "g:Gamma=\"2\"", "g:Gamma=\"0\"" );
        auto reverse = pairJpeg (
            gray ( { 80, 16 }, 128 ),
            gray ( { 8, 8 }, 100, true ),
            xmp ( R"(g:GainMapMax="2" g:HDRCapacityMax="2" g:BaseRenditionIsHDR="True")" )
        );
        auto noCap = pairJpeg ( gray ( { 80, 16 }, 128 ), gray ( { 8, 8 }, 100, true ), xmp ( R"(g:GainMapMax="2")" ) );
        auto inverted = pairJpeg (
            gray ( { 80, 16 }, 128 ),
            gray ( { 8, 8 }, 100, true ),
            xmp ( R"(g:GainMapMin="4.643856" g:GainMapMax="1" g:HDRCapacityMax="2")" )
        );
        auto badIso = pairJpeg (
            gray ( { 80, 16 }, 128 ),
            gray ( { 8, 8 }, 100, true ),
            iso ( QByteArray ( 1, 0x40 ) + QByteArray ( 56, '\0' ) ),
            true,
            false,
            true
        );
        auto      badOffset = bytes;
        const int tiff      = badOffset.indexOf ( QByteArray ( "MPF\0", 4 ) ) + 4;
        badOffset.replace ( tiff + 50 + 16 + 8, 4, be32 ( 0xfffffff0 ) );
        auto unrelated = pairJpeg ( gray ( { 80, 16 }, 128 ), gray ( { 8, 8 }, 100, true ), {} );
        int  i         = 0;
        for (
            const auto& file :
            { plain, fake, invalid, reverse, noCap, inverted, badIso, badOffset, unrelated, bytes.chopped ( 18 ) }
        )
        {
            auto p = readPhoto ( write ( QString ( "broken-%1.jpg" ).arg ( i++ ), file ) );
            QVERIFY2 ( !p.gain.valid (), qPrintable ( QString::number ( i ) ) );
            QVERIFY ( !p.image.isNull () );
            QCOMPARE ( p.image, QImage::fromData ( file, "JPEG" ) );
        }
    }
    void archiveAndConversion_data ()
    {
        QTest::addColumn<bool> ( "apple" );
        QTest::newRow ( "Adobe" ) << false;
        QTest::newRow ( "Apple" ) << true;
    }
    void archiveAndConversion ()
    {
        QFETCH ( bool, apple );
        const auto file = write (
            "双向样例.jpg",
            apple ? applePair ( gray ( { 80, 16 }, 128 ), gray ( { 40, 8 }, 128, true ), appleXmp ( "4" ) ) : steps ()
        );
        Conversion options;
        options.destination = dir.path ();
        auto out            = convertOne ( file, options );
        QVERIFY2 ( out.error.isEmpty (), qPrintable ( out.error ) );
        QCOMPARE ( QImage ( out.path ).convertToFormat ( QImage::Format_RGB32 ), readPhoto ( file ).image );
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip is unavailable" );
        QProcess codec;
        codec.setWorkingDirectory ( dir.path () );
        const auto path = dir.filePath ( "archive.cbz" );
        codec.start ( codecPath (), { "a", "-tzip", path, file.label () } );
        QVERIFY ( codec.waitForFinished ( 10000 ) );
        QCOMPARE ( codec.exitCode (), 0 );
        auto archive = scan ( { path } );
        QCOMPARE ( archive.entries.size (), 1 );
        auto photo = readPhoto ( archive.entries.first () );
        QVERIFY2 ( photo.gain.valid (), qPrintable ( photo.error ) );
        QCOMPARE ( compose ( photo.gain, enabled ), compose ( readPhoto ( file ).gain, enabled ) );
    }

    void editor_data ()
    {
        archiveAndConversion_data ();
    }
    void editor ()
    {
        QFETCH ( bool, apple );
        auto base = gray ( { 768, 432 }, 128 );
        auto map  = gray ( { 192, 108 }, 0, true );
        for ( int y = 0; y < base.height (); ++y )
            for ( int x = 0; x < base.width (); ++x )
            {
                const auto f = ( x + .5 ) / base.width (), v = ( y + .5 ) / base.height ();
                const int  ramp          = qRound ( qBound ( 0., ( f - .03 ) / .94, 1. ) * 226 + 12 );
                auto       band          = y / 72;
                const int  colors[][ 3 ] = {
                    { 255, 174, 85 },
                    { 255, 91, 105 },
                    { 205, 127, 255 },
                    { 78, 156, 255 },
                    { 42, 216, 200 },
                    { 255, 255, 255 }
                };
                const auto c    = colors[ band ];
                auto       code = [ & ] ( int i )
                {
                    return y % 72 > 68 ? 12 : ramp * c[ i ] / 255;
                };
                base.setPixel ( x, y, qRgb ( code ( 0 ), code ( 1 ), code ( 2 ) ) );
                if ( !( x % 4 || y % 4 ) )
                    map.scanLine ( y / 4 )[ x / 4 ] = quint8 ( ( .2 + .8 * f ) * ( 1. - v * .4 ) * 255 );
            }
        auto entry = write (
            "preview.jpg",
            apple ? applePair ( base, map, appleXmp ( "4.532783" ) ) : pairJpeg ( base, map, stepMeta () )
        );
        Window window ( dir.filePath ( "view.ini" ) );
        window.show ();
        window.open ( { entry.path } );
        QTRY_VERIFY ( window.loaded () );
        auto canvas   = window.surface ();
        auto original = canvas->displayed ();
        for ( int pass = 0; pass < 3; ++pass )
        {
            window.activateWindow ();
            canvas->setFocus ();
            QTRY_VERIFY ( window.isActiveWindow () );
            QTimer driver, timeout;
            timeout.setSingleShot ( true );
            bool ok = false;
            connect (
                &timeout,
                &QTimer::timeout,
                &driver,
                [ & ]
                {
                    ok = false;
                    if ( auto dialog = qApp->activeModalWidget () )
                        dialog->close ();
                }
            );
            connect (
                &driver,
                &QTimer::timeout,
                &driver,
                [ & ]
                {
                    auto dialog = qApp->activeModalWidget ();
                    if ( !dialog || ok )
                        return;
                    auto gain     = dialog->findChild<QCheckBox*> ( "hdrGain" );
                    auto exposure = dialog->findChild<QSlider*> ( "hdrExposure" );
                    auto apply    = dialog->findChild<QPushButton*> ( "hdrApply" );
                    auto reset    = dialog->findChild<QPushButton*> ( "hdrReset" );
                    auto info     = dialog->findChild<QLabel*> ( "hdrGainInfo" );
                    if ( !gain || !exposure || !apply || !reset || !info )
                    {
                        dialog->close ();
                        return;
                    }
                    ok = gain->isChecked () && info->text ().contains ( "192 × 108" )
                      && info->text ().contains ( apple ? "Apple HDRGainMap" : "XMP" )
                      && exposure->value () == ( pass ? 6 : 0 );
#ifdef Q_OS_WIN
                    if ( pass == 1 )
                    {
                        auto display = dialog->findChild<QLabel*> ( "hdrDisplayInfo" );
                        driver.stop ();
                        // Cross the compact breakpoint before requesting the
                        // minimum size, as when dragging the bottom edge.
                        if ( dialog->height () > 540 )
                            dialog->resize ( 680, 540 );
                        ok &= QTest::qWaitFor (
                            [ & ]
                            {
                                return dialog->minimumSizeHint ().height () <= 500;
                            },
                            800
                        );
                        dialog->resize ( 680, 500 );
                        ok &= display
                           && QTest::qWaitFor (
                               [ & ]
                               {
                                   return dialog->height () == 500
                                       && display->height () >= display->heightForWidth ( display->width () );
                               },
                               800
                           );
                    }
#endif
                    if ( !pass )
                    {
                        const auto shots = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
                        if ( !shots.isEmpty () )
                            ok &= dialog->grab ().save (
                                QDir ( shots ).filePath ( apple ? "apple-editor.png" : "gain-editor.png" )
                            );
                        QTest::mouseClick ( gain, Qt::LeftButton );
                        ok &= !gain->isChecked () && !exposure->isEnabled ();
                        QTest::mouseClick ( gain, Qt::LeftButton );
                        ok &= gain->isChecked () && exposure->isEnabled ();
                        exposure->setValue ( 6 );
                    }
                    else
                    {
                        QTest::mouseClick ( reset, Qt::LeftButton );
                        ok &= !gain->isChecked () && !exposure->isEnabled ();
                    }
                    if ( pass == 1 )
                        QTest::keyClick ( dialog, Qt::Key_Escape );
                    else
                        QTest::mouseClick ( apply, Qt::LeftButton );
                }
            );
            driver.start ( 320 );
            timeout.start ( 8000 );
            QTest::keyClick ( canvas, Qt::Key_H, Qt::AltModifier );
            driver.stop ();
            timeout.stop ();
            QVERIFY ( ok );
            if ( pass < 2 )
                QCOMPARE ( canvas->displayed (), compose ( readPhoto ( entry ).gain, { 203, 6, true } ) );
            else
                QCOMPARE ( canvas->displayed (), original );
        }
        window.close ();
    }
};
} // namespace view::hdr
QTEST_MAIN ( view::hdr::GainMapTest )
#include "test_gainmap.moc"
