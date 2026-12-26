#include "pixels.h"

#include <math.h>

static inline uint8_t clip ( int x )
{
    return (uint8_t) ( x < 0 ? 0 : x > 255 ? 255 : x );
}

void av_tone_rgba ( uint8_t* data, int width, int height, ptrdiff_t stride, AvTone tone )
{
    uint8_t      table[ 256 ];
    const double slope    = ( 101.0 + tone.contrast ) / ( 101.0 - tone.contrast );
    const double exponent = 100.0 / tone.gamma;
    for ( int i = 0; i < 256; ++i )
    {
        double v   = pow ( i / 255.0, exponent ) * 255.0;
        table[ i ] = clip ( (int) lround ( ( v - 127.5 ) * slope + 127.5 + 2.55 * tone.light ) );
    }
    for ( int y = 0; y < height; ++y )
    {
        uint8_t* p = data + stride * y;
        for ( int x = 0; x < width; ++x, p += 4 )
        {
            int r = table[ p[ 0 ] ], g = table[ p[ 1 ] ], b = table[ p[ 2 ] ];
            int gray = ( 54 * r + 183 * g + 19 * b + 128 ) >> 8;
            if ( tone.grayscale )
            {
                r = g = b = gray;
            }
            else if ( tone.saturation != 0 )
            {
                r = clip ( r + ( r - gray ) * tone.saturation / 100 );
                g = clip ( g + ( g - gray ) * tone.saturation / 100 );
                b = clip ( b + ( b - gray ) * tone.saturation / 100 );
            }
            if ( tone.sepia )
            {
                int rr = ( 101 * r + 197 * g + 48 * b + 128 ) >> 8;
                int gg = ( 89 * r + 176 * g + 43 * b + 128 ) >> 8;
                int bb = ( 70 * r + 137 * g + 34 * b + 128 ) >> 8;
                r      = clip ( rr );
                g      = clip ( gg );
                b      = clip ( bb );
            }
            switch ( tone.channel )
            {
            case 1:
                g = b = r;
                break;
            case 2:
                r = b = g;
                break;
            case 3:
                r = g = b;
                break;
            case 4:
                r = g = b = p[ 3 ];
                p[ 3 ]    = 255;
                break;
            default:
                break;
            }
            p[ 0 ] = tone.negative ? 255 - r : r;
            p[ 1 ] = tone.negative ? 255 - g : g;
            p[ 2 ] = tone.negative ? 255 - b : b;
        }
    }
}

AvHistogram av_histogram_rgba ( const uint8_t* data, int width, int height, ptrdiff_t stride )
{
    AvHistogram out = { 0 };
    /* Sample at most around 4M pixels for very large originals. */
    int step = 1;
    while ( (int64_t) width * height > (int64_t) 4000000 * step * step )
        ++step;
    for ( int y = 0; y < height; y += step )
    {
        const uint8_t* row = data + y * stride;
        for ( int x = 0; x < width; x += step )
        {
            const uint8_t* p = row + x * 4;
            if ( p[ 3 ] == 0 )
                continue;
            ++out.bins[ 0 ][ p[ 0 ] ];
            ++out.bins[ 1 ][ p[ 1 ] ];
            ++out.bins[ 2 ][ p[ 2 ] ];
        }
    }
    return out;
}
