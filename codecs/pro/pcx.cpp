#include "decoder.h"

#include <cstring>
#include <QtEndian>

namespace Photo
{
bool pcx ( const QByteArray& bytes, Description& info, QImage* image )
{
    if ( bytes.size () < 128 )
        return false;
    auto p   = reinterpret_cast<const uchar*> ( bytes.constData () );
    auto u16 = [ p ] ( int at )
    {
        return int ( qFromLittleEndian<quint16> ( p + at ) );
    };
    const int  w = u16 ( 8 ) - u16 ( 4 ) + 1, h = u16 ( 10 ) - u16 ( 6 ) + 1, bits = p[ 3 ], planes = p[ 65 ],
               stride = u16 ( 66 );
    const bool direct = bits == 8 && planes == 3;
    if ( !validSize ( { w, h } ) || planes < 1 || planes > 4
         || ( !direct && bits * planes > 4 && !( bits == 8 && planes == 1 ) ) || stride < ( w * bits + 7 ) / 8
         || stride > ( w * bits + 7 ) / 8 + 16 )
        return false;
    auto         end     = bytes.size ();
    const uchar* palette = p + 16;
    if ( bits == 8 && !direct )
    {
        if ( end < 128 + 769 || p[ end - 769 ] != 12 )
            return false;
        palette = p + end - 768;
        end -= 769;
    }
    info.size = QSize ( w, h );
    if ( !image )
        return true;
    qsizetype  at = 128;
    QByteArray line ( stride * planes, Qt::Uninitialized );
    auto       row = reinterpret_cast<uchar*> ( line.data () );
    for ( int y = 0; y < h; ++y )
    {
        for ( int i = 0; i < line.size (); )
        {
            if ( at >= end )
                return false;
            int   n     = 1;
            uchar value = p[ at++ ];
            if ( p[ 2 ] == 1 && value >= 192 )
            {
                n = value & 63;
                if ( !n || i + n > line.size () || at >= end )
                    return false;
                value = p[ at++ ];
            }
            std::memset ( row + i, value, n );
            i += n;
        }
        auto target = image->scanLine ( y );
        for ( int x = 0; x < w; ++x, target += 4 )
        {
            if ( direct )
            {
                target[ 0 ] = row[ x ];
                target[ 1 ] = row[ stride + x ];
                target[ 2 ] = row[ 2 * stride + x ];
            }
            else
            {
                int index = 0;
                for ( int k = 0; k < planes; ++k )
                {
                    int value = row[ k * stride + x * bits / 8 ];
                    value     = ( value >> ( 8 - bits - ( x * bits ) % 8 ) ) & ( ( 1 << bits ) - 1 );
                    index |= value << ( bits * k );
                }
                if ( bits * planes == 1 && !std::memcmp ( palette, palette + 3, 3 ) )
                    target[ 0 ] = target[ 1 ] = target[ 2 ] = index ? 255 : 0;
                else
                    std::memcpy ( target, palette + index * 3, 3 );
            }
            target[ 3 ] = 255;
        }
    }
    return true;
}
} // namespace Photo
