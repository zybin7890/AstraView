// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "dds.h"

#include <algorithm>
#include <bit>

namespace
{
// BC7 partition labels in raster order, low nibble first: bits 0-1 select
// the subset, bit 2 marks its anchor (the index omits its high bit).
// Obtained with synthetic primary-colour blocks for each partition number.
constexpr quint64 subsets2[ 64 ] = {
    0x5100110011001104ULL,
    0x5000100010001004ULL,
    0x5110111011101114ULL,
    0x5110110011001004ULL,
    0x5100100010000004ULL,
    0x5111111011101104ULL,
    0x5111111011001004ULL,
    0x5110110010000004ULL,
    0x5100100000000004ULL,
    0x5111111111101104ULL,
    0x5111111010000004ULL,
    0x5110100000000004ULL,
    0x5111111111101004ULL,
    0x5111111100000004ULL,
    0x5111111111110004ULL,
    0x5111000000000004ULL,
    0x5111011100010004ULL,
    0x0000000010001514ULL,
    0x0111000500000004ULL,
    0x0000100011001514ULL,
    0x0000000010001504ULL,
    0x0111001500010004ULL,
    0x0011000500000004ULL,
    0x5000110011001114ULL,
    0x0000100010001504ULL,
    0x0011000500010004ULL,
    0x0110011001100514ULL,
    0x0011011001101504ULL,
    0x0001011511101004ULL,
    0x0000111511110004ULL,
    0x0111000110001514ULL,
    0x0011100110011504ULL,
    0x5010101010101014ULL,
    0x5111000011110004ULL,
    0x0101101005011014ULL,
    0x0011001511001104ULL,
    0x0011110000111504ULL,
    0x0101010510101014ULL,
    0x5001011010010114ULL,
    0x5010010101011014ULL,
    0x0111001111001514ULL,
    0x0001001511001004ULL,
    0x0011001001001504ULL,
    0x0011101111011504ULL,
    0x0110100110010514ULL,
    0x5100001100111104ULL,
    0x5001100101100114ULL,
    0x0000011005100004ULL,
    0x0000001005110014ULL,
    0x0000010011100504ULL,
    0x0100111005000004ULL,
    0x0010011500100004ULL,
    0x5100100100110114ULL,
    0x5001001101101104ULL,
    0x0011100111000514ULL,
    0x0110001110011504ULL,
    0x5001001100110114ULL,
    0x5001110011000114ULL,
    0x5000000101111114ULL,
    0x5110011100011004ULL,
    0x5100110011110004ULL,
    0x0000111111001504ULL,
    0x0111011101000504ULL,
    0x5110111000100014ULL,
};
constexpr quint64 subsets3[ 64 ] = {
    0x6222122011005104ULL,
    0x1222112611005004ULL,
    0x5122112610020004ULL,
    0x5110110022006224ULL,
    0x6211221500000004ULL,
    0x6200220011005104ULL,
    0x5111111122006204ULL,
    0x5122112611001104ULL,
    0x6222111500000004ULL,
    0x6222111511110004ULL,
    0x6222222215110004ULL,
    0x6100210025002104ULL,
    0x6110211025102114ULL,
    0x6210221022502214ULL,
    0x6221221121105104ULL,
    0x0222002610025104ULL,
    0x6211211011005004ULL,
    0x0022100611005114ULL,
    0x6211221522110004ULL,
    0x5111220022006204ULL,
    0x6220222011105114ULL,
    0x1222122610005004ULL,
    0x6210221015000004ULL,
    0x0122052600110004ULL,
    0x0000110022506214ULL,
    0x6222221521002104ULL,
    0x0110122516210114ULL,
    0x1221162105100004ULL,
    0x6200201520112204ULL,
    0x6222200201500114ULL,
    0x5100261022101104ULL,
    0x5222112600020004ULL,
    0x6221221520000004ULL,
    0x5100210022006224ULL,
    0x6220220021005104ULL,
    0x0210061002500214ULL,
    0x0000262215110004ULL,
    0x0210250610210214ULL,
    0x0210106521020214ULL,
    0x5100261100221104ULL,
    0x5100002226111104ULL,
    0x6222222210105014ULL,
    0x5212121600000004ULL,
    0x6211220022512204ULL,
    0x5100220011006204ULL,
    0x5221022016210224ULL,
    0x5010222226221014ULL,
    0x5212121612120004ULL,
    0x6222101010105014ULL,
    0x5110222011106224ULL,
    0x6111200021512004ULL,
    0x6112211221520004ULL,
    0x6220111011502224ULL,
    0x6000211521112004ULL,
    0x6222011001500114ULL,
    0x6112251200000004ULL,
    0x6222222201500114ULL,
    0x6200150011002204ULL,
    0x6200221522112204ULL,
    0x6152000000000004ULL,
    0x5000200010006004ULL,
    0x6225222022212224ULL,
    0x6222222222225014ULL,
    0x0222102611025114ULL,
};

struct Mode
{
    int  subsets, partitionBits, rgbBits, alphaBits, indexBits, secondBits;
    bool pbit;
};
constexpr Mode modes[] = {
    { 3, 4, 4, 0, 3, 0, true },
    { 2, 6, 6, 0, 3, 0, true },
    { 3, 6, 5, 0, 2, 0, false },
    { 2, 6, 7, 0, 2, 0, true },
    { 1, 0, 5, 6, 2, 3, false },
    { 1, 0, 7, 8, 2, 2, false },
    { 1, 0, 7, 7, 4, 0, true },
    { 2, 6, 5, 5, 2, 0, true }
};

struct Bits
{
    const uchar* src;
    int          pos;
    int          take ( int n )
    {
        if ( !n )
            return 0;
        const int offset = pos / 8, shift = pos % 8;
        unsigned  v = src[ offset ] >> shift;
        if ( shift + n > 8 )
            v |= unsigned ( src[ offset + 1 ] ) << ( 8 - shift );
        pos += n;
        return int ( v & ( ( 1u << n ) - 1 ) );
    }
};

int weight ( int index, int bits )
{
    constexpr int w2[] = { 0, 21, 43, 64 };
    constexpr int w3[] = { 0, 9, 18, 27, 37, 46, 55, 64 };
    constexpr int w4[] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    return bits == 2 ? w2[ index ] : bits == 3 ? w3[ index ] : w4[ index ];
}
} // namespace

// See Microsoft's BC7 format mode reference. All eight layouts consume
// exactly 128 bits, including the unary mode prefix and anchor omissions.
void Dds::bc7 ( const uchar* src, QRgb* pixels ) const
{
    if ( !src[ 0 ] )
    {
        std::fill_n ( pixels, 16, 0 );
        return;
    }
    const int   mode = std::countr_zero ( src[ 0 ] );
    const auto& m    = modes[ mode ];
    Bits        stream{ src, mode + 1 };
    const int   partition   = stream.take ( m.partitionBits );
    const auto  labels      = m.subsets == 3 ? subsets3[ partition ] : m.subsets == 2 ? subsets2[ partition ] : 4ULL;
    const int   rotation    = m.secondBits ? stream.take ( 2 ) : 0;
    const bool  swapIndices = mode == 4 && stream.take ( 1 );
    const int   channels    = m.alphaBits ? 4 : 3;
    int         endpoints[ 6 ][ 4 ]{};
    for ( int ch = 0; ch < channels; ++ch )
        for ( int i = 0; i < m.subsets * 2; ++i )
            endpoints[ i ][ ch ] = stream.take ( ch == 3 ? m.alphaBits : m.rgbBits );

    // Mode 1 shares a single precision bit between both endpoints of a subset.
    int extra = 0;
    for ( int i = 0; i < m.subsets * 2; ++i )
    {
        if ( m.pbit && ( mode != 1 || i % 2 == 0 ) )
            extra = stream.take ( 1 );
        for ( int ch = 0; ch < channels; ++ch )
        {
            int&      v    = endpoints[ i ][ ch ];
            const int bits = ( ch == 3 ? m.alphaBits : m.rgbBits ) + int ( m.pbit );
            if ( m.pbit )
                v = v * 2 + extra;
            v <<= 8 - bits;
            v |= v >> bits;
        }
    }
    int primary[ 16 ];
    for ( int i = 0; i < 16; ++i )
    {
        const int anchor = ( labels >> ( 4 * i + 2 ) ) & 1;
        primary[ i ]     = weight ( stream.take ( m.indexBits - anchor ), m.indexBits );
    }
    for ( int i = 0; i < 16; ++i )
    {
        int rgbWeight   = primary[ i ];
        int alphaWeight = m.secondBits ? weight ( stream.take ( m.secondBits - ( i == 0 ) ), m.secondBits ) : rgbWeight;
        if ( swapIndices )
            std::swap ( rgbWeight, alphaWeight );
        const int first  = int ( ( labels >> ( 4 * i ) ) & 3 ) * 2;
        int       c[ 4 ] = { 0, 0, 0, 255 };
        for ( int ch = 0; ch < channels; ++ch )
        {
            const int w = ch == 3 ? alphaWeight : rgbWeight;
            c[ ch ]     = ( ( 64 - w ) * endpoints[ first ][ ch ] + w * endpoints[ first + 1 ][ ch ] + 32 ) >> 6;
        }
        if ( rotation )
            std::swap ( c[ rotation - 1 ], c[ 3 ] );
        pixels[ i ] = finish ( qRgba ( c[ 0 ], c[ 1 ], c[ 2 ], c[ 3 ] ) );
    }
}
