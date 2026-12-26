#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <OpenEXR/openexr.h>
#include <QByteArray>
#include <QColorSpace>
#include <QColorTransform>
#include <QImageIOPlugin>
#include <QIODevice>
#include <QMap>
#include <QScopeGuard>
#include <QtGui/qrgbafloat.h>
#include <QVariant>
#include <vector>

namespace
{
constexpr int    maxSide       = 131072;
constexpr qint64 maxPixels     = 128LL * 1024 * 1024;
constexpr size_t maxChunkBytes = 128ULL * 1024 * 1024;

bool validSize ( QSize size )
{
    return !size.isEmpty () && size.width () <= maxSide && size.height () <= maxSide
        && qint64 ( size.width () ) * size.height () <= maxPixels;
}

bool signature ( QIODevice* io )
{
    return io && io->isReadable () && !io->isSequential ()
        && io->peek ( 5 ) == QByteArrayView ( "\x76\x2f\x31\x01\x02", 5 );
}

// Core supplies absolute byte offsets. Keep them relative to the starting
// position of the image, including when it lives in an archive's QBuffer.
struct Stream
{
    QIODevice*     io     = nullptr;
    qint64         base   = 0;
    qint64         length = 0;
    static int64_t size ( exr_const_context_t, void* p )
    {
        return static_cast<Stream*> ( p )->length;
    }
    static int64_t read (
        exr_const_context_t,
        void*    p,
        void*    data,
        uint64_t count,
        uint64_t offset,
        exr_stream_error_func_ptr_t
    )
    {
        const auto& s = *static_cast<Stream*> ( p );
        if ( offset > uint64_t ( s.length ) )
            return -1;
        const auto n = std::min ( count, uint64_t ( s.length ) - offset );
        if ( !n )
            return 0;
        if ( n > maxChunkBytes )
            return -1;
        const auto pos = s.base + qint64 ( offset );
        if ( s.io->pos () != pos && !s.io->seek ( pos ) )
            return -1;
        return s.io->read ( static_cast<char*> ( data ), qint64 ( n ) );
    }
};

struct Channels
{
    int  red = -1, green = -1, blue = -1, alpha = -1, luma = -1;
    bool rgb () const
    {
        return red >= 0 && green >= 0 && blue >= 0;
    }
};

struct Frame
{
    Stream               stream;
    exr_context_t        ctx  = nullptr;
    int                  part = -1;
    QSize                size;
    exr_attr_box2i_t     window{};
    bool                 tiled  = false;
    int                  blockW = 0, blockH = 0;
    std::array<int, 4>   index{};
    std::array<float, 4> scale{ 1, 1, 1, 1 };
    bool                 gray = false;
    QColorTransform      transform;
    QString              layer, depth;

    ~Frame ()
    {
        if ( ctx )
            exr_finish ( &ctx );
    }
    QImage::Format format () const
    {
        return index[ 3 ] >= 0 ? QImage::Format_RGBA64 : QImage::Format_RGBX64;
    }
    bool selectChannels ( const exr_attr_chlist_t& list )
    {
        if ( list.num_channels < 1 || list.num_channels > 256 )
            return false;
        QMap<QByteArray, Channels> groups;
        for ( int i = 0; i < list.num_channels; ++i )
        {
            const auto& c = list.entries[ i ];
            if ( c.x_sampling != 1 || c.y_sampling != 1 )
                continue;
            const auto name  = QByteArray::fromRawData ( c.name.str, c.name.length );
            const auto sep   = name.lastIndexOf ( '.' );
            const auto key   = name.mid ( sep + 1 ).toUpper ();
            auto&      group = groups[ sep < 0 ? QByteArray{} : name.left ( sep ) ];
            if ( key == "R" || key == "RED" )
                group.red = i;
            else if ( key == "G" || key == "GREEN" )
                group.green = i;
            else if ( key == "B" || key == "BLUE" )
                group.blue = i;
            else if ( key == "A" || key == "ALPHA" )
                group.alpha = i;
            else if ( key == "Y" )
                group.luma = i;
        }
        int best = -1;
        for ( auto it = groups.cbegin (); it != groups.cend (); ++it )
        {
            const auto& g = it.value ();
            if ( !g.rgb () && g.luma < 0 )
                continue;
            const auto key   = it.key ().toLower ();
            const int  score = ( g.rgb () ? 10 : 0 )
                             + ( key.isEmpty ()                                   ? 4
                                 : key == "beauty" || key.endsWith ( "combined" ) ? 3
                                 : key == "rgba"                                  ? 2
                                                                                  : 1 );
            if ( score <= best )
                continue;
            best  = score;
            layer = QString::fromUtf8 ( it.key () );
            gray  = !g.rgb ();
            index = { gray ? g.luma : g.red, gray ? -1 : g.green, gray ? -1 : g.blue, g.alpha };
        }
        if ( best < 0 )
            return false;
        QStringList types;
        for ( int c = 0; c < 4; ++c )
            if ( index[ c ] >= 0 )
            {
                const auto type = list.entries[ index[ c ] ].pixel_type;
                if ( type == EXR_PIXEL_UINT )
                    scale[ c ] = 1.f / 4294967295.f;
                types.append ( type == EXR_PIXEL_HALF ? "HALF" : type == EXR_PIXEL_FLOAT ? "FLOAT" : "UINT" );
            }
        types.removeDuplicates ();
        depth = types.join ( '/' );
        return true;
    }
    bool open ( QIODevice* io )
    {
        stream = { io, io->pos (), io->size () - io->pos () };
        if ( stream.base < 0 || stream.length < 8 )
            return false;
        const auto rewind = qScopeGuard (
            [ & ]
            {
                io->seek ( stream.base );
            }
        );
        exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
        init.user_data                 = &stream;
        init.read_fn                   = Stream::read;
        init.size_fn                   = Stream::size;
        init.error_handler_fn          = [] ( exr_const_context_t, exr_result_t, const char* )
        {
        };
        init.alloc_fn = [] ( size_t bytes ) -> void*
        {
            return bytes <= maxChunkBytes ? std::malloc ( bytes ) : nullptr;
        };
        init.free_fn         = std::free;
        init.max_image_width = init.max_image_height = maxSide;
        init.max_tile_width = init.max_tile_height = 4096;
        init.flags = EXR_CONTEXT_FLAG_STRICT_HEADER | EXR_CONTEXT_FLAG_DISABLE_CHUNK_RECONSTRUCTION;
        if ( exr_start_read ( &ctx, "image.exr", &init ) != EXR_ERR_SUCCESS )
            return false;
        int parts = 0;
        if ( exr_get_count ( ctx, &parts ) || parts < 1 || parts > 1024 )
            return false;
        for ( int i = 0; i < parts; ++i )
        {
            exr_storage_t            storage;
            const exr_attr_chlist_t* list = nullptr;
            if ( exr_get_storage ( ctx, i, &storage )
                 || ( storage != EXR_STORAGE_SCANLINE && storage != EXR_STORAGE_TILED )
                 || exr_get_channels ( ctx, i, &list ) || !list || !selectChannels ( *list ) )
                continue;
            part  = i;
            tiled = storage == EXR_STORAGE_TILED;
            break;
        }
        if ( part < 0 || exr_get_data_window ( ctx, part, &window ) )
            return false;
        const qint64 w = qint64 ( window.max.x ) - window.min.x + 1, h = qint64 ( window.max.y ) - window.min.y + 1;
        if ( w <= 0 || h <= 0 || w > maxSide || h > maxSide )
            return false;
        size = QSize ( int ( w ), int ( h ) );
        if ( !validSize ( size ) )
            return false;
        int32_t chunks = 0;
        if ( exr_get_chunk_count ( ctx, part, &chunks ) || chunks < 1 || chunks > 4 * 1024 * 1024 )
            return false;
        blockW = size.width ();
        if ( tiled )
        {
            if ( exr_get_tile_sizes ( ctx, part, 0, 0, &blockW, &blockH ) )
                return false;
        }
        else if ( exr_get_scanlines_per_chunk ( ctx, part, &blockH ) )
            return false;
        if ( blockW <= 0 || blockH <= 0 || blockW > maxSide || blockH > maxSide
             || qint64 ( std::min ( blockW, size.width () ) ) * std::min ( blockH, size.height () )
                    > maxChunkBytes / sizeof ( QRgbaFloat32 ) )
            return false;
        exr_attr_chromaticities_t p{};
        if ( !gray && !exr_attr_get_chromaticities ( ctx, part, "chromaticities", &p ) )
        {
            const QColorSpace source (
                { p.white_x, p.white_y },
                { p.red_x, p.red_y },
                { p.green_x, p.green_y },
                { p.blue_x, p.blue_y },
                QColorSpace::TransferFunction::Linear
            );
            if ( source.isValid () )
                transform = source.transformationToColorSpace ( QColorSpace::SRgbLinear );
        }
        return true;
    }
};

float finite ( float v )
{
    return std::isfinite ( v ) ? v : 0.f;
}

quint16 srgb ( float value )
{
    // Index by linear light, then apply the sRGB transfer once. The table is
    // initialized on the first actual read, never during format discovery.
    static const auto table = []
    {
        std::array<quint16, 65536> values;
        for ( int i = 0; i <= 65535; ++i )
        {
            const double v       = i / 65535.;
            const double encoded = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow ( v, 1. / 2.4 ) - .055;
            values[ i ]          = quint16 ( std::lround ( encoded * 65535 ) );
        }
        return values;
    }();
    return table[ size_t ( std::clamp ( finite ( value ), 0.f, 1.f ) * 65535.f + .5f ) ];
}

QRgba64 display ( QRgbaFloat32 c )
{
    // OpenEXR color is associated with alpha. Qt RGBA64 holds straight sRGB.
    const float inv = c.a > 0 ? 1.f / c.a : 1.f;
    return QRgba64::fromRgba64 (
        srgb ( c.r * inv ),
        srgb ( c.g * inv ),
        srgb ( c.b * inv ),
        quint16 ( std::clamp ( c.a, 0.f, 1.f ) * 65535.f + .5f )
    );
}

// A source pixel contributes to each output cell it overlaps. Average in
// linear premultiplied space so translucent edges do not get dark fringes.
struct Span
{
    qint64 begin, end;
    int    first, last, step;
    Span ( int x, int src, int dst )
        : begin ( qint64 ( x ) * dst )
        , end ( begin + dst )
        , first ( int ( begin / src ) )
        , last ( int ( ( end - 1 ) / src ) )
        , step ( src )
    {
    }
    float weight ( int i ) const
    {
        const auto start = qint64 ( i ) * step;
        return float ( std::min ( end, start + step ) - std::max ( begin, start ) ) / float ( step );
    }
};

bool decode ( const Frame& frame, QImage& out )
{
    const auto source = frame.size, target = out.size ();
    QImage     sums;
    if ( source != target )
    {
        if ( qint64 ( target.width () ) * target.height () > maxChunkBytes / sizeof ( QRgbaFloat32 )
             || !QImageIOHandler::allocateImage ( target, QImage::Format_RGBA32FPx4, &sums ) )
            return false;
        sums.fill ( Qt::transparent );
    }
    std::vector<QRgbaFloat32> buffer;
    const auto                ctx      = frame.ctx;
    const int                 part     = frame.part;
    const bool                convert  = !frame.transform.isIdentity ();
    exr_decode_pipeline_t     pipeline = EXR_DECODE_PIPELINE_INITIALIZER;
    bool                      started  = false;
    const auto                cleanup  = qScopeGuard (
        [ & ]
        {
            exr_decoding_destroy ( ctx, &pipeline );
        }
    );
    for ( int y = 0; y < source.height (); y += frame.blockH )
    {
        for ( int x = 0; x < source.width (); x += frame.blockW )
        {
            exr_chunk_info_t chunk{};
            if ( frame.tiled )
            {
                if ( exr_read_tile_chunk_info ( ctx, part, x / frame.blockW, y / frame.blockH, 0, 0, &chunk ) )
                    return false;
            }
            else if ( exr_read_scanline_chunk_info ( ctx, part, frame.window.min.y + y, &chunk ) )
                return false;
            if ( chunk.width != std::min ( frame.blockW, source.width () - x )
                 || chunk.height != std::min ( frame.blockH, source.height () - y )
                 || chunk.unpacked_size > maxChunkBytes || chunk.packed_size > maxChunkBytes
                 || chunk.data_offset > uint64_t ( frame.stream.length )
                 || chunk.packed_size > uint64_t ( frame.stream.length ) - chunk.data_offset )
                return false;
            if ( !started )
            {
                if ( exr_decoding_initialize ( ctx, part, &chunk, &pipeline ) )
                    return false;
                started = true;
            }
            else if ( exr_decoding_update ( ctx, part, &chunk, &pipeline ) )
                return false;
            buffer.assign ( size_t ( chunk.width ) * chunk.height, QRgbaFloat32{ 0, 0, 0, 1 } );
            for ( int c = 0; c < 4; ++c )
            {
                const int index = frame.index[ c ];
                if ( index < 0 )
                    continue;
                if ( index >= pipeline.channel_count )
                    return false;
                auto& channel = pipeline.channels[ index ];
                if ( channel.width != chunk.width || channel.height != chunk.height )
                    return false;
                channel.user_data_type         = EXR_PIXEL_FLOAT;
                channel.user_bytes_per_element = sizeof ( float );
                channel.user_pixel_stride      = sizeof ( QRgbaFloat32 );
                channel.user_line_stride       = chunk.width * sizeof ( QRgbaFloat32 );
                channel.decode_to_ptr          = reinterpret_cast<uint8_t*> ( buffer.data () ) + c * sizeof ( float );
            }
            if ( exr_decoding_choose_default_routines ( ctx, part, &pipeline )
                 || exr_decoding_run ( ctx, part, &pipeline ) )
                return false;
            for ( int row = 0; row < chunk.height; ++row )
            {
                auto*      pixels = sums.isNull () ? reinterpret_cast<QRgba64*> ( out.scanLine ( y + row ) ) : nullptr;
                const Span sy ( y + row, source.height (), target.height () );
                for ( int col = 0; col < chunk.width; ++col )
                {
                    auto c = buffer[ size_t ( row ) * chunk.width + col ];
                    c.r    = finite ( c.r ) * frame.scale[ 0 ];
                    c.g    = frame.gray ? c.r : finite ( c.g ) * frame.scale[ 1 ];
                    c.b    = frame.gray ? c.r : finite ( c.b ) * frame.scale[ 2 ];
                    c.a    = std::clamp ( finite ( c.a ) * frame.scale[ 3 ], 0.f, 1.f );
                    if ( convert )
                        c = frame.transform.map ( c );
                    if ( pixels )
                    {
                        pixels[ x + col ] = display ( c );
                        continue;
                    }
                    const Span sx ( x + col, source.width (), target.width () );
                    for ( int dy = sy.first; dy <= sy.last; ++dy )
                    {
                        auto*      dst = reinterpret_cast<QRgbaFloat32*> ( sums.scanLine ( dy ) );
                        const auto wy  = sy.weight ( dy );
                        for ( int dx = sx.first; dx <= sx.last; ++dx )
                        {
                            const float weight = wy * sx.weight ( dx );
                            dst[ dx ].r += c.r * weight;
                            dst[ dx ].g += c.g * weight;
                            dst[ dx ].b += c.b * weight;
                            dst[ dx ].a += c.a * weight;
                        }
                    }
                }
            }
        }
    }
    if ( !sums.isNull () )
    {
        for ( int y = 0; y < target.height (); ++y )
        {
            auto*       dst = reinterpret_cast<QRgba64*> ( out.scanLine ( y ) );
            const auto* src = reinterpret_cast<const QRgbaFloat32*> ( sums.constScanLine ( y ) );
            for ( int x = 0; x < target.width (); ++x )
                dst[ x ] = display ( src[ x ] );
        }
    }
    out.setColorSpace ( QColorSpace::SRgb );
    out.setText ( "OpenEXR Source", frame.depth );
    if ( !frame.layer.isEmpty () )
        out.setText ( "OpenEXR Layer", frame.layer );
    return true;
}

class ExrHandler final : public QImageIOHandler
{
    mutable std::unique_ptr<Frame> frame;
    mutable bool                   probed   = false;
    bool                           consumed = false;
    QSize                          scaled;
    bool                           parsed () const
    {
        if ( probed )
            return bool ( frame );
        probed = true;
        if ( !signature ( device () ) )
            return false;
        try
        {
            auto work = std::make_unique<Frame> ();
            if ( !work->open ( device () ) )
                return false;
            frame = std::move ( work );
        }
        catch ( const std::bad_alloc& )
        {
            return false;
        }
        setFormat ( "exr" );
        return true;
    }

public:
    bool canRead () const override
    {
        return !consumed && parsed ();
    }
    bool supportsOption ( ImageOption opt ) const override
    {
        return opt == Size || opt == ScaledSize || opt == ImageFormat;
    }
    QVariant option ( ImageOption opt ) const override
    {
        if ( opt == ScaledSize )
            return scaled;
        if ( opt == Size && parsed () )
            return frame->size;
        if ( opt == ImageFormat && parsed () )
            return int ( frame->format () );
        return {};
    }
    void setOption ( ImageOption opt, const QVariant& value ) override
    {
        if ( opt == ScaledSize )
            scaled = value.toSize ();
    }
    int imageCount () const override
    {
        return parsed () ? 1 : 0;
    }
    int currentImageNumber () const override
    {
        return consumed ? 0 : -1;
    }
    bool read ( QImage* image ) override
    {
        if ( !image || !canRead () )
            return false;
        consumed          = true;
        const auto target = scaled.isValid () ? scaled : frame->size;
        if ( !validSize ( target ) || qint64 ( target.width () ) * target.height () > 64LL * 1024 * 1024 )
            return false;
        QImage result;
        try
        {
            if ( !allocateImage ( target, frame->format (), &result ) || !decode ( *frame, result ) )
                return false;
        }
        catch ( const std::bad_alloc& )
        {
            return false;
        }
        *image = std::move ( result );
        return true;
    }
};
} // namespace

class AstraExr final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "exr.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& format ) const override
    {
        if ( !device || !device->isOpen () || !device->size () )
            return format.toLower () == "exr" ? CanRead : Capabilities{};
        return signature ( device ) ? CanRead : Capabilities{};
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& ) const override
    {
        auto* handler = new ExrHandler;
        handler->setDevice ( device );
        handler->setFormat ( "exr" );
        return handler;
    }
};
#include "exr.moc"
