#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct
    {
        int light, contrast, saturation, gamma;
        int grayscale, negative, sepia;
        int channel; /* 0 RGB, 1 red, 2 green, 3 blue, 4 alpha */
    } AvTone;

    typedef struct
    {
        uint32_t bins[ 3 ][ 256 ];
    } AvHistogram;

    void        av_tone_rgba ( uint8_t* data, int width, int height, ptrdiff_t stride, AvTone tone );
    AvHistogram av_histogram_rgba ( const uint8_t* data, int width, int height, ptrdiff_t stride );
#ifdef __cplusplus
}
#endif
