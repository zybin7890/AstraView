#include "source.h"

#include <cmath>
#include <optional>
#include <QByteArrayView>
#include <QStringConverter>
#include <QtEndian>

namespace view
{
namespace
{
using Bytes  = QByteArrayView;
using Offset = qsizetype;

Bytes tiffHeader ( Bytes data )
{
    constexpr char marker[] = "Exif\0\0";
    if ( data.startsWith ( "II" ) || data.startsWith ( "MM" ) )
        return data;
    if ( data.startsWith ( "\xff\xd8" ) )
    {
        Offset p = 2;
        while ( p + 4 <= data.size () && uchar ( data[ p ] ) == 0xff )
        {
            const auto kind = uchar ( data[ p + 1 ] );
            if ( kind == 0xda || kind == 0xd9 )
                break;
            const int len = qFromBigEndian<quint16> ( data.data () + p + 2 );
            if ( len < 2 || p + 2 + len > data.size () )
                break;
            const Bytes segment = data.sliced ( p + 4, len - 2 );
            if ( kind == 0xe1 && segment.startsWith ( Bytes ( marker, 6 ) ) )
                return segment.sliced ( 6 );
            p += 2 + len;
        }
    }
    if ( data.size () >= 12 && data.startsWith ( "RIFF" ) && data.sliced ( 8, 4 ) == "WEBP" )
    {
        for ( Offset p = 12; p + 8 <= data.size (); )
        {
            const Offset len = qFromLittleEndian<quint32> ( data.data () + p + 4 );
            if ( len > data.size () - p - 8 )
                break;
            if ( data.sliced ( p, 4 ) == "EXIF" )
            {
                auto tag = data.sliced ( p + 8, len );
                return tag.startsWith ( Bytes ( marker, 6 ) ) ? tag.sliced ( 6 ) : tag;
            }
            p += 8 + len + len % 2;
        }
    }
    if ( data.startsWith ( "\x89PNG\r\n\x1a\n" ) )
    {
        for ( Offset p = 8; p + 12 <= data.size (); )
        {
            const Offset len = qFromBigEndian<quint32> ( data.data () + p );
            if ( len > data.size () - p - 12 )
                break;
            if ( data.sliced ( p + 4, 4 ) == "eXIf" )
                return data.sliced ( p + 8, len );
            p += 12 + len;
        }
    }
    return {};
}

class Tiff
{
    Bytes bytes;
    bool  le;
    template <typename T>
    T at ( Offset p ) const
    {
        if ( p < 0 || p > bytes.size () - Offset ( sizeof ( T ) ) )
            return {};
        return le ? qFromLittleEndian<T> ( bytes.data () + p ) : qFromBigEndian<T> ( bytes.data () + p );
    }
    double rational ( Offset p, bool sign = false ) const
    {
        auto n = sign ? double ( at<qint32> ( p ) ) : double ( at<quint32> ( p ) );
        auto d = sign ? double ( at<qint32> ( p + 4 ) ) : double ( at<quint32> ( p + 4 ) );
        return d ? n / d : 0;
    }
    Offset tag ( Offset base, quint16 id, quint16 type, quint32 length ) const
    {
        if ( base < 8 || base > bytes.size () - 2 )
            return 0;
        const int count = at<quint16> ( base );
        if ( count > 1024 || base + 2 + count * 12 + 4 > bytes.size () )
            return 0;
        Offset value = 0;
        for ( int i = 0; i < count; ++i )
        {
            const Offset p = base + 2 + i * 12;
            if ( at<quint16> ( p ) != id )
                continue;
            if ( value || at<quint16> ( p + 2 ) != type || at<quint32> ( p + 4 ) != length )
                return 0;
            value = p + 8;
        }
        return value;
    }
    QString coordinate ( Offset gps, quint16 id, char positive, char negative, int limit ) const
    {
        const Offset ref  = tag ( gps, id, 2, 2 );
        const Offset data = tag ( gps, id + 1, 5, 3 );
        if ( !ref || !data || bytes[ ref + 1 ] || ( bytes[ ref ] != positive && bytes[ ref ] != negative ) )
            return {};
        const Offset p = at<quint32> ( data );
        if ( p < 8 || p > bytes.size () - 24 || !at<quint32> ( p + 4 ) || !at<quint32> ( p + 12 )
             || !at<quint32> ( p + 20 ) )
            return {};
        const auto minutes = rational ( p + 8 ), seconds = rational ( p + 16 );
        const auto degrees = rational ( p ) + minutes / 60 + seconds / 3600;
        if ( minutes >= 60 || seconds >= 60 || degrees > limit )
            return {};
        return QString::number ( bytes[ ref ] == negative ? -degrees : degrees, 'f', 7 );
    }
    QString text ( Offset p, quint32 count ) const
    {
        if ( count < 1 || count > 256 || p < 0 || count > bytes.size () - p )
            return {};
        return QString::fromUtf8 ( bytes.data () + p, count ).section ( QChar ( 0 ), 0, 0 ).simplified ();
    }
    Offset directory ( Offset base, Details& out, QString* comment = nullptr ) const
    {
        if ( base < 8 || base > bytes.size () - 2 )
            return 0;
        const int count = at<quint16> ( base );
        if ( count > 1024 || base + 2 + 12 * count > bytes.size () )
            return 0;
        Offset sub = 0;
        for ( int i = 0; i < count && out.size () < 30; ++i )
        {
            Offset       p      = base + 2 + i * 12;
            unsigned     tag    = at<quint16> ( p );
            int          type   = at<quint16> ( p + 2 );
            auto         length = at<quint32> ( p + 4 );
            const Offset pos    = at<quint32> ( p + 8 );
            const int    value  = type == 3 ? at<quint16> ( p + 8 ) : int ( pos );
            if ( tag == 0x8769 && type == 4 )
            {
                sub = pos;
                continue;
            }
            if ( comment && pos <= bytes.size () && length <= bytes.size () - pos && length <= 1024 * 1024 )
            {
                const auto field = bytes.sliced ( pos, length );
                if ( tag == 0x9286 && type == 7 && length > 8 )
                {
                    // Exif UserComment. Piexif writes UTF-16 big-endian without a BOM.
                    auto data = field.sliced ( 8 );
                    if ( field.startsWith ( Bytes ( "UNICODE\0", 8 ) ) && data.size () % 2 == 0 )
                    {
                        auto encoding =
                            data.startsWith ( "\xff\xfe" ) ? QStringConverter::Utf16LE : QStringConverter::Utf16BE;
                        QStringDecoder decode ( encoding );
                        QString        decoded = decode ( data );
                        if ( !decode.hasError () )
                            *comment = decoded.section ( QChar ( 0 ), 0, 0 );
                    }
                    else if ( field.startsWith ( Bytes ( "ASCII\0\0\0", 8 ) ) )
                        *comment = QString::fromLatin1 ( data ).section ( QChar ( 0 ), 0, 0 );
                }
                else if ( tag == 0x0110 && type == 2 && field.startsWith ( "prompt:" ) )
                    *comment = QString::fromUtf8 ( field ).section ( QChar ( 0 ), 0, 0 );
            }
            if ( type == 2 )
            {
                auto str = text ( length <= 4 ? p + 8 : pos, length );
                if ( str.isEmpty () )
                    continue;
                switch ( tag )
                {
                case 0x010f:
                    out.append ( { "制造商", str } );
                    break;
                case 0x0110:
                    out.append ( { "相机", str } );
                    break;
                case 0x0131:
                    out.append ( { "软件", str } );
                    break;
                case 0x013b:
                    out.append ( { "作者", str } );
                    break;
                case 0x9003:
                    out.append ( { "拍摄时间", str } );
                    break;
                case 0xa434:
                    out.append ( { "镜头", str } );
                    break;
                default:
                    break;
                }
            }
            if ( type == 3 && tag == 0x8827 && value > 0 )
                out.append ( { "感光度", QString ( "ISO %1" ).arg ( value ) } );
            if ( type == 3 && tag == 0xa405 && value > 0 )
                out.append ( { "等效焦距", QString ( "%1 mm" ).arg ( value ) } );
            if ( ( type != 5 && type != 10 ) || length != 1 || pos > bytes.size () - 8 )
                continue;
            const double number = rational ( pos, type == 10 );
            if ( tag == 0x9204 )
                out.append ( { "曝光补偿", QString ( "%1 EV" ).arg ( number, 0, 'g', 3 ) } );
            if ( number <= 0 )
                continue;
            if ( tag == 0x829a )
                out.append (
                    { "快门",
                        number < 0.5 ? QString ( "1/%1 s" ).arg ( qRound64 ( 1.0 / number ) )
                                     : QString ( "%1 s" ).arg ( number, 0, 'g', 3 ) }
                );
            if ( tag == 0x829d )
                out.append ( { "光圈", QString ( "f/%1" ).arg ( number, 0, 'g', 3 ) } );
            if ( tag == 0x920a )
                out.append ( { "焦距", QString ( "%1 mm" ).arg ( number, 0, 'g', 4 ) } );
        }
        return sub;
    }

public:
    explicit Tiff ( Bytes data )
        : bytes ( data )
        , le ( data.startsWith ( "II" ) )
    {
    }
    int orientation () const
    {
        if ( ( !le && !bytes.startsWith ( "MM" ) ) || at<quint16> ( 2 ) != 42 )
            return 0;
        const Offset dir = at<quint32> ( 4 );
        if ( dir < 8 || dir > bytes.size () - 2 )
            return 0;
        const int count = at<quint16> ( dir );
        if ( count > 1024 || dir + 2 + count * 12 > bytes.size () )
            return 0;
        for ( int i = 0; i < count; ++i )
        {
            const Offset tag = dir + 2 + i * 12;
            if ( at<quint16> ( tag ) == 0x0112 && at<quint16> ( tag + 2 ) == 3 && at<quint32> ( tag + 4 ) == 1 )
            {
                const int value = at<quint16> ( tag + 8 );
                return value >= 1 && value <= 8 ? value : 0;
            }
        }
        return 0;
    }
    QString coordinates () const
    {
        if ( ( !le && !bytes.startsWith ( "MM" ) ) || at<quint16> ( 2 ) != 42 )
            return {};
        const Offset pointer = tag ( at<quint32> ( 4 ), 0x8825, 4, 1 );
        if ( !pointer )
            return {};
        const Offset gps       = at<quint32> ( pointer );
        const auto   latitude  = coordinate ( gps, 1, 'N', 'S', 90 );
        const auto   longitude = coordinate ( gps, 3, 'E', 'W', 180 );
        if ( latitude.isEmpty () || longitude.isEmpty () )
            return {};
        return latitude + ',' + longitude;
    }
    Details details ( QString* comment = nullptr ) const
    {
        if ( bytes.size () < 8 || ( !le && !bytes.startsWith ( "MM" ) ) || at<quint16> ( 2 ) != 42 )
            return {};
        Details result;
        auto    sub = directory ( at<quint32> ( 4 ), result, comment );
        if ( sub )
            directory ( sub, result, comment );
        return result;
    }
};
} // namespace
Details readExif ( const QByteArray& header )
{
    return Tiff ( tiffHeader ( header ) ).details ();
}
int exifOrientation ( QByteArrayView header )
{
    return Tiff ( tiffHeader ( header ) ).orientation ();
}
QString exifCoordinates ( QByteArrayView header )
{
    // Keep location out of the general information and clipboard paths.
    return Tiff ( tiffHeader ( header ) ).coordinates ();
}
QString promptComment ( QByteArrayView tiff )
{
    QString value;
    Tiff ( tiffHeader ( tiff ) ).details ( &value );
    return value;
}
QByteArray exifPayload ( const QByteArray& header )
{
    // Keep bounded metadata blocks only, never a TIFF image or an embedded raster.
    if ( header.startsWith ( "II" ) || header.startsWith ( "MM" ) )
        return {};
    auto data = tiffHeader ( header );
    if ( data.size () < 8 || data.size () > 65527 || !( data.startsWith ( "II" ) || data.startsWith ( "MM" ) ) )
        return {};
    return data.toByteArray ();
}
QByteArray mergeExif ( const QByteArray& encoded, const QByteArray& exif, const QSize& size )
{
    if ( exif.size () < 8 || exif.size () > 65527 || size.isEmpty () )
        return encoded;
    auto       tag = exif;
    const bool le  = tag.startsWith ( "II" );
    if ( !le && !tag.startsWith ( "MM" ) )
        return encoded;
    auto read16 = [ & ] ( Offset pos )
    {
        return le ? qFromLittleEndian<quint16> ( tag.constData () + pos )
                  : qFromBigEndian<quint16> ( tag.constData () + pos );
    };
    auto read32 = [ & ] ( Offset pos )
    {
        return le ? qFromLittleEndian<quint32> ( tag.constData () + pos )
                  : qFromBigEndian<quint32> ( tag.constData () + pos );
    };
    auto put32 = [ & ] ( Offset pos, quint32 v )
    {
        if ( le )
            qToLittleEndian ( v, tag.data () + pos );
        else
            qToBigEndian ( v, tag.data () + pos );
    };
    if ( le ? ( tag.at ( 2 ) != 42 || tag.at ( 3 ) != 0 ) : ( tag.at ( 2 ) != 0 || tag.at ( 3 ) != 42 ) )
        return encoded;
    Offset base = read32 ( 4 );
    for ( int depth = 0; depth < 2 && base; ++depth )
    {
        if ( base < 8 || base > tag.size () - 2 )
            return encoded;
        auto count = read16 ( base );
        if ( base + 2 + 12 * count + 4 > tag.size () )
            return encoded;
        Offset sub = 0;
        for ( int i = 0; i < count; ++i )
        {
            Offset   pos = base + 2 + 12 * i;
            unsigned id = read16 ( pos ), type = read16 ( pos + 2 );
            if ( read32 ( pos + 4 ) != 1 )
                continue;
            if ( id == 0x8769 && type == 4 )
                sub = read32 ( pos + 8 );
            int value = id == 0x112                     ? 1
                      : ( id == 0x100 || id == 0xa002 ) ? size.width ()
                      : ( id == 0x101 || id == 0xa003 ) ? size.height ()
                                                        : 0;
            if ( value == 0 )
                continue;
            if ( type == 4 )
                put32 ( pos + 8, quint32 ( value ) );
            if ( type == 3 && value <= 65535 )
            {
                if ( le )
                    qToLittleEndian ( quint16 ( value ), tag.data () + pos + 8 );
                else
                    qToBigEndian ( quint16 ( value ), tag.data () + pos + 8 );
            }
        }
        // Clear the old thumbnail link after rotation or resampling.
        put32 ( base + 2 + 12 * count, 0 );
        base = sub;
    }
    QByteArray result = encoded;
    if ( encoded.startsWith ( "\xff\xd8" ) )
    {
        QByteArray app1 ( "\xff\xe1\0\0Exif\0\0", 10 );
        qToBigEndian ( quint16 ( 8 + tag.size () ), app1.data () + 2 );
        result.insert ( 2, app1 + tag );
    }
    else if ( encoded.startsWith ( "\x89PNG\r\n\x1a\n" ) && encoded.size () > 33 )
    {
        QByteArray chunk ( 4, 0 );
        qToBigEndian ( quint32 ( tag.size () ), chunk.data () );
        chunk += "eXIf";
        chunk += tag;
        quint32 crc = 0xffffffffu;
        for ( Offset i = 4; i < chunk.size (); ++i )
        {
            crc ^= uchar ( chunk[ i ] );
            for ( int bit = 0; bit < 8; ++bit )
                crc = ( crc >> 1 ) ^ ( ( crc & 1 ) ? 0xedb88320u : 0u );
        }
        QByteArray tail ( 4, 0 );
        qToBigEndian ( ~crc, tail.data () );
        result.insert ( 33, chunk + tail );
    }
    return result;
}
} // namespace view
