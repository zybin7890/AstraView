#include "artwork.h"

#include <array>
#include <cstring>
#include <QColorSpace>
#include <QIODevice>
#include <QtEndian>
#include <zlib.h>

namespace view
{
namespace
{
template <class T>
T big ( const QByteArray& data, int offset = 0 )
{
    return qFromBigEndian<T> ( data.constData () + offset );
}
qint64 sectionSize ( QIODevice& io, bool large = false )
{
    const int n = large ? 8 : 4;
    auto      b = io.read ( n );
    if ( b.size () != n )
        return -1;
    const auto size = large ? big<quint64> ( b ) : big<quint32> ( b );
    return size <= quint64 ( io.size () - io.pos () ) ? qint64 ( size ) : -1;
}
QColorSpace colorProfile ( QIODevice& io, qint64 end )
{
    while ( io.pos () + 12 <= end )
    {
        const auto b = io.read ( 7 );
        if ( b.size () != 7 || !b.startsWith ( "8BIM" ) )
            break;
        auto len = ( quint8 ( b[ 6 ] ) | 1 );
        if ( !io.seek ( io.pos () + len ) )
            break;
        auto size = sectionSize ( io );
        if ( size < 0 || size > end - io.pos () )
            break;
        if ( big<quint16> ( b, 4 ) == 1039 && size <= 4 * 1024 * 1024 )
            return QColorSpace::fromIccProfile ( io.read ( size ) );
        if ( !io.seek ( io.pos () + size + ( size & 1 ) ) )
            break;
    }
    return {};
}
bool unpack ( const QByteArray& packed, QByteArray& row )
{
    qsizetype x = 0, i = 0;
    while ( i < packed.size () && x < row.size () )
    {
        const int tag = qint8 ( packed[ i++ ] );
        if ( tag == -128 )
            continue;
        const int n = tag < 0 ? 1 - tag : tag + 1;
        if ( n > row.size () - x || i >= packed.size () )
            return false;
        if ( tag < 0 )
            std::memset ( row.data () + x, quint8 ( packed[ i++ ] ), size_t ( n ) );
        else
        {
            if ( n > packed.size () - i )
                return false;
            std::memcpy ( row.data () + x, packed.constData () + i, size_t ( n ) );
            i += n;
        }
        x += n;
    }
    return x == row.size ();
}
// ZIP-compressed composites are one planar stream. Limit every inflate call
// to the bytes of one decoded row, regardless of the file's declared sizes.
class Inflater
{
    QIODevice&               io;
    std::array<Bytef, 65536> bytes;
    z_stream                 z{};
    bool                     active = false, ended = false;

public:
    explicit Inflater ( QIODevice& input )
        : io ( input )
    {
    }
    ~Inflater ()
    {
        if ( active )
            inflateEnd ( &z );
    }
    bool row ( QByteArray& output, bool last )
    {
        if ( !active )
            active = inflateInit ( &z ) == Z_OK;
        if ( !active || ended )
            return false;
        Bytef extra   = 0;
        bool  trailer = false;
        z.next_out    = reinterpret_cast<Bytef*> ( output.data () );
        z.avail_out   = uInt ( output.size () );
        for ( ;; )
        {
            if ( !z.avail_in )
            {
                auto n = io.read ( reinterpret_cast<char*> ( bytes.data () ), bytes.size () );
                if ( n <= 0 )
                    return false;
                z.next_in  = bytes.data ();
                z.avail_in = uInt ( n );
            }
            auto code = inflate ( &z, Z_NO_FLUSH );
            if ( code == Z_STREAM_END )
            {
                ended = true;
                return last && z.avail_out == uInt ( trailer );
            }
            if ( code != Z_OK )
                return false;
            if ( !z.avail_out )
            {
                if ( !last )
                    return true;
                if ( trailer )
                    return false;
                trailer     = true;
                z.next_out  = &extra;
                z.avail_out = 1;
            }
        }
    }
};
void undoPrediction ( QByteArray& row, int step )
{
    auto data = reinterpret_cast<uchar*> ( row.data () );
    for ( qsizetype i = step; i < row.size (); i += step )
    {
        if ( step == 1 )
            data[ i ] = uchar ( data[ i ] + data[ i - 1 ] );
        else
            qToBigEndian<quint16> (
                quint16 ( qFromBigEndian<quint16> ( data + i ) + qFromBigEndian<quint16> ( data + i - 2 ) ),
                data + i
            );
    }
}
} // namespace

QImage photoshopComposite ( QIODevice& io, int thumbSide, const Cancel& cancel, QString& error )
{
    error             = "PSD / PSB 合成图缺失或损坏。请在原编辑器中启用兼容性后保存。";
    const auto header = io.read ( 26 );
    if ( header.size () != 26 || !header.startsWith ( "8BPS" ) )
        return {};
    int  version = big<quint16> ( header, 4 ), channels = big<quint16> ( header, 12 );
    int  h = int ( big<quint32> ( header, 14 ) ), w = int ( big<quint32> ( header, 18 ) );
    int  depth = big<quint16> ( header, 22 ), mode = big<quint16> ( header, 24 );
    bool large = version == 2;
    if ( ( version != 1 && !large ) || w <= 0 || h <= 0 || w > 300000 || h > 300000
         || qint64 ( w ) * h > 128 * 1024 * 1024 || channels < 1 || channels > 56 )
        return {};
    const int colors = mode == 4 ? 4 : mode == 3 ? 3 : mode == 2 || mode == 1 ? 1 : 0;
    if ( !colors || channels < colors || ( depth != 8 && depth != 16 ) || ( mode == 2 && depth != 8 ) )
    {
        error = "仅支持 8 / 16 位 RGB、灰度、CMYK 或 8 位索引颜色合成图。";
        return {};
    }
    const int stride = depth / 8, rowBytes = w * stride;
    if ( qint64 ( channels ) * rowBytes * h > 1024LL * 1024 * 1024 )
        return {};
    const auto paletteBytes = sectionSize ( io );
    if ( paletteBytes < 0 || ( mode == 2 && paletteBytes != 768 ) )
        return {};
    QByteArray palette;
    if ( mode == 2 )
    {
        palette = io.read ( 768 );
        if ( palette.size () != 768 )
            return {};
    }
    else if ( !io.seek ( io.pos () + paletteBytes ) )
        return {};
    auto resources = sectionSize ( io );
    if ( resources < 0 )
        return {};
    auto end     = io.pos () + resources;
    auto profile = mode == 3 ? colorProfile ( io, end ) : QColorSpace{};
    if ( !io.seek ( end ) )
        return {};
    auto layers = sectionSize ( io, large );
    if ( layers < 0 )
        return {};
    auto layersEnd = io.pos () + layers;
    bool alpha     = channels == colors + 1 && !layers;
    if ( layers >= ( large ? 10 : 6 ) )
    {
        auto layerData = sectionSize ( io, large );
        if ( layerData >= 2 && layerData <= layersEnd - io.pos () )
        {
            auto count = io.read ( 2 );
            alpha      = channels > colors && count.size () == 2 && big<qint16> ( count ) < 0;
        }
    }
    if ( !io.seek ( layersEnd ) )
        return {};
    auto flag = io.read ( 2 );
    if ( flag.size () != 2 )
        return {};
    int compression = big<quint16> ( flag );
    if ( compression > 3 )
        return {};
    const int  nrows     = h * channels;
    const int  countSize = large ? 4 : 2;
    QByteArray counts;
    if ( compression == 0 && qint64 ( nrows ) * rowBytes > io.size () - io.pos () )
        return {};
    if ( compression == 1 )
    {
        counts = io.read ( nrows * countSize );
        if ( counts.size () != nrows * countSize )
            return {};
    }
    QSize size ( w, h );
    if ( thumbSide > 0 && qMax ( w, h ) > thumbSide )
        size = size.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio ).expandedTo ( QSize ( 1, 1 ) );
    QImage out ( size, QImage::Format_RGBA8888 );
    if ( out.isNull () )
        return {};
    out.fill ( Qt::black );
    out.setColorSpace ( profile.isValid () ? profile : QColorSpace ( QColorSpace::SRgb ) );
    QByteArray row ( rowBytes, Qt::Uninitialized );
    Inflater   stream ( io );
    int        targetY = 0;
    for ( int n = 0; n < nrows; ++n )
    {
        if ( cancelled ( cancel ) )
            return {};
        const int y = n % h, channel = n / h;
        if ( y == 0 )
            targetY = 0;
        if ( compression == 0 )
        {
            if ( io.read ( row.data (), rowBytes ) != rowBytes )
                return {};
        }
        else if ( compression == 1 )
        {
            auto length = large ? big<quint32> ( counts, n * 4 ) : big<quint16> ( counts, n * 2 );
            if ( !length || length > unsigned ( rowBytes * 2 + 1024 ) )
                return {};
            auto packed = io.read ( length );
            if ( packed.size () != length || !unpack ( packed, row ) )
                return {};
        }
        else
        {
            if ( !stream.row ( row, n == nrows - 1 ) )
                return {};
            if ( compression == 3 )
                undoPrediction ( row, stride );
        }
        if ( channel >= colors + int ( alpha ) || qint64 ( targetY ) * h / out.height () != y )
            continue;
        auto       dst = out.scanLine ( targetY++ );
        const auto src = reinterpret_cast<const uchar*> ( row.constData () );
        for ( int x = 0; x < out.width (); ++x, dst += 4 )
        {
            int   pos = ( out.width () == w ? x : int ( qint64 ( x ) * w / out.width () ) ) * stride;
            uchar v =
                stride == 1 ? src[ pos ] : uchar ( ( int ( qFromBigEndian<quint16> ( src + pos ) ) + 128 ) / 257 );
            if ( channel == colors )
                dst[ 3 ] = v;
            else if ( mode == 1 )
                dst[ 0 ] = dst[ 1 ] = dst[ 2 ] = v;
            else if ( mode == 2 )
                for ( int c = 0; c < 3; ++c )
                    dst[ c ] = uchar ( palette[ c * 256 + v ] );
            else if ( channel == 3 )
                for ( int c = 0; c < 3; ++c )
                    dst[ c ] = uchar ( ( int ( dst[ c ] ) * v + 127 ) / 255 );
            else
                dst[ channel ] = v;
        }
    }
    error.clear ();
    return out;
}

} // namespace view
