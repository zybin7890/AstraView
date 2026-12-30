// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "nativeheif.h"

#include <cstring>
#include <libheif/heif.h>
#include <libheif/heif_properties.h>
#include <QColorSpace>
#include <QCoreApplication>
#include <QImageReader>
#include <QIODevice>
#include <QLibrary>
#include <QtEndian>

namespace
{
// Resolve the replaceable DLL only for HEIF. A machine without it can still
// load the Qt plugin and use WIC, AVIF and the other independent readers.
struct Api
{
#ifdef Q_OS_WIN
    QLibrary library{ QCoreApplication::applicationDirPath () + "/libheif.dll" };
    bool     ready = library.load ();

    template <class T>
    T symbol ( const char* name, bool& available )
    {
        auto fn = available ? library.resolve ( name ) : nullptr;
        if ( !fn )
            available = false;
        return reinterpret_cast<T> ( fn );
    }
#define HEIF_SYMBOL( name, ok ) decltype ( &heif_##name ) name = symbol<decltype ( &heif_##name )> ( "heif_" #name, ok )
#else
    // Debian provides its own libheif.so.1 and libde265 decoder plugin.
    static constexpr bool ready = true;
#define HEIF_SYMBOL( name, ok ) decltype ( &heif_##name ) name = &heif_##name
#endif
#define HEIF_API( name ) HEIF_SYMBOL ( name, ready )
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
    // Missing optional symbols in a replacement DLL must not disable ordinary HEIF.
    bool gain = ready;
#define GAIN_API( name ) HEIF_SYMBOL ( name, gain )
    GAIN_API ( image_handle_get_list_of_auxiliary_image_IDs );
    GAIN_API ( image_handle_get_auxiliary_image_handle );
    GAIN_API ( image_handle_get_auxiliary_type );
    GAIN_API ( image_handle_release_auxiliary_type );
    GAIN_API ( image_handle_get_metadata_content_type );
    GAIN_API ( image_get_colorspace );
    GAIN_API ( image_get_bits_per_pixel_range );
#undef GAIN_API
#undef HEIF_SYMBOL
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
    heif_image_handle* gain        = nullptr;
    QSize              size;
    bool               rawOrientation = false;
    bool               transformed    = false;
    ~State ()
    {
        if ( gain )
            a.image_handle_release ( gain );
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
    struct Geometry
    {
        int  angle = -1, mirror = -1;
        bool complex = false;
        bool oriented () const
        {
            return angle >= 0 || mirror >= 0;
        }
        bool operator== ( const Geometry& ) const = default;
    };
    Geometry geometry ( const heif_image_handle* h ) const;
    QSize    gainSize;
};

NativeHeif::NativeHeif ()
    : state ( std::make_unique<State> () )
{
}
NativeHeif::~NativeHeif () = default;

bool NativeHeif::parse ( QIODevice* device, const QByteArray& data, QSize& size, int& orientation )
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
    const auto exif = readExif ( a, s.primary );
    const auto g    = s.geometry ( s.primary );
    s.transformed   = g.oriented ();
    if ( !s.transformed )
        orientation = exifOrientation ( exif );
    else if ( !g.complex )
    {
        s.rawOrientation          = true;
        const int     angle       = qMax ( 0, g.angle );
        constexpr int rotations[] = { 0, 7, 3, 4 };
        orientation               = rotations[ angle & 3 ];
        if ( angle & 1 )
            s.size.transpose ();
        if ( g.mirror >= 0 )
            orientation ^= ( g.mirror ^ ( angle & 1 ) ) ? 1 : 2;
    }
    size = s.size;
    if ( device->property ( "astraHeifExif" ).isValid () )
        device->setProperty ( "astraHeifExif", exif );
    if ( device->property ( "astraHeifGainXmp" ).isValid () )
        device->setProperty ( "astraHeifGainXmp", gainMetadata () );
    return true;
}

NativeHeif::State::Geometry NativeHeif::State::geometry ( const heif_image_handle* h ) const
{
    const auto       id = a.image_handle_get_item_id ( h );
    heif_property_id props[ 4 ];
    int              count = a.item_get_transformation_properties ( ctx, id, props, 4 );
    // Use Qt's automatic transform switch for ordinary irot/imir. For
    // composite crop transforms libheif applies the full ordered sequence.
    Geometry g;
    g.complex = count < 0 || count >= 4;
    for ( int i = 0; i < count && i < 4; ++i )
    {
        switch ( a.item_get_property_type ( ctx, id, props[ i ] ) )
        {
        case heif_item_property_type_transform_rotation:
            if ( g.oriented () )
                g.complex = true;
            g.angle = a.item_get_property_transform_rotation_ccw ( ctx, id, props[ i ] ) / 90;
            break;
        case heif_item_property_type_transform_mirror:
            if ( g.mirror >= 0 )
                g.complex = true;
            g.mirror = a.item_get_property_transform_mirror ( ctx, id, props[ i ] );
            break;
        default:
            g.complex = true;
            break;
        }
    }
    return g;
}

QByteArray NativeHeif::gainMetadata ()
{
    auto&       s = *state;
    const auto& a = s.a;
    if ( !a.gain || !s.primary || s.gain || qint64 ( s.size.width () ) * s.size.height () > ( 64LL << 20 )
         || a.image_handle_has_alpha_channel ( s.primary ) )
        return {};

    // The auxl relationship and auxC type belong to the primary image.
    // Never infer a gain map from item order, a thumbnail or arbitrary XMP.
    constexpr auto filter = LIBHEIF_AUX_IMAGE_FILTER_OMIT_ALPHA | LIBHEIF_AUX_IMAGE_FILTER_OMIT_DEPTH;
    heif_item_id   ids[ 17 ];
    const int      count = a.image_handle_get_list_of_auxiliary_image_IDs ( s.primary, filter, ids, 17 );
    if ( count <= 0 || count > 16 )
        return {};
    using Handle = std::unique_ptr<heif_image_handle, decltype ( a.image_handle_release )>;
    Handle gain ( nullptr, a.image_handle_release );
    for ( int i = 0; i < count; ++i )
    {
        heif_image_handle* h     = nullptr;
        const auto         error = a.image_handle_get_auxiliary_image_handle ( s.primary, ids[ i ], &h );
        Handle             candidate ( h, a.image_handle_release );
        if ( error.code || !h )
            return {};
        const char* type = nullptr;
        if ( a.image_handle_get_auxiliary_type ( h, &type ).code || !type )
            return {};
        const bool match = !std::strcmp ( type, "urn:com:apple:photo:2020:aux:hdrgainmap" );
        a.image_handle_release_auxiliary_type ( h, &type );
        if ( !match )
            continue;
        if ( gain )
            return {};
        gain = std::move ( candidate );
    }
    if ( !gain || a.image_handle_has_alpha_channel ( gain.get () ) )
        return {};
    heif_color_profile_nclx* nclx = nullptr;
    if ( !a.image_handle_get_nclx_color_profile ( s.primary, &nclx ).code && nclx )
    {
        const auto transfer = nclx->transfer_characteristics;
        a.nclx_color_profile_free ( nclx );
        if ( transfer == 16 || transfer == 18 ) // PQ / HLG are not SDR base images.
            return {};
    }

    // Return raw, co-sited samples. Qt's orientation toggle applies the
    // primary's transform to both planes, including an Exif-only rotation.
    const auto primary = s.geometry ( s.primary );
    const auto aux     = s.geometry ( gain.get () );
    if ( primary.complex || aux.complex || ( aux.oriented () && aux != primary ) )
        return {};
    auto size = s.dimensions ( gain.get () );
    if ( aux.angle == 1 || aux.angle == 3 )
        size.transpose ();
    if ( size.isEmpty () || qAbs ( 2LL * size.width () - s.size.width () ) > 1
         || qAbs ( 2LL * size.height () - s.size.height () ) > 1 )
        return {};

    // The gain map's own cdsc item is distinct from the primary image's XMP.
    const int packets = a.image_handle_get_list_of_metadata_block_IDs ( gain.get (), "mime", ids, 17 );
    if ( packets <= 0 || packets > 16 )
        return {};
    QByteArray xmp;
    for ( int i = 0; i < packets; ++i )
    {
        const auto mime = a.image_handle_get_metadata_content_type ( gain.get (), ids[ i ] );
        if ( !mime || std::strcmp ( mime, "application/rdf+xml" ) )
            continue;
        const auto bytes = a.image_handle_get_metadata_size ( gain.get (), ids[ i ] );
        if ( !xmp.isEmpty () || bytes == 0 || bytes > ( 64u << 10 ) )
            return {};
        xmp.resize ( qsizetype ( bytes ) );
        if ( a.image_handle_get_metadata ( gain.get (), ids[ i ], xmp.data () ).code )
            return {};
    }
    if ( xmp.isEmpty () )
        return {};
    s.gainSize = size;
    s.gain     = gain.release ();
    return xmp;
}

QImage NativeHeif::readGain () const
{
    const auto& s = *state;
    const auto& a = s.a;
    if ( !s.gain )
        return {};
    std::unique_ptr<heif_decoding_options, decltype ( a.decoding_options_free )> opts (
        a.decoding_options_alloc (),
        a.decoding_options_free
    );
    if ( !opts || opts->version < 10 )
        return {};
    opts->num_codec_threads                     = 1;
    opts->strict_decoding                       = 1;
    opts->ignore_transformations                = 1;
    opts->output_image_nclx_profile_passthrough = 1;
    // Ask for native planes. Requesting grayscale or 8-bit conversion would
    // silently turn unsupported RGB and high-depth images into false matches.
    heif_image* raw   = nullptr;
    const auto  error = a.decode_image ( s.gain, &raw, heif_colorspace_undefined, heif_chroma_undefined, opts.get () );
    std::unique_ptr<heif_image, decltype ( a.image_release )> decoded ( raw, a.image_release );
    if ( error.code || !raw || a.image_get_colorspace ( raw ) != heif_colorspace_monochrome
         || a.image_get_bits_per_pixel_range ( raw, heif_channel_Y ) != 8
         || a.image_get_primary_width ( raw ) != s.gainSize.width ()
         || a.image_get_primary_height ( raw ) != s.gainSize.height () )
        return {};
    size_t     stride = 0;
    const auto pixels = a.image_get_plane_readonly2 ( raw, heif_channel_Y, &stride );
    if ( !pixels || stride < size_t ( s.gainSize.width () ) || stride > INT_MAX )
        return {};
    return QImage ( pixels, s.gainSize.width (), s.gainSize.height (), qsizetype ( stride ), QImage::Format_Grayscale8 )
        .copy ();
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

bool NativeHeif::read ( QIODevice* device, QImage& out, QSize target ) const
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
    if ( !allowed ( s.size ) || !s.decode ( s.primary, s.size, target, out ) )
        return false;
    // Decode the second plane only when the viewer has validated the metadata.
    if ( target == s.size && device->property ( "astraHeifGain" ).isValid () )
        device->setProperty ( "astraHeifGain", readGain () );
    return true;
}
