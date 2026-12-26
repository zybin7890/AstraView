// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "nativeheif.h"

#include <cstring>
#include <libheif/heif.h>
#include <libheif/heif_properties.h>
#include <QColorSpace>
#include <QCoreApplication>
#include <QImageReader>
#include <QLibrary>
#include <QtEndian>

namespace
{
// Resolve the replaceable DLL only for HEIF. A machine without it can still
// load the Qt plugin and use WIC, AVIF and the other independent readers.
struct Api
{
    QLibrary library{ QCoreApplication::applicationDirPath () + "/libheif.dll" };
    bool     ready = library.load ();

    template <class T>
    T symbol ( const char* name )
    {
        auto fn = ready ? library.resolve ( name ) : nullptr;
        if ( !fn )
            ready = false;
        return reinterpret_cast<T> ( fn );
    }
#define HEIF_API( name ) decltype ( &heif_##name ) name = symbol<decltype ( &heif_##name )> ( "heif_" #name )
    HEIF_API ( init );
    HEIF_API ( deinit );
    HEIF_API ( context_alloc );
    HEIF_API ( context_free );
    HEIF_API ( context_get_security_limits );
    HEIF_API ( context_set_max_decoding_threads );
    HEIF_API ( context_read_from_memory_without_copy );
    HEIF_API ( context_get_primary_image_handle );
    HEIF_API ( image_handle_release );
    HEIF_API ( image_handle_get_width );
    HEIF_API ( image_handle_get_height );
    HEIF_API ( image_handle_get_item_id );
    HEIF_API ( image_handle_has_alpha_channel );
    HEIF_API ( image_handle_get_list_of_thumbnail_IDs );
    HEIF_API ( image_handle_get_thumbnail );
    HEIF_API ( image_handle_get_list_of_metadata_block_IDs );
    HEIF_API ( image_handle_get_metadata_size );
    HEIF_API ( image_handle_get_metadata );
    HEIF_API ( image_handle_get_raw_color_profile_size );
    HEIF_API ( image_handle_get_raw_color_profile );
    HEIF_API ( image_handle_get_nclx_color_profile );
    HEIF_API ( nclx_color_profile_free );
    HEIF_API ( item_get_transformation_properties );
    HEIF_API ( item_get_property_type );
    HEIF_API ( item_get_property_transform_rotation_ccw );
    HEIF_API ( item_get_property_transform_mirror );
    HEIF_API ( decoding_options_alloc );
    HEIF_API ( decoding_options_free );
    HEIF_API ( decode_image );
    HEIF_API ( image_release );
    HEIF_API ( image_get_primary_width );
    HEIF_API ( image_get_primary_height );
    HEIF_API ( image_get_plane_readonly2 );
    HEIF_API ( image_is_premultiplied_alpha );
#undef HEIF_API
};

const Api& api ()
{
    static const Api functions;
    return functions;
}

QByteArray readExif ( const Api& a, const heif_image_handle* handle )
{
    heif_item_id id;
    if ( a.image_handle_get_list_of_metadata_block_IDs ( handle, "Exif", &id, 1 ) != 1 )
        return {};
    const auto size = a.image_handle_get_metadata_size ( handle, id );
    if ( size < 12 || size > 65537 )
        return {};
    QByteArray bytes ( qsizetype ( size ), Qt::Uninitialized );
    if ( a.image_handle_get_metadata ( handle, id, bytes.data () ).code )
        return {};
    // The four-byte offset is relative to the byte after the offset field.
    const auto offset = qFromBigEndian<quint32> ( bytes.constData () );
    if ( offset > size - 12 || size - 4 - offset > 65527 )
        return {};
    bytes.remove ( 0, 4 + offset );
    if ( !QByteArrayView ( bytes ).startsWith ( QByteArrayView ( "II*\0", 4 ) )
         && !QByteArrayView ( bytes ).startsWith ( QByteArrayView ( "MM\0*", 4 ) ) )
        return {};
    return bytes;
}

int exifOrientation ( QByteArrayView tiff )
{
    if ( tiff.size () < 8 )
        return 0;
    const bool le  = tiff.startsWith ( "II" );
    auto       u16 = [ & ] ( qsizetype p )
    {
        return le ? qFromLittleEndian<quint16> ( tiff.data () + p ) : qFromBigEndian<quint16> ( tiff.data () + p );
    };
    auto u32 = [ & ] ( qsizetype p )
    {
        return le ? qFromLittleEndian<quint32> ( tiff.data () + p ) : qFromBigEndian<quint32> ( tiff.data () + p );
    };
    const qsizetype dir = u32 ( 4 );
    if ( dir < 8 || dir > tiff.size () - 2 )
        return 0;
    const int count = u16 ( dir );
    if ( 12 * count > tiff.size () - dir - 2 )
        return 0;
    for ( int i = 0; i < count; ++i )
    {
        auto p = dir + 2 + 12 * i;
        if ( u16 ( p ) == 274 && u16 ( p + 2 ) == 3 && u32 ( p + 4 ) == 1 )
        {
            constexpr int qt[]  = { 0, 0, 1, 3, 2, 6, 4, 5, 7 };
            const auto    value = u16 ( p + 8 );
            return value < 9 ? qt[ value ] : 0;
        }
    }
    return 0;
}

QColorSpace profile ( const Api& a, const heif_image_handle* handle )
{
    auto bytes = a.image_handle_get_raw_color_profile_size ( handle );
    if ( bytes && bytes <= ( 4u << 20 ) )
    {
        QByteArray icc ( qsizetype ( bytes ), Qt::Uninitialized );
        if ( !a.image_handle_get_raw_color_profile ( handle, icc.data () ).code )
        {
            auto c = QColorSpace::fromIccProfile ( icc );
            if ( c.isValid () && c.colorModel () == QColorSpace::ColorModel::Rgb )
                return c;
        }
    }
    heif_color_profile_nclx* nclx = nullptr;
    if ( !a.image_handle_get_nclx_color_profile ( handle, &nclx ).code && nclx )
    {
        auto primaries = nclx->color_primaries;
        auto transfer  = nclx->transfer_characteristics;
        a.nclx_color_profile_free ( nclx );
        if ( primaries == heif_color_primaries_SMPTE_EG_432_1 && ( transfer == 13 || transfer == 1 || transfer == 2 ) )
            return QColorSpace::DisplayP3;
    }
    return {};
}
} // namespace

struct NativeHeif::State
{
    const Api&         a           = api ();
    bool               initialized = a.ready && !a.init ( nullptr ).code;
    heif_context*      ctx         = initialized ? a.context_alloc () : nullptr;
    heif_image_handle* primary     = nullptr;
    QSize              size;
    bool               rawOrientation = false;
    bool               transformed    = false;
    ~State ()
    {
        if ( primary )
            a.image_handle_release ( primary );
        if ( ctx )
            a.context_free ( ctx );
        if ( initialized )
            a.deinit ();
    }
    QSize dimensions ( const heif_image_handle* h ) const
    {
        return { a.image_handle_get_width ( h ), a.image_handle_get_height ( h ) };
    }
    bool decode ( const heif_image_handle* h, QSize expected, QSize target, QImage& out ) const;
};

NativeHeif::NativeHeif ()
    : state ( std::make_unique<State> () )
{
}
NativeHeif::~NativeHeif () = default;

bool NativeHeif::parse ( const QByteArray& data, QSize& size, int& orientation )
{
    auto&       s = *state;
    const auto& a = s.a;
    if ( !s.ctx )
        return false;
    auto limits = a.context_get_security_limits ( s.ctx );
    if ( !limits || limits->version < 2 )
        return false;
    limits->max_image_size_pixels  = 128u << 20;
    limits->max_color_profile_size = 4u << 20;
    limits->max_memory_block_size  = 512u << 20;
    limits->max_total_memory       = 1024u << 20;
    limits->max_number_of_tiles    = 4096;
    a.context_set_max_decoding_threads ( s.ctx, 2 );
    if ( a.context_read_from_memory_without_copy ( s.ctx, data.constData (), data.size (), nullptr ).code
         || a.context_get_primary_image_handle ( s.ctx, &s.primary ).code || !s.primary )
        return false;
    s.size = s.dimensions ( s.primary );
    if ( s.size.isEmpty () || qMax ( s.size.width (), s.size.height () ) > 65535
         || qint64 ( s.size.width () ) * s.size.height () > ( 128LL << 20 ) )
        return false;
    exif                = readExif ( a, s.primary );
    const auto       id = a.image_handle_get_item_id ( s.primary );
    heif_property_id props[ 4 ];
    int              count = a.item_get_transformation_properties ( s.ctx, id, props, 4 );
    // Use Qt's automatic transform switch for ordinary irot/imir. For
    // composite crop transforms libheif applies the full ordered sequence.
    int  angle = -1, mirror = -1;
    bool complex = count >= 4;
    for ( int i = 0; i < count && i < 4; ++i )
    {
        switch ( a.item_get_property_type ( s.ctx, id, props[ i ] ) )
        {
        case heif_item_property_type_transform_rotation:
            if ( angle >= 0 || mirror >= 0 )
                complex = true;
            angle = a.item_get_property_transform_rotation_ccw ( s.ctx, id, props[ i ] ) / 90;
            break;
        case heif_item_property_type_transform_mirror:
            if ( mirror >= 0 )
                complex = true;
            mirror = a.item_get_property_transform_mirror ( s.ctx, id, props[ i ] );
            break;
        default:
            complex = true;
            break;
        }
    }
    s.transformed = angle >= 0 || mirror >= 0;
    if ( !s.transformed )
        orientation = exifOrientation ( exif );
    else if ( !complex )
    {
        s.rawOrientation = true;
        if ( angle < 0 )
            angle = 0;
        constexpr int rotations[] = { 0, 7, 3, 4 };
        orientation               = rotations[ angle & 3 ];
        if ( angle & 1 )
            s.size.transpose ();
        if ( mirror >= 0 )
            orientation ^= ( mirror ^ ( angle & 1 ) ) ? 1 : 2;
    }
    size = s.size;
    return true;
}

bool NativeHeif::State::decode ( const heif_image_handle* h, QSize expected, QSize target, QImage& out ) const
{
    const auto                                                                   color = profile ( a, h );
    std::unique_ptr<heif_decoding_options, decltype ( a.decoding_options_free )> opts (
        a.decoding_options_alloc (),
        a.decoding_options_free
    );
    if ( !opts || opts->version < 10 )
        return false;
    opts->convert_hdr_to_8bit    = 1;
    opts->num_codec_threads      = 1;
    opts->strict_decoding        = 1;
    opts->ignore_transformations = h == primary && rawOrientation;
    // v10 defaults to sRGB. Retain actual RGB samples when tagging ICC or P3.
    opts->output_image_nclx_profile_passthrough = color.isValid ();
    heif_image* decoded                         = nullptr;
    auto        error = a.decode_image ( h, &decoded, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, opts.get () );
    std::unique_ptr<heif_image, decltype ( a.image_release )> image ( decoded, a.image_release );
    if ( error.code || !decoded || expected.width () != a.image_get_primary_width ( decoded )
         || expected.height () != a.image_get_primary_height ( decoded ) )
        return false;
    size_t     stride = 0;
    const auto pixels = a.image_get_plane_readonly2 ( decoded, heif_channel_interleaved, &stride );
    if ( !pixels || stride < size_t ( expected.width () ) * 4 || stride > INT_MAX )
        return false;
    const auto format =
        a.image_is_premultiplied_alpha ( decoded ) ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_RGBA8888;
    // This read-only view never escapes the decoded image's lifetime.
    QImage view ( pixels, expected.width (), expected.height (), qsizetype ( stride ), format );
    if ( view.isNull () )
        return false;
    out = target == expected ? view.copy () : view.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    if ( out.isNull () )
        return false;
    out.setColorSpace ( color.isValid () ? color : QColorSpace ( QColorSpace::SRgb ) );
    return true;
}

bool NativeHeif::read ( QImage& out, QSize target ) const
{
    const auto& s       = *state;
    const auto& a       = s.a;
    auto        limit   = QImageReader::allocationLimit ();
    auto        allowed = [ limit ] ( QSize dims )
    {
        return !dims.isEmpty ()
            && ( limit <= 0 || qint64 ( dims.width () ) * dims.height () * 4 <= qint64 ( limit ) * 1024 * 1024 );
    };
    if ( !allowed ( target ) )
        return false;
    // Only use an embedded preview when its orientation, aspect and alpha
    // requirements agree. A corrupt or too-small thumbnail is non-fatal.
    if ( !s.transformed && target.width () < s.size.width () && !a.image_handle_has_alpha_channel ( s.primary ) )
    {
        heif_item_id ids[ 8 ];
        const int    count = a.image_handle_get_list_of_thumbnail_IDs ( s.primary, ids, 8 );
        for ( int i = 0; i < count && i < 8; ++i )
        {
            heif_image_handle* thumb = nullptr;
            if ( a.image_handle_get_thumbnail ( s.primary, ids[ i ], &thumb ).code || !thumb )
                continue;
            std::unique_ptr<heif_image_handle, decltype ( a.image_handle_release )> ref (
                thumb,
                a.image_handle_release
            );
            const auto dims = s.dimensions ( thumb );
            if ( dims.width () >= target.width () && dims.height () >= target.height ()
                 && dims.width () < s.size.width () && dims.height () <= s.size.height ()
                 && qint64 ( dims.width () ) * s.size.height () == qint64 ( dims.height () ) * s.size.width ()
                 && allowed ( dims ) && s.decode ( thumb, dims, target, out ) )
                return true;
        }
    }
    return allowed ( s.size ) && s.decode ( s.primary, s.size, target, out );
}
