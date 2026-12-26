#include "decoder.h"

#include <cmath>
#include <jxl/decode_cxx.h>
#include <jxl/thread_parallel_runner.h>
#include <QColorSpace>
#include <QThread>

namespace Photo
{
namespace
{
bool feed ( JxlDecoder* dec, const QByteArray& bytes, int events )
{
    if ( !dec || JxlDecoderSubscribeEvents ( dec, events ) != JXL_DEC_SUCCESS
         || JxlDecoderSetInput (
                dec,
                reinterpret_cast<const uint8_t*> ( bytes.constData () ),
                size_t ( bytes.size () )
            ) != JXL_DEC_SUCCESS )
        return false;
    JxlDecoderCloseInput ( dec );
    return true;
}
} // namespace
struct Jxl::State
{
    std::unique_ptr<void, decltype ( &JxlThreadParallelRunnerDestroy )> pool{
        nullptr,
        &JxlThreadParallelRunnerDestroy
    };
    JxlDecoderPtr decoder = JxlDecoderMake ( nullptr );
    QColorSpace   space;
    int           next = 0;
};
Jxl::Jxl ()  = default;
Jxl::~Jxl () = default;

bool Jxl::inspect ( const QByteArray& bytes, Description& info )
{
    auto reader = JxlDecoderMake ( nullptr );
    auto dec    = reader.get ();
    if ( !feed ( dec, bytes, JXL_DEC_BASIC_INFO | JXL_DEC_FRAME ) )
        return false;
    JxlBasicInfo basic{};
    // Frame events without pixel events skip the compressed image payloads.
    for ( ;; )
    {
        switch ( JxlDecoderProcessInput ( dec ) )
        {
        case JXL_DEC_BASIC_INFO:
            if ( JxlDecoderGetBasicInfo ( dec, &basic ) != JXL_DEC_SUCCESS || basic.xsize > 65535
                 || basic.ysize > 65535 )
                return false;
            info.size = { int ( basic.xsize ), int ( basic.ysize ) };
            if ( !validSize ( info.size ) )
                return false;
            if ( basic.bits_per_sample > 8 || basic.alpha_bits > 8 || basic.exponent_bits_per_sample )
                info.pixels = QImage::Format_RGBA64;
            if ( !basic.have_animation )
                return true;
            if ( !basic.animation.tps_numerator || !basic.animation.tps_denominator )
                return false;
            info.repeats = basic.animation.num_loops ? int ( qMin ( 1000000u, basic.animation.num_loops ) ) - 1 : -1;
            break;
        case JXL_DEC_FRAME:
        {
            JxlFrameHeader h{};
            if ( !basic.have_animation || JxlDecoderGetFrameHeader ( dec, &h ) != JXL_DEC_SUCCESS
                 || info.delays.size () >= 100000 )
                return false;
            const double ms =
                double ( h.duration ) * 1000.0 * basic.animation.tps_denominator / basic.animation.tps_numerator;
            info.delays.append ( qRound ( qBound ( 1., ms, 2147483646. ) ) );
            if ( h.is_last )
                return true;
            break;
        }
        case JXL_DEC_SUCCESS:
            return !info.delays.isEmpty ();
        default:
            return false;
        }
    }
}
bool Jxl::decode ( const QByteArray& bytes, int frame, QImage& image )
{
    if ( !state || frame < state->next )
    {
        state    = std::make_unique<State> ();
        auto dec = state->decoder.get ();
        if ( !dec )
            return false;
        if ( image.sizeInBytes () > 4 * 1024 * 1024 && QThread::idealThreadCount () > 2 )
        {
            state->pool.reset (
                JxlThreadParallelRunnerCreate ( nullptr, qMin ( 4, QThread::idealThreadCount () / 2 ) )
            );
            if ( state->pool
                 && JxlDecoderSetParallelRunner ( dec, JxlThreadParallelRunner, state->pool.get () )
                        != JXL_DEC_SUCCESS )
                return false;
        }
        if ( JxlDecoderSetUnpremultiplyAlpha ( dec, JXL_TRUE ) != JXL_DEC_SUCCESS
             || !feed ( dec, bytes, JXL_DEC_COLOR_ENCODING | JXL_DEC_FULL_IMAGE ) )
            return false;
    }
    auto dec = state->decoder.get ();
    if ( frame > state->next )
        JxlDecoderSkipFrames ( dec, size_t ( frame - state->next ) );
    const JxlPixelFormat fmt = { 4, image.depth () == 64 ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
    bool                 supplied = false;
    for ( ;; )
    {
        switch ( JxlDecoderProcessInput ( dec ) )
        {
        case JXL_DEC_COLOR_ENCODING:
        {
            size_t size = 0;
            if ( JxlDecoderGetICCProfileSize ( dec, JXL_COLOR_PROFILE_TARGET_DATA, &size ) == JXL_DEC_SUCCESS
                 && size > 0 && size <= ( 16u << 20 ) )
            {
                QByteArray icc ( qsizetype ( size ), Qt::Uninitialized );
                if ( JxlDecoderGetColorAsICCProfile (
                         dec,
                         JXL_COLOR_PROFILE_TARGET_DATA,
                         reinterpret_cast<uint8_t*> ( icc.data () ),
                         size
                     )
                     == JXL_DEC_SUCCESS )
                {
                    auto color = QColorSpace::fromIccProfile ( icc );
                    if ( color.isValid () && color.colorModel () == QColorSpace::ColorModel::Rgb )
                        state->space = color;
                }
            }
            break;
        }
        case JXL_DEC_NEED_IMAGE_OUT_BUFFER:
            if ( supplied
                 || JxlDecoderSetImageOutBuffer ( dec, &fmt, image.bits (), size_t ( image.sizeInBytes () ) )
                        != JXL_DEC_SUCCESS )
                return false;
            supplied = true;
            break;
        case JXL_DEC_FULL_IMAGE:
            if ( !supplied )
                return false;
            state->next = frame + 1;
            if ( state->space.isValid () )
                image.setColorSpace ( state->space );
            return true;
        default:
            state.reset ();
            return false;
        }
    }
}
} // namespace Photo
