#include "decoder.h"

#include <algorithm>
#include <cstring>
#include <openjpeg.h>
#include <QColorSpace>

namespace Photo
{
namespace
{
// The stream borrows the immutable file buffer for one header/read pass.
struct Input
{
    const QByteArray& data;
    qsizetype         at = 0;
    static OPJ_SIZE_T read ( void* dst, OPJ_SIZE_T n, void* p )
    {
        auto&      s    = *static_cast<Input*> ( p );
        const auto take = std::min ( n, OPJ_SIZE_T ( s.data.size () - s.at ) );
        if ( !take )
            return OPJ_SIZE_T ( -1 );
        std::memcpy ( dst, s.data.constData () + s.at, take );
        s.at += qsizetype ( take );
        return take;
    }
    static OPJ_OFF_T skip ( OPJ_OFF_T n, void* p )
    {
        auto& s = *static_cast<Input*> ( p );
        if ( n < -s.at || n > s.data.size () - s.at )
            return -1;
        s.at += qsizetype ( n );
        return n;
    }
    static OPJ_BOOL seek ( OPJ_OFF_T n, void* p )
    {
        auto& s = *static_cast<Input*> ( p );
        if ( n < 0 || n > s.data.size () )
            return OPJ_FALSE;
        s.at = qsizetype ( n );
        return OPJ_TRUE;
    }
};

bool dimensions ( const opj_image_t& src, Description& desc )
{
    if ( !src.comps || !src.numcomps || src.numcomps > 4 || src.x1 <= src.x0 || src.y1 <= src.y0
         || src.x1 - src.x0 > 65535 || src.y1 - src.y0 > 65535 )
        return false;
    const QSize s ( int ( src.x1 - src.x0 ), int ( src.y1 - src.y0 ) );
    if ( !validSize ( s ) )
        return false;
    bool deep = false;
    for ( unsigned i = 0; i < src.numcomps; ++i )
    {
        const auto& c = src.comps[ i ];
        if ( !c.dx || !c.dy || !c.prec || c.prec > 16 || !c.w || !c.h || c.w > uint ( s.width () )
             || c.h > uint ( s.height () ) )
            return false;
        deep |= c.prec > 8;
    }
    desc.size   = s;
    desc.pixels = deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888;
    return true;
}

bool pixels ( const opj_image_t& src, QImage& out )
{
    for ( unsigned i = 0; i < src.numcomps; ++i )
        if ( !src.comps[ i ].data )
            return false;
    const bool mono     = src.numcomps <= 2;
    const bool cmyk     = src.color_space == OPJ_CLRSPC_CMYK && src.numcomps == 4;
    const bool ycc      = !mono
                       && ( src.color_space == OPJ_CLRSPC_SYCC
                            || ( src.color_space == OPJ_CLRSPC_UNSPECIFIED
                                 && ( src.comps[ 1 ].dx != src.comps[ 0 ].dx || src.comps[ 1 ].dy != src.comps[ 0 ].dy ) ) );
    const bool hasAlpha = !cmyk && ( src.numcomps == 2 || src.numcomps == 4 );
    const bool deep     = out.depth () == 64;
    const int  max      = deep ? 65535 : 255;
    const auto sample   = [ & ] ( unsigned i, int x, int y )
    {
        const auto&  c   = src.comps[ i ];
        const auto   col = qBound<qint64> ( 0, qint64 ( ( src.x0 + unsigned ( x ) ) / c.dx ) - c.x0, c.w - 1 );
        const auto   row = qBound<qint64> ( 0, qint64 ( ( src.y0 + unsigned ( y ) ) / c.dy ) - c.y0, c.h - 1 );
        const int    top = ( 1 << c.prec ) - 1;
        const qint64 raw = qint64 ( c.data[ row * c.w + col ] ) + ( c.sgnd ? 1ll << ( c.prec - 1 ) : 0 );
        const qint64 v   = std::clamp<qint64> ( raw, 0, top );
        return top == max ? int ( v ) : int ( ( v * max + top / 2 ) / top );
    };
    for ( int y = 0; y < out.height (); ++y )
    {
        auto line = out.scanLine ( y );
        for ( int x = 0; x < out.width (); ++x )
        {
            int       r = sample ( 0, x, y );
            int       g = mono ? r : sample ( 1, x, y ), b = mono ? r : sample ( 2, x, y );
            const int a = hasAlpha ? sample ( src.numcomps - 1, x, y ) : max;
            if ( ycc )
            {
                const double l = r, u = g - ( max + 1 ) / 2, v = b - ( max + 1 ) / 2;
                r = qBound ( 0, qRound ( l + 1.402 * v ), max );
                g = qBound ( 0, qRound ( l - 0.344136 * u - 0.714136 * v ), max );
                b = qBound ( 0, qRound ( l + 1.772 * u ), max );
            }
            else if ( cmyk )
            {
                const qint64 k = max - sample ( 3, x, y );
                r              = int ( ( max - r ) * k / max );
                g              = int ( ( max - g ) * k / max );
                b              = int ( ( max - b ) * k / max );
            }
            if ( deep )
                reinterpret_cast<QRgba64*> ( line )[ x ] = QRgba64::fromRgba64 ( r, g, b, a );
            else
            {
                line[ x * 4 ]     = uchar ( r );
                line[ x * 4 + 1 ] = uchar ( g );
                line[ x * 4 + 2 ] = uchar ( b );
                line[ x * 4 + 3 ] = uchar ( a );
            }
        }
    }
    if ( src.icc_profile_buf && src.icc_profile_len && src.icc_profile_len <= ( 16u << 20 ) )
    {
        const QByteArray bytes ( reinterpret_cast<const char*> ( src.icc_profile_buf ), src.icc_profile_len );
        const auto       color = QColorSpace::fromIccProfile ( bytes );
        if ( color.isValid () && color.colorModel () == QColorSpace::ColorModel::Rgb )
            out.setColorSpace ( color );
    }
    return true;
}
} // namespace

bool wavelet ( const QByteArray& bytes, Description& info, QImage* out )
{
    Input      input{ bytes };
    const auto fmt = uchar ( bytes.front () ) == 0xff ? OPJ_CODEC_J2K : OPJ_CODEC_JP2;
    std::unique_ptr<opj_codec_t, decltype ( &opj_destroy_codec )> decoder (
        opj_create_decompress ( fmt ),
        opj_destroy_codec
    );
    std::unique_ptr<opj_stream_t, decltype ( &opj_stream_destroy )> stream (
        opj_stream_default_create ( OPJ_TRUE ),
        opj_stream_destroy
    );
    if ( !decoder || !stream )
        return false;
    opj_stream_set_user_data ( stream.get (), &input, nullptr );
    opj_stream_set_user_data_length ( stream.get (), OPJ_UINT64 ( bytes.size () ) );
    opj_stream_set_read_function ( stream.get (), Input::read );
    opj_stream_set_skip_function ( stream.get (), Input::skip );
    opj_stream_set_seek_function ( stream.get (), Input::seek );
    opj_dparameters_t cfg;
    opj_set_default_decoder_parameters ( &cfg );
    if ( !opj_setup_decoder ( decoder.get (), &cfg ) )
        return false;
    opj_image_t* raw = nullptr;
    bool         ok  = opj_read_header ( stream.get (), decoder.get (), &raw );
    std::unique_ptr<opj_image_t, decltype ( &opj_image_destroy )> image ( raw, opj_image_destroy );
    if ( !ok || !image || !dimensions ( *image, info ) )
        return false;
    if ( !out )
        return true;
    if ( !opj_decode ( decoder.get (), stream.get (), image.get () )
         || !opj_end_decompress ( decoder.get (), stream.get () ) )
        return false;
    // Applying a palette during decode can change the component list.
    if ( !dimensions ( *image, info ) || out->size () != info.size || out->format () != info.pixels )
        return false;
    return pixels ( *image, *out );
}
} // namespace Photo
