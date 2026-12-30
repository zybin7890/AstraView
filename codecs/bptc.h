// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QtGlobal>

namespace bptc
{
// BC6H (first 32) and BC7 partition labels in raster order, low nibble first: bits 0-1 select
// the subset, bit 2 marks its anchor (the index omits its high bit).
// Obtained with synthetic primary-colour blocks for each partition number.
inline constexpr quint64 subsets2[ 64 ] = {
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

inline int weight ( int index, int bits )
{
    constexpr int w2[] = { 0, 21, 43, 64 };
    constexpr int w3[] = { 0, 9, 18, 27, 37, 46, 55, 64 };
    constexpr int w4[] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    return bits == 2 ? w2[ index ] : bits == 3 ? w3[ index ] : w4[ index ];
}
} // namespace bptc
