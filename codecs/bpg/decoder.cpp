#include "decoder.h"

#include <algorithm>
#include <cmath>
#include <QColorSpace>
#include <type_traits>

namespace bpg
{
namespace
{
bool push ( de265_decoder_context* ctx, QByteArrayView nal )
{
    return de265_push_NAL ( ctx, nal.data (), int ( nal.size () ), 0, nullptr ) == DE265_OK;
}

bool begin ( de265_decoder_context* ctx, const QByteArray& sps )
{
    if ( !ctx )
        return false;
    auto* limits = de265_get_security_limits ( ctx );
    if ( !limits || !limits->version )
        return false;
    limits->max_image_size_pixels = MaxPixels;
    limits->max_NAL_size_bytes    = MaxNalBytes;
    limits->max_SEI_messages      = 16;
    de265_set_parameter_bool ( ctx, DE265_DECODER_PARAM_SUPPRESS_FAULTY_PICTURES, 1 );
    return push ( ctx, vps () ) && push ( ctx, sps );
}

const de265_image* picture ( de265_decoder_context* ctx, const QList<QByteArrayView>& units, int layer )
{
    for ( const auto nal : units )
    {
        if ( layer )
        {
            // Each HEVC context decodes a single independent base layer.
            auto copy = nal.toByteArray ();
            copy[ 1 ] = 1;
            if ( !push ( ctx, copy ) )
                return nullptr;
        }
        else if ( !push ( ctx, nal ) )
        {
            return nullptr;
        }
    }
    de265_push_end_of_frame ( ctx );
    for ( int step = 0; step < units.size () * 2 + 16; ++step )
    {
        int        more   = 0;
        const auto result = de265_decode ( ctx, &more );
        if ( result == DE265_ERROR_WAITING_FOR_INPUT_DATA )
            break;
        if ( result != DE265_OK )
            return nullptr;
        if ( !more )
            break;
    }
    if ( de265_get_warning ( ctx ) != DE265_OK )
        return nullptr;
    return de265_peek_next_picture ( ctx );
}

struct Plane
{
    const uint8_t* data   = nullptr;
    int            stride = 0, width = 0, height = 0;

    bool load ( const de265_image* image, int i, QSize minimum, int depth )
    {
        if ( !image || de265_get_bits_per_pixel ( image, i ) != depth )
            return false;
        width  = de265_get_image_width ( image, i );
        height = de265_get_image_height ( image, i );
        data   = de265_get_image_plane ( image, i, &stride );
        if ( !data || width < minimum.width () || height < minimum.height ()
             || stride < width * ( depth == 8 ? 1 : 2 ) )
            return false;
        // Exclude HEVC block padding when interpolating the last row or column.
        width  = minimum.width ();
        height = minimum.height ();
        return true;
    }

    template <typename Sample>
    int at ( int x, int y ) const
    {
        return reinterpret_cast<const Sample*> ( data + qsizetype ( stride ) * y )[ x ];
    }

    template <typename Sample>
    float interpolated ( int qx, int qy ) const
    {
        qx          = std::clamp ( qx, 0, 4 * ( width - 1 ) );
        qy          = std::clamp ( qy, 0, 4 * ( height - 1 ) );
        const int x = qx / 4, y = qy / 4, dx = qx % 4, dy = qy % 4;
        const int x1 = std::min ( width - 1, x + 1 ), y1 = std::min ( height - 1, y + 1 );
        const int a = ( 4 - dx ) * at<Sample> ( x, y ) + dx * at<Sample> ( x1, y );
        const int b = ( 4 - dx ) * at<Sample> ( x, y1 ) + dx * at<Sample> ( x1, y1 );
        return ( ( 4 - dy ) * a + dy * b ) * ( 1.f / 16.f );
    }
};

template <typename Sample>
void convert ( const File& file, const std::array<Plane, 4>& planes, QImage& out )
{
    const auto& [ luma, cb, cr, auxiliary ] = planes;
    const float scale                       = float ( 1 << ( file.depth - 8 ) );
    const float peak                        = float ( ( 1 << file.depth ) - 1 );
    const float black                       = file.limited ? 16 * scale : 0;
    const float lumaScale                   = 1.f / ( file.limited ? 219 * scale : peak );
    const float chromaScale                 = file.limited && file.matrix != 2 ? 1.f / ( 224 * scale ) : lumaScale;
    const float mid                         = 128 * scale;
    const float kr                          = file.matrix == 3 ? .2126f : file.matrix == 4 ? .2627f : .299f;
    const float kb                          = file.matrix == 3 ? .0722f : file.matrix == 4 ? .0593f : .114f;
    const float kg                          = 1 - kr - kb;
    const float rCr = 2 * ( 1 - kr ), bCb = 2 * ( 1 - kb );
    const float gCr = -kr * rCr / kg, gCb = -kb * bCb / kg;
    const auto  quantize = [] ( float v )
    {
        return int ( std::clamp ( v, 0.f, 1.f ) * ( sizeof ( Sample ) == 1 ? 255.f : 65535.f ) + .5f );
    };
    using Pixel = std::conditional_t<sizeof ( Sample ) == 1, QRgb, QRgba64>;
    for ( int y = 0; y < out.height (); ++y )
    {
        auto*     row = reinterpret_cast<Pixel*> ( out.scanLine ( y ) );
        const int qy  = file.chroma == 1 ? y * 2 - 1 : y * 4;
        for ( int x = 0; x < out.width (); ++x )
        {
            const float value = ( luma.at<Sample> ( x, y ) - black ) * lumaScale;
            float       r = value, g = value, b = value;
            if ( file.chroma )
            {
                const int   qx = 2 * x - !file.cosited;
                const float u  = file.chroma == 3 ? cb.at<Sample> ( x, y ) : cb.interpolated<Sample> ( qx, qy );
                const float v  = file.chroma == 3 ? cr.at<Sample> ( x, y ) : cr.interpolated<Sample> ( qx, qy );
                if ( file.matrix == 1 )
                {
                    b = ( u - black ) * lumaScale;
                    r = ( v - black ) * lumaScale;
                }
                else
                {
                    const float c1 = ( u - mid ) * chromaScale, c2 = ( v - mid ) * chromaScale;
                    if ( file.matrix == 2 )
                    {
                        r += c2 - c1;
                        g += c1;
                        b -= c1 + c2;
                    }
                    else
                    {
                        r += rCr * c2;
                        g += gCb * c1 + gCr * c2;
                        b += bCb * c1;
                    }
                }
            }
            float alpha = 1;
            if ( file.auxiliary )
            {
                const float w = auxiliary.at<Sample> ( x, y ) / peak;
                if ( !file.alpha )
                {
                    r *= w;
                    g *= w;
                    b *= w;
                }
                else
                {
                    alpha = w;
                    if ( file.premultiplied )
                    {
                        if ( w > 0 )
                        {
                            r /= w;
                            g /= w;
                            b /= w;
                        }
                        else
                            r = g = b = 1;
                    }
                }
            }
            if constexpr ( sizeof ( Sample ) == 1 )
                row[ x ] = qRgba ( quantize ( r ), quantize ( g ), quantize ( b ), quantize ( alpha ) );
            else
                row[ x ] = QRgba64::fromRgba64 ( quantize ( r ), quantize ( g ), quantize ( b ), quantize ( alpha ) );
        }
    }
}

bool render ( const File& file, const de265_image* color, const de265_image* aux, QImage& out )
{
    std::array<Plane, 4> planes;
    if ( de265_get_chroma_format ( color ) != file.chroma || !planes[ 0 ].load ( color, 0, file.size, file.depth ) )
        return false;
    if ( file.chroma )
    {
        const QSize chromaSize (
            file.chroma == 3 ? file.size.width () : ( file.size.width () + 1 ) / 2,
            file.chroma == 1 ? ( file.size.height () + 1 ) / 2 : file.size.height ()
        );
        for ( int i : { 1, 2 } )
            if ( !planes[ i ].load ( color, i, chromaSize, file.depth ) )
                return false;
    }
    if ( file.auxiliary
         && ( !aux || de265_get_chroma_format ( aux ) != de265_chroma_mono
              || !planes[ 3 ].load ( aux, 0, file.size, file.depth ) ) )
        return false;
    if ( file.depth == 8 )
        convert<quint8> ( file, planes, out );
    else
        convert<quint16> ( file, planes, out );
    QColorSpace profile;
    if ( !file.profile.isEmpty () )
        profile = QColorSpace::fromIccProfile ( file.profile );
#if QT_VERSION >= QT_VERSION_CHECK( 6, 8, 0 )
    if ( profile.colorModel () != QColorSpace::ColorModel::Rgb )
        profile = {};
#endif
    out.setColorSpace ( profile.isValid () ? profile : QColorSpace ( QColorSpace::SRgb ) );
    return true;
}
} // namespace

bool Decoder::read ( const File& file, int index, QImage& out )
{
    // Inter frames only reference their immediate predecessor. Rebuild on a
    // backward jump without retaining an entire animation's worth of bitmaps.
    const int count = file.auxiliary ? 2 : 1;
    if ( index < next )
        next = 0;
    if ( !next )
    {
        layers = {};
        for ( int i = 0; i < count; ++i )
        {
            layers[ i ].reset ( de265_new_decoder () );
            if ( !begin ( layers[ i ].get (), file.sps[ i ] ) )
                return false;
        }
    }
    for ( ; next <= index; ++next )
    {
        const de265_image* images[ 2 ] = {};
        for ( int i = 0; i < count; ++i )
        {
            images[ i ] = picture ( layers[ i ].get (), file.frames[ next ].units[ i ], i );
            if ( !images[ i ] )
                return false;
        }
        if ( next == index && !render ( file, images[ 0 ], images[ 1 ], out ) )
            return false;
        for ( int i = 0; i < count; ++i )
            de265_release_next_picture ( layers[ i ].get () );
    }
    if ( next == file.frames.size () )
        layers = {};
    return true;
}
} // namespace bpg
