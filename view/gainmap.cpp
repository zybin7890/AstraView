// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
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
    QByteArrayView xmp, iso, mpf;
    qsizetype      tiffStart = 0;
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
        if ( marker == 0xda || marker == 0xd9 )
            break;
        const auto size = qFromBigEndian<quint16> ( bytes.data () + pos );
        if ( size < 2 || pos + size > bytes.size () )
            break;
        const auto part = bytes.sliced ( pos + 2, size - 2 );
        if ( marker == 0xe1 && part.startsWith ( QByteArrayView ( xmp, sizeof ( xmp ) ) ) )
        {
            if ( part.contains ( "http://ns.adobe.com/hdr-gain-map/1.0/" ) )
                result.xmp = part.sliced ( sizeof ( xmp ) );
        }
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

struct Span
{
    qint64 start, length;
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
            if ( offset >= firstSize && offset > primary.tiffStart + b.size () )
                spans.append ( { offset, u32 ( entry + 4 ) } );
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
             || span.start + span.length > device.size () || !device.seek ( span.start ) )
            continue;
        const auto prefix    = device.peek ( qMin<qint64> ( span.length, 512 * 1024 ) );
        const auto secondary = headers ( prefix );
        GainMap    map;
        if ( !secondary.iso.isEmpty () )
        {
            if ( !fromIso ( secondary.iso, map ) )
                continue;
        }
        else if ( secondary.xmp.isEmpty () || !fromXmp ( parseXmp ( secondary.xmp ).values, map ) )
            continue;
        if ( !validMetadata ( map ) )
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
        map.samples = std::move ( samples );
        map.base    = base;
        return map;
    }
    return {};
}
QString GainMap::description () const
{
    return QString ( "%1 · %2 × %3 · %4" )
        .arg ( iso ? "ISO 21496-1" : "XMP" )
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
