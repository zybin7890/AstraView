// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "bptc.h"
#include "dds.h"

#include <algorithm>
#include <cstdlib>
#include <QtEndian>

namespace
{
// Wire layout from https://learn.microsoft.com/windows/win32/direct3d11/bc6h-format
// W, X, Y, Z are the four endpoints in order. W starts at bits 5/15/25,
// X at 35/45/55, red Y/Z at 65/71. The table records only the irregular
// parts: bits 4 and up of green Y/Z and blue Y, and all bits of blue Z.
// Each list is ordered least significant bit first, zero ends the list.
struct Mode
{
    int   precision;
    int   delta[ 3 ];
    uchar gy[ 2 ], gz[ 2 ], by[ 2 ], bz[ 6 ];
};
constexpr Mode modes[] = {
    { 10, { 5, 5, 5 }, { 2 }, { 40 }, { 3 }, { 50, 60, 70, 76, 4 } },
    { 7, { 6, 6, 6 }, { 24, 2 }, { 3, 4 }, { 14, 22 }, { 12, 13, 23, 32, 34, 33 } },
    { 11, { 5, 4, 4 }, {}, {}, {}, { 50, 60, 70, 76 } },
    { 11, { 4, 5, 4 }, { 75 }, { 40 }, {}, { 69, 60, 70, 76 } },
    { 11, { 4, 4, 5 }, {}, {}, { 40 }, { 50, 69, 70, 76, 75 } },
    { 9, { 5, 5, 5 }, { 24 }, { 40 }, { 14 }, { 50, 60, 70, 76, 34 } },
    { 8, { 6, 5, 5 }, { 24 }, { 13 }, { 14 }, { 50, 60, 23, 33, 34 } },
    { 8, { 5, 6, 5 }, { 24, 23 }, { 40, 33 }, { 14 }, { 13, 60, 70, 76, 34 } },
    { 8, { 5, 5, 6 }, { 24 }, { 40 }, { 14, 23 }, { 50, 13, 70, 76, 34, 33 } },
    { 6, { 6, 6, 6 }, { 24, 21 }, { 11, 31 }, { 14, 22 }, { 12, 13, 23, 32, 34, 33 } },
    { 10, { 10, 10, 10 }, {}, {}, {}, {} },
    { 11, { 9, 9, 9 }, {}, {}, {}, {} },
    { 12, { 8, 8, 8 }, {}, {}, {}, {} },
    { 16, { 4, 4, 4 }, {}, {}, {}, {} }
};

int signExtend ( int value, int bits )
{
    const int sign = 1 << ( bits - 1 );
    return ( value ^ sign ) - sign;
}

int expand ( int value, int bits, bool signedMode )
{
    if ( !value || bits == 16 )
        return value;
    const int magnitude = std::abs ( value );
    const int limit     = signedMode ? 32767 : 65535;
    const int maximum   = ( 1 << ( bits - int ( signedMode ) ) ) - 1;
    const int result    = magnitude >= maximum ? limit : ( ( magnitude << 16 ) + 32768 ) >> bits;
    return value < 0 ? -result : result;
}
} // namespace

void Dds::bc6 ( const uchar* src, quint16* pixels ) const
{
    const int prefix = src[ 0 ] & 3;
    const int mode   = prefix < 2 ? prefix : ( prefix == 2 ? 2 : 10 ) + ( ( src[ 0 ] >> 2 ) & 7 );
    if ( mode >= 14 )
    {
        // Reserved prefixes are defined to produce opaque black.
        for ( int i = 0; i < 64; i += 4 )
        {
            pixels[ i ] = pixels[ i + 1 ] = pixels[ i + 2 ] = 0;
            pixels[ i + 3 ]                                 = 0x3c00;
        }
        return;
    }
    const auto& m           = modes[ mode ];
    const bool  split       = mode < 10;
    const bool  transformed = mode != 9 && mode != 10;
    const bool  signedMode  = layout == BC6S;
    const auto  field       = [ src ] ( int pos, int length )
    {
        const auto word = qFromLittleEndian<quint32> ( src + pos / 8 );
        return int ( word >> ( pos % 8 ) ) & ( ( 1 << length ) - 1 );
    };
    int ep[ 4 ][ 3 ]{};
    if ( split )
    {
        const auto gather = [ src ] ( const auto& positions )
        {
            int result = 0, shift = 0;
            for ( int pos : positions )
            {
                if ( !pos )
                    break;
                result |= ( ( src[ pos / 8 ] >> ( pos % 8 ) ) & 1 ) << shift++;
            }
            return result;
        };
        ep[ 2 ][ 0 ] = field ( 65, m.delta[ 0 ] );
        ep[ 3 ][ 0 ] = field ( 71, m.delta[ 0 ] );
        ep[ 2 ][ 1 ] = field ( 41, 4 ) | ( gather ( m.gy ) << 4 );
        ep[ 3 ][ 1 ] = field ( 51, 4 ) | ( gather ( m.gz ) << 4 );
        ep[ 2 ][ 2 ] = field ( 61, 4 ) | ( gather ( m.by ) << 4 );
        ep[ 3 ][ 2 ] = gather ( m.bz );
    }
    for ( int c = 0; c < 3; ++c )
    {
        const int bits = m.delta[ c ], start = 35 + 10 * c;
        int       base = field ( 5 + 10 * c, std::min ( m.precision, 10 ) );
        // One-subset blocks carry extra W bits in reverse order after X.
        for ( int i = 10; i < m.precision; ++i )
            base |= field ( start + ( split ? bits : 19 - i ), 1 ) << i;
        ep[ 0 ][ c ] = base;
        ep[ 1 ][ c ] = field ( start, bits );
        for ( int i = 0; i < ( split ? 4 : 2 ); ++i )
        {
            int v = ep[ i ][ c ];
            if ( i && transformed )
                v = ( base + signExtend ( v, bits ) ) & ( ( 1 << m.precision ) - 1 );
            ep[ i ][ c ] = expand ( signedMode ? signExtend ( v, m.precision ) : v, m.precision, signedMode );
        }
    }
    const auto labels = split ? bptc::subsets2[ field ( 77, 5 ) ] : 4ULL;
    bptc::Bits indices{ src, split ? 82 : 65 };
    const int  bits = split ? 3 : 4;
    for ( int i = 0; i < 16; ++i )
    {
        const int label = ( labels >> ( i * 4 ) ) & 7;
        const int pair  = ( label & 1 ) * 2;
        const int w     = bptc::weight ( indices.take ( bits - ( label >> 2 ) ), bits );
        for ( int c = 0; c < 3; ++c )
        {
            const int v = ( ep[ pair ][ c ] * ( 64 - w ) + ep[ pair + 1 ][ c ] * w + 32 ) >> 6;
            // Scale after interpolation, with signed division towards zero.
            const int half      = v * 31 / ( signedMode ? 32 : 64 );
            pixels[ 4 * i + c ] = quint16 ( half < 0 ? 0x8000 | -half : half );
        }
        pixels[ 4 * i + 3 ] = 0x3c00;
    }
}
