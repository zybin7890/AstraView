// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "gainmap.h"

#include <cmath>
#include <QBuffer>
#include <QColorSpace>
#include <QImageReader>
#include <QMap>
#include <QtEndian>
#include <QTransform>
#include <QXmlStreamReader>

namespace view::hdr
{
namespace
{
// Android Ultra HDR v1.1. Only inspect bounded JPEG application segments before SOS.
// An EXIF thumbnail, XMP text containing a URL or an unrelated MPO is not a gain map.
constexpr auto hdrNs       = u"http://ns.adobe.com/hdr-gain-map/1.0/";
constexpr auto containerNs = u"http://ns.google.com/photos/1.0/container/";
constexpr auto itemNs      = u"http://ns.google.com/photos/1.0/container/item/";
constexpr auto rdfNs       = u"http://www.w3.org/1999/02/22-rdf-syntax-ns#";
struct Headers
{
    QByteArrayView xmp, iso, mpf, apple, exif;
    qsizetype      tiffStart = 0, scanStart = 0;
};
Headers headers ( QByteArrayView bytes )
{
    Headers result;
    if ( !bytes.startsWith ( "\xff\xd8" ) )
        return {};
    constexpr char xmp[] = "http://ns.adobe.com/xap/1.0/";
    constexpr char iso[] = "urn:iso:std:iso:ts:21496:-1";
    for ( qsizetype pos = 2; pos + 4 <= bytes.size (); )
    {
        if ( quint8 ( bytes[ pos ] ) != 0xff )
            return {};
        while ( pos < bytes.size () && quint8 ( bytes[ pos ] ) == 0xff )
            ++pos;
        if ( pos + 3 > bytes.size () )
            break;
        const auto marker = quint8 ( bytes[ pos++ ] );
        if ( marker == 0xd9 )
            break;
        const auto size = qFromBigEndian<quint16> ( bytes.data () + pos );
        if ( size < 2 || pos + size > bytes.size () )
            break;
        if ( marker == 0xda )
        {
            result.scanStart = pos + size;
            break;
        }
        const auto part = bytes.sliced ( pos + 2, size - 2 );
        if ( marker == 0xe1 && part.startsWith ( QByteArrayView ( xmp, sizeof ( xmp ) ) ) )
        {
            if ( part.contains ( "http://ns.adobe.com/hdr-gain-map/1.0/" ) )
                result.xmp = part.sliced ( sizeof ( xmp ) );
            if ( part.contains ( "http://ns.apple.com/HDRGainMap/1.0/" ) )
                result.apple = part.sliced ( sizeof ( xmp ) );
        }
        else if ( marker == 0xe1 && part.startsWith ( QByteArrayView ( "Exif\0\0", 6 ) ) )
            result.exif = part.sliced ( 6 );
        else if ( marker == 0xe2 && part.startsWith ( QByteArrayView ( iso, sizeof ( iso ) ) ) )
        {
            result.iso = part.sliced ( sizeof ( iso ) );
        }
        else if ( marker == 0xe2 && part.startsWith ( QByteArrayView ( "MPF\0", 4 ) ) )
        {
            result.mpf       = part.sliced ( 4 );
            result.tiffStart = pos + 6;
        }
        pos += size;
    }
    return result;
}

// Apple iOS MakerNote is a big-endian directory even inside little-endian
// Exif. Its offsets start at the MakerNote signature, not at the outer TIFF.
// Only follow IFD0 -> ExifIFD -> MakerNote. Missing rationals are not zero.
float appleStops ( QByteArrayView tiff )
{
    if ( tiff.size () < 8 || !( tiff.startsWith ( "II" ) || tiff.startsWith ( "MM" ) ) )
        return 0;
    bool       le  = tiff.startsWith ( "II" );
    const auto u16 = [ & ] ( qsizetype p )
    {
        return le ? qFromLittleEndian<quint16> ( tiff.data () + p ) : qFromBigEndian<quint16> ( tiff.data () + p );
    };
    const auto u32 = [ & ] ( qsizetype p )
    {
        return le ? qFromLittleEndian<quint32> ( tiff.data () + p ) : qFromBigEndian<quint32> ( tiff.data () + p );
    };
    const auto field = [ & ] ( qint64 dir, int id, int type ) -> qsizetype
    {
        if ( dir < 8 || dir > tiff.size () - 2 )
            return 0;
        int count = u16 ( dir );
        if ( dir + 2 + 12 * count + 4 > tiff.size () )
            return 0;
        qsizetype hit = 0;
        for ( int i = 0; i < count; ++i )
        {
            const auto p = dir + 2 + 12 * i;
            if ( u16 ( p ) == id )
            {
                if ( hit || u16 ( p + 2 ) != type || ( type != 7 && u32 ( p + 4 ) != 1 ) )
                    return 0;
                hit = p;
            }
        }
        return hit;
    };
    const auto exif  = u16 ( 2 ) == 42 ? field ( u32 ( 4 ), 0x8769, 4 ) : 0;
    const auto maker = exif ? field ( u32 ( exif + 8 ), 0x927c, 7 ) : 0;
    if ( !maker )
        return 0;
    const qint64 pos = u32 ( maker + 8 ), length = u32 ( maker + 4 );
    if ( pos + length > tiff.size () )
        return 0;
    tiff = tiff.sliced ( pos, length );
    if ( !tiff.startsWith ( QByteArrayView ( "Apple iOS\0\0\1MM", 14 ) ) )
        return 0;
    le                  = false;
    const auto rational = [ & ] ( int tag, double& value )
    {
        const auto p = field ( 14, tag, 10 );
        if ( !p )
            return false;
        const qint64 offset = u32 ( p + 8 );
        if ( offset < 16 + 12 * u16 ( 14 ) + 4 || offset + 8 > tiff.size () )
            return false;
        const auto divisor = qint32 ( u32 ( offset + 4 ) );
        if ( divisor <= 0 )
            return false;
        value = double ( qint32 ( u32 ( offset ) ) ) / divisor;
        return true;
    };
    double a, b;
    if ( !rational ( 33, a ) || !rational ( 48, b ) )
        return 0;
    // https://developer.apple.com/documentation/appkit/applying-apple-hdr-effect-to-your-photos
    if ( a < 1 )
        return float ( b <= .01 ? 1.8 - 20 * b : 1.601 - .101 * b );
    return float ( b <= .01 ? 3 - 70 * b : 2.303 - .303 * b );
}

bool fromApple ( QByteArrayView data, QByteArrayView exif, GainMap& map )
{
    constexpr auto appleNs = u"http://ns.apple.com/HDRGainMap/1.0/";
    constexpr auto infoNs  = u"http://ns.apple.com/pixeldatainfo/1.0/";
    while ( data.endsWith ( '\0' ) )
        data.chop ( 1 );
    QXmlStreamReader xml ( QByteArray::fromRawData ( data.data (), data.size () ) );
    xml.setEntityExpansionLimit ( 64 );
    QString    type, version, ratio;
    const auto field = [ & ] ( QStringView ns, QStringView name ) -> QString*
    {
        if ( ns == infoNs && name == u"AuxiliaryImageType" )
            return &type;
        if ( ns == appleNs && name == u"HDRGainMapVersion" )
            return &version;
        if ( ns == appleNs && name == u"HDRGainMapHeadroom" )
            return &ratio;
        return nullptr;
    };
    // JPEG carries the role and version in one RDF description. HEIC has
    // already identified the role via auxC, but a conflicting XMP is invalid.
    while ( !xml.atEnd () )
    {
        const auto token = xml.readNext ();
        if ( token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference )
            return false;
        if ( !xml.isStartElement () || xml.namespaceUri () != rdfNs || xml.name () != u"Description" )
            continue;
        const bool found = !version.isEmpty ();
        for ( const auto& a : xml.attributes () )
            if ( auto dst = field ( a.namespaceUri (), a.name () ) )
            {
                if ( found || !dst->isEmpty () || a.value ().trimmed ().isEmpty () )
                    return false;
                *dst = a.value ().trimmed ().toString ();
            }
        while ( xml.readNextStartElement () )
        {
            if ( auto dst = field ( xml.namespaceUri (), xml.name () ) )
            {
                if ( found || !dst->isEmpty () )
                    return false;
                *dst = xml.readElementText ().trimmed ();
                if ( dst->isEmpty () )
                    return false;
            }
            else
                xml.skipCurrentElement ();
        }
        if ( version.isEmpty () && ( !type.isEmpty () || !ratio.isEmpty () ) )
            return false;
    }
    if ( xml.hasError () || ( !map.heic && type.isEmpty () )
         || ( !type.isEmpty () && type != "urn:com:apple:photo:2020:aux:hdrgainmap" ) )
        return false;
    if ( version == "131072" )
    {
        bool       ok;
        const auto headroom = ratio.toFloat ( &ok );
        if ( !ok || !std::isfinite ( headroom ) || headroom <= 1 )
            return false;
        map.capacityMax = std::log2 ( headroom );
    }
    else if ( version == "65536" && ratio.isEmpty () )
        map.capacityMax = appleStops ( exif );
    else
        return false;
    if ( !( map.capacityMax > 0 && map.capacityMax <= 32 ) )
        return false;
    map.apple = true;
    map.channels.fill ( { 0, map.capacityMax, 1, 0, 0 } );
    return true;
}

struct Span
{
    qint64 start, length;
    bool   verifyAppleBoundary = false;
};
QList<Span> mpEntries ( const Headers& primary )
{
    const auto b = primary.mpf;
    if ( b.size () < 8 )
        return {};
    const bool le = b.startsWith ( "II" );
    if ( !le && !b.startsWith ( "MM" ) )
        return {};
    auto u16 = [ & ] ( qint64 i )
    {
        return le ? qFromLittleEndian<quint16> ( b.data () + i ) : qFromBigEndian<quint16> ( b.data () + i );
    };
    auto u32 = [ & ] ( qint64 i )
    {
        return le ? qFromLittleEndian<quint32> ( b.data () + i ) : qFromBigEndian<quint32> ( b.data () + i );
    };
    const qint64 ifd = u32 ( 4 );
    if ( u16 ( 2 ) != 42 || ifd < 8 || ifd + 2 > b.size () )
        return {};
    const auto count = u16 ( ifd );
    if ( ifd + 2 + 12 * count > b.size () )
        return {};
    QList<Span> spans;
    for ( int i = 0; i < count; ++i )
    {
        const auto tag = ifd + 2 + 12 * i;
        if ( u16 ( tag ) != 0xb002 || u16 ( tag + 2 ) != 7 )
            continue;
        const qint64 length = u32 ( tag + 4 ), start = u32 ( tag + 8 );
        if ( length % 16 || length < 32 || length > 16 * 16 || start + length > b.size () )
            return {};
        const qint64 firstSize = u32 ( start + 4 );
        for ( auto entry = start + 16; entry < start + length; entry += 16 )
        {
            const qint64 offset = primary.tiffStart + u32 ( entry + 8 );
            // Public Apple test files can retain a stale first-image length.
            // Use the actual MP offset only after a complete primary SOS and
            // verify the adjacent EOI/SOI boundary and Apple role below.
            const bool overlap = offset < firstSize;
            if ( offset > primary.tiffStart + b.size ()
                 && ( !overlap || ( primary.scanStart && offset >= primary.scanStart + 2 ) ) )
                spans.append ( { offset, u32 ( entry + 4 ), overlap } );
        }
        break;
    }
    return spans;
}

// RDF permits scalar attributes, scalar elements and ordered arrays of one or three values.
using Fields = QMap<QString, QStringList>;
struct Packet
{
    Fields                      values;
    QList<QXmlStreamAttributes> items;
};
QStringList propertyValues ( QXmlStreamReader& xml )
{
    QString     text;
    QStringList result;
    while ( !xml.atEnd () )
    {
        const auto token = xml.readNext ();
        if ( token == QXmlStreamReader::EndElement )
            break;
        if ( token == QXmlStreamReader::Characters )
            text += xml.text ();
        if ( token != QXmlStreamReader::StartElement )
            continue;
        if ( xml.namespaceUri () != rdfNs || xml.name () != u"Seq" || !result.isEmpty () )
            return {};
        while ( xml.readNextStartElement () )
        {
            if ( xml.namespaceUri () != rdfNs || xml.name () != u"li" || result.size () >= 3 )
                return {};
            result.append ( xml.readElementText ().trimmed () );
        }
    }
    if ( !text.trimmed ().isEmpty () )
    {
        if ( !result.isEmpty () )
            return {};
        result.append ( text.trimmed () );
    }
    return result;
}
Packet parseXmp ( QByteArrayView data )
{
    Packet packet;
    while ( data.endsWith ( '\0' ) )
        data.chop ( 1 );
    QXmlStreamReader xml ( QByteArray::fromRawData ( data.data (), data.size () ) );
    xml.setEntityExpansionLimit ( 64 );
    while ( !xml.atEnd () )
    {
        const auto token = xml.readNext ();
        if ( token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference )
            return {};
        if ( !xml.isStartElement () )
            continue;
        if ( xml.namespaceUri () == containerNs && xml.name () == u"Item" )
        {
            if ( packet.items.size () >= 32 )
                return {};
            packet.items.append ( xml.attributes () );
        }
        for ( const auto& a : xml.attributes () )
            if ( a.namespaceUri () == hdrNs )
            {
                const auto key = a.name ().toString ();
                if ( packet.values.contains ( key ) )
                    return {};
                packet.values.insert ( key, { a.value ().trimmed ().toString () } );
            }
        if ( xml.namespaceUri () == hdrNs )
        {
            const auto key = xml.name ().toString ();
            if ( packet.values.contains ( key ) )
                return {};
            auto values = propertyValues ( xml );
            if ( values.isEmpty () )
                return {};
            packet.values.insert ( key, std::move ( values ) );
        }
    }
    if ( xml.hasError () || packet.values.value ( "Version" ) != QStringList{ "1.0" } )
        return {};
    return packet;
}

// A complete GContainer directory describes every item and padding byte after the primary.
// Derive the primary end from those lengths, then verify its EOI instead of scanning entropy.
Span containerEntry ( QIODevice& device, const Packet& packet )
{
    qint64 total = 0;
    Span   map{ -1, 0 };
    for ( int i = 0; i < packet.items.size (); ++i )
    {
        const auto& item = packet.items.at ( i );
        const auto  type = item.value ( itemNs, u"Semantic" );
        if ( type.isEmpty () || ( type == u"Primary" ) != ( i == 0 ) )
            return {};
        const auto bytes = item.value ( itemNs, u"Length" ), padding = item.value ( itemNs, u"Padding" );
        bool       ok;
        auto       length = bytes.toUInt ( &ok );
        if ( i && !ok )
            return {};
        if ( type == u"GainMap" )
        {
            if ( map.start >= 0 || !length || item.value ( itemNs, u"Mime" ) != u"image/jpeg" )
                return {};
            map = { total, length };
        }
        if ( i )
            total += length;
        if ( !padding.isNull () )
        {
            total += padding.toUInt ( &ok );
            if ( !ok )
                return {};
        }
    }
    const auto end = device.size () - total;
    if ( map.start < 0 || end < 4 || !device.seek ( end - 2 ) || device.read ( 2 ) != "\xff\xd9" )
        return {};
    return { end + map.start, map.length };
}

bool fromXmp ( const Fields& fields, GainMap& map )
{
    if ( fields.isEmpty () )
        return false;
    const auto base = fields.value ( "BaseRenditionIsHDR", { "False" } );
    if ( base.size () != 1 || base[ 0 ].compare ( "False", Qt::CaseInsensitive ) != 0 )
        return false;
    auto number = [ & ] ( const char* name, float& value, int channel = -1, bool required = false )
    {
        const auto it = fields.constFind ( QString::fromLatin1 ( name ) );
        if ( it == fields.cend () )
            return !required;
        if ( it->size () != 1 && ( channel < 0 || it->size () != 3 ) )
            return false;
        bool ok;
        value = it->at ( it->size () == 1 ? 0 : channel ).toFloat ( &ok );
        return ok && std::isfinite ( value );
    };
    if ( !number ( "HDRCapacityMin", map.capacityMin ) || !number ( "HDRCapacityMax", map.capacityMax, -1, true ) )
        return false;
    for ( int i = 0; i < 3; ++i )
    {
        auto& c = map.channels[ i ];
        if ( !number ( "GainMapMin", c.minimum, i ) || !number ( "GainMapMax", c.maximum, i, true )
             || !number ( "Gamma", c.gamma, i ) || !number ( "OffsetSDR", c.sdrOffset, i )
             || !number ( "OffsetHDR", c.hdrOffset, i ) )
            return false;
    }
    return true;
}

// ISO 21496-1 APP2 payload, big-endian rationals. Accept the older common-denominator
// encoding produced by some Android encoders, but never reverse an HDR base as SDR.
bool fromIso ( QByteArrayView data, GainMap& map )
{
    if ( data.size () < 5 || qFromBigEndian<quint16> ( data.data () ) != 0 )
        return false;
    const auto flags = quint8 ( data[ 4 ] );
    if ( flags & ~0xc8 )
        return false;
    const int  count  = ( flags & 0x80 ) ? 3 : 1;
    const bool shared = flags & 8;
    const int  values = 2 + count * 5;
    if ( data.size () < 5 + ( shared ? 4 + values * 4 : values * 8 ) )
        return false;
    map.iso          = true;
    map.useBaseColor = flags & 0x40;
    qsizetype pos    = 5;
    auto      take   = [ & ]
    {
        pos += 4;
        return qFromBigEndian<quint32> ( data.data () + pos - 4 );
    };
    const auto common   = shared ? take () : 0;
    bool       valid    = true;
    auto       fraction = [ & ] ( bool signedValue = false )
    {
        auto n = take (), d = shared ? common : take ();
        if ( !d )
        {
            valid = false;
            return 0.f;
        }
        return ( signedValue ? float ( qint32 ( n ) ) : float ( n ) ) / d;
    };
    map.capacityMin = fraction ();
    map.capacityMax = fraction ();
    for ( int i = 0; i < count; ++i )
    {
        auto& c     = map.channels[ i ];
        c.minimum   = fraction ( true );
        c.maximum   = fraction ( true );
        c.gamma     = fraction ();
        c.sdrOffset = fraction ( true );
        c.hdrOffset = fraction ( true );
    }
    if ( count == 1 )
        map.channels[ 1 ] = map.channels[ 2 ] = map.channels[ 0 ];
    return valid;
}
bool validMetadata ( const GainMap& map )
{
    if ( map.capacityMin < 0 || map.capacityMax <= map.capacityMin || map.capacityMax > 32 )
        return false;
    const float offsetFloor = map.iso ? -32.f : 0.f;
    for ( const auto& c : map.channels )
        if ( c.minimum > c.maximum || c.minimum < -32 || c.maximum > 32 || !( c.gamma > 0 ) || c.sdrOffset < offsetFloor
             || c.hdrOffset < offsetFloor || c.sdrOffset > 32 || c.hdrOffset > 32 )
            return false;
    return true;
}

bool rgbSpace ( const QColorSpace& space )
{
    using Transfer = QColorSpace::TransferFunction;
    return space.colorModel () == QColorSpace::ColorModel::Rgb
        && space.transformModel () == QColorSpace::TransformModel::ThreeComponentMatrix
        && space.transferFunction () != Transfer::St2084 && space.transferFunction () != Transfer::Hlg;
}
} // namespace

#ifdef ASTRA_VIEW_HEIF_GAIN
GainMap heifMetadata ( QByteArrayView xmp, QByteArrayView exif )
{
    GainMap map;
    map.heic = true;
    if ( !fromApple ( xmp, exif, map ) || !validMetadata ( map ) )
        return {};
    return map;
}

void attachHeifSamples ( GainMap& map, QImage samples, const QImage& base, const QTransform& orientation )
{
    if ( !orientation.isIdentity () )
        samples = samples.transformed ( orientation );
    if ( samples.isNull () || samples.format () != QImage::Format_Grayscale8
         || qAbs ( 2LL * samples.width () - base.width () ) > 1 || qAbs ( 2LL * samples.height () - base.height () ) > 1
         || ( base.colorSpace ().isValid () && !rgbSpace ( base.colorSpace () ) ) )
    {
        map = {};
        return;
    }
    map.base    = base;
    map.samples = std::move ( samples );
}
#endif

GainMap readGainMap (
    QIODevice&              device,
    QByteArrayView          header,
    const QImage&           base,
    const QTransform&       orientation,
    const std::atomic_bool* cancel
)
{
    const auto stopped = [ & ]
    {
        return cancel && cancel->load ( std::memory_order_relaxed );
    };
    if ( stopped () || base.isNull () || device.isSequential ()
         || qint64 ( base.width () ) * base.height () > ( 64LL << 20 )
         || ( base.colorSpace ().isValid () && !rgbSpace ( base.colorSpace () ) ) )
        return {};
    const auto primary    = headers ( header );
    auto       candidates = mpEntries ( primary );
    if ( !primary.xmp.isEmpty () )
    {
        const auto packet = parseXmp ( primary.xmp );
        if ( packet.values.isEmpty () && primary.iso.isEmpty () )
            return {};
        if ( auto span = containerEntry ( device, packet ); span.length > 0 )
            candidates.prepend ( span );
    }
    // Inspect a bounded number of small APP prefixes before reading any secondary payload.
    for ( const auto& span : candidates )
    {
        if ( stopped () )
            return {};
        if ( span.length < 4 || span.length > ( 64LL << 20 ) || span.start < 2
             || span.start + span.length > device.size () )
            continue;
        if ( span.verifyAppleBoundary && ( !device.seek ( span.start - 2 ) || device.read ( 2 ) != "\xff\xd9" ) )
            continue;
        if ( !device.seek ( span.start ) )
            continue;
        const auto prefix    = device.peek ( qMin<qint64> ( span.length, 512 * 1024 ) );
        const auto secondary = headers ( prefix );
        GainMap    map;
        if ( !secondary.iso.isEmpty () )
        {
            if ( !fromIso ( secondary.iso, map ) )
                continue;
        }
        else if ( !secondary.xmp.isEmpty () )
        {
            if ( !fromXmp ( parseXmp ( secondary.xmp ).values, map ) )
                continue;
        }
        else if ( secondary.apple.isEmpty () || !fromApple ( secondary.apple, primary.exif, map ) )
            continue;
        if ( ( span.verifyAppleBoundary && !map.apple ) || !validMetadata ( map ) )
            continue;
        auto bytes = device.read ( span.length );
        if ( bytes.size () != span.length || !bytes.endsWith ( "\xff\xd9" ) || stopped () )
            return {};
        QBuffer buffer ( &bytes );
        buffer.open ( QIODevice::ReadOnly );
        QImageReader reader ( &buffer, "jpeg" );
        reader.setAutoDetectImageFormat ( false );
        reader.setAutoTransform ( false ); // apply the primary's orientation once, never the gain map's EXIF
        const auto size = reader.size ();
        if ( size.isEmpty () || qint64 ( size.width () ) * size.height () > ( 32LL << 20 ) )
            return {};
        auto samples = reader.read ();
        if ( samples.isNull () || stopped () )
            return {};
        if ( !map.useBaseColor && samples.colorSpace ().isValid () && !rgbSpace ( samples.colorSpace () ) )
            return {};
        if ( samples.format () != QImage::Format_Grayscale8 && samples.format () != QImage::Format_RGB32 )
            samples = samples.convertToFormat ( QImage::Format_RGB32 );
        if ( !orientation.isIdentity () )
            samples = samples.transformed ( orientation );
        if ( samples.isNull () || stopped () )
            return {};
        if ( map.apple )
        {
            // Permit one pixel of rounding when the primary has odd dimensions.
            const auto delta =
                qint64 ( samples.width () ) * base.height () - qint64 ( samples.height () ) * base.width ();
            if ( samples.format () != QImage::Format_Grayscale8 || samples.width () > base.width ()
                 || samples.height () > base.height () || qAbs ( delta ) > qMax ( base.width (), base.height () ) )
                continue;
        }
        map.samples = std::move ( samples );
        map.base    = base;
        return map;
    }
    return {};
}
QString GainMap::description () const
{
    return QString ( "%1 · %2 × %3 · %4" )
        .arg (
            iso     ? "ISO 21496-1"
            : apple ? "Apple HDRGainMap"
                    : "XMP"
        )
        .arg ( samples.width () )
        .arg ( samples.height () )
        .arg ( samples.format () == QImage::Format_Grayscale8 ? "单通道" : "RGB" );
}
qsizetype GainMap::cost ( const QImage& displayed ) const
{
    if ( !valid () )
        return 0;
    auto bytes = samples.sizeInBytes ();
    if ( base.cacheKey () != displayed.cacheKey () )
        bytes += base.sizeInBytes ();
    if ( sdr.cacheKey () != displayed.cacheKey () && sdr.cacheKey () != base.cacheKey () )
        bytes += sdr.sizeInBytes ();
    return bytes;
}
} // namespace view::hdr
