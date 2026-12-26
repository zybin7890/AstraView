// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "nativeraw.h"

#include <QBuffer>
#include <QColorSpace>
#include <QImageReader>
#ifdef Q_OS_WIN
// clang-format off
#include <QCoreApplication>
#include <QLibrary>
#include <windows.h>
// clang-format on
#else
#include <QFile>
#endif
#include <algorithm>
#include <libraw/libraw.h>
#include <memory>

namespace
{
struct Api
{
#ifdef Q_OS_WIN
    // WIC remains usable with a missing or incompatible optional RAW DLL.
    QLibrary dll{ QCoreApplication::applicationDirPath () + "/libraw.dll" };
    bool     ready = dll.load ();
    template <class T>
    T symbol ( const char* name )
    {
        const auto fn = ready ? dll.resolve ( name ) : nullptr;
        if ( !fn )
            ready = false;
        return reinterpret_cast<T> ( fn );
    }
#define RAW_API( name ) decltype ( &libraw_##name ) name = symbol<decltype ( &libraw_##name )> ( "libraw_" #name )
#else
    // Linux links the distribution's reentrant libraw_r via its shared ABI.
    bool ready = true;
#define RAW_API( name ) decltype ( &libraw_##name ) name = &libraw_##name
#endif
    RAW_API ( versionNumber );
    RAW_API ( init );
    RAW_API ( close );
    RAW_API ( open_buffer );
    RAW_API ( adjust_sizes_info_only );
    RAW_API ( unpack_thumb );
    RAW_API ( set_dataerror_handler );
    RAW_API ( unpack );
    RAW_API ( dcraw_process );
    RAW_API ( dcraw_make_mem_image );
    RAW_API ( dcraw_clear_mem );
#undef RAW_API

    Api ()
    {
        // The public image and processing parameter structs are ABI-specific.
        const int version = ready ? versionNumber () : 0;
        ready             = version >= LIBRAW_VERSION && ( version >> 8 ) == ( LIBRAW_VERSION >> 8 );
    }
};

const Api& api ()
{
    static const Api functions;
    return functions;
}

constexpr qint64 MiB = 1024 * 1024;
qint64           pixels ( QSize s )
{
    return qint64 ( s.width () ) * s.height ();
}
bool valid ( QSize s )
{
    return !s.isEmpty () && qMax ( s.width (), s.height () ) <= 65535 && pixels ( s ) <= 128 * MiB;
}
qint64 budget ()
{
#ifdef Q_OS_WIN
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof ( status );
    if ( !GlobalMemoryStatusEx ( &status ) )
        return 512 * MiB;
    // Leave room for the window, concurrent loads and other applications.
    return qint64 ( std::min ( status.ullAvailPhys, status.ullAvailPageFile ) / 2 );
#else
    QFile info ( "/proc/meminfo" );
    if ( info.open ( QIODevice::ReadOnly ) )
    {
        QByteArray line;
        while ( !( line = info.readLine () ).isEmpty () )
        {
            if ( !line.startsWith ( "MemAvailable:" ) )
                continue;
            const auto kib = line.simplified ().split ( ' ' ).value ( 1 ).toLongLong ();
            if ( kib >= 0 )
                return kib * 512; // Half the memory available, in bytes.
        }
    }
    return 512 * MiB;
#endif
}
bool fits ( QSize s, int bytes )
{
    const auto limit = QImageReader::allocationLimit ();
    return valid ( s ) && ( limit <= 0 || pixels ( s ) * bytes <= qint64 ( limit ) * MiB );
}

using Handle = std::unique_ptr<libraw_data_t, decltype ( &libraw_close )>;
Handle openRaw ( const QByteArray& file, qint64 available, bool* unsupported = nullptr )
{
    const auto& a = api ();
    if ( unsupported )
        *unsupported = !a.ready;
    Handle raw ( a.ready ? a.init ( LIBRAW_OPTIONS_NO_DATAERR_CALLBACK ) : nullptr, a.close );
    if ( !raw || available < 32 * MiB )
        return { nullptr, a.close };
    raw->rawparams.max_raw_memory_mb = unsigned ( qMin<qint64> ( available / MiB, 1024 ) );
    raw->params.user_flip            = 0; // Let QImageReader honour the auto-rotate setting.
    const auto status                = a.open_buffer ( raw.get (), file.constData (), size_t ( file.size () ) );
    if ( unsupported )
        *unsupported = status == LIBRAW_FILE_UNSUPPORTED;
    if ( status || !valid ( { raw->sizes.raw_width, raw->sizes.raw_height } )
         || !valid ( { raw->sizes.width, raw->sizes.height } ) )
        return { nullptr, a.close };
    return raw;
}

bool suitable ( QSize preview, QSize size, QSize target )
{
    if ( !fits ( preview, 4 ) || preview.width () < target.width () || preview.height () < target.height () )
        return false;
    // A camera may crop a few border pixels. Reject a portrait/landscape
    // mismatch rather than applying a second rotation to an upright preview.
    const qint64 cross = qint64 ( preview.height () ) * size.width ();
    return qAbs ( qint64 ( preview.width () ) * size.height () - cross ) * 100 <= cross * 3;
}

QImage preview ( libraw_data_t& d, QSize size, QSize target )
{
    const auto& t = d.thumbnail;
    if ( t.tlength > 64 * MiB || ( t.twidth && t.theight && !suitable ( { t.twidth, t.theight }, size, target ) ) )
        return {};
    if ( api ().unpack_thumb ( &d ) || !t.thumb || !t.tlength || t.tlength > 64 * MiB )
        return {};
    if ( t.tformat == LIBRAW_THUMBNAIL_JPEG )
    {
        auto    data = QByteArray::fromRawData ( t.thumb, t.tlength );
        QBuffer buffer ( &data );
        if ( !buffer.open ( QIODevice::ReadOnly ) )
            return {};
        QImageReader reader ( &buffer, "jpeg" );
        reader.setAutoDetectImageFormat ( false );
        reader.setAutoTransform ( false );
        if ( !suitable ( reader.size (), size, target ) )
            return {};
        reader.setScaledSize ( target );
        return reader.read ();
    }
    const QSize dims ( t.twidth, t.theight );
    if ( t.tformat != LIBRAW_THUMBNAIL_BITMAP || !suitable ( dims, size, target ) || t.tcolors != 3
         || pixels ( dims ) * 3 > t.tlength )
        return {};
    QImage view (
        reinterpret_cast<const uchar*> ( t.thumb ),
        dims.width (),
        dims.height (),
        3 * dims.width (),
        QImage::Format_RGB888
    );
    return dims == target ? view.copy () : view.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
}

QImage copyBitmap ( const libraw_processed_image_t& im )
{
    const QSize size ( im.width, im.height );
    if ( im.type != LIBRAW_IMAGE_BITMAP || ( im.bits != 8 && im.bits != 16 ) || ( im.colors != 1 && im.colors != 3 )
         || !fits ( size, im.bits / 2 ) || pixels ( size ) * im.colors * ( im.bits / 8 ) > im.data_size )
        return {};
    if ( im.bits == 8 || im.colors == 1 )
    {
        auto format = im.colors == 3 ? QImage::Format_RGB888
                    : im.bits == 8   ? QImage::Format_Grayscale8
                                     : QImage::Format_Grayscale16;
        return QImage ( im.data, im.width, im.height, im.width * im.colors * ( im.bits / 8 ), format ).copy ();
    }
    QImage rgb ( size, QImage::Format_RGBX64 );
    if ( rgb.isNull () )
        return {};
    const auto* src = reinterpret_cast<const quint16*> ( im.data );
    for ( int y = 0; y < size.height (); ++y )
    {
        auto dst = reinterpret_cast<QRgba64*> ( rgb.scanLine ( y ) );
        for ( int x = 0; x < size.width (); ++x, src += 3 )
            dst[ x ] = QRgba64::fromRgba64 ( src[ 0 ], src[ 1 ], src[ 2 ], 65535 );
    }
    return rgb;
}
} // namespace

bool NativeRaw::probe ( const QByteArray& file, QSize& size, int& orientation, bool* unsupported )
try
{
    auto raw = openRaw ( file, budget (), unsupported );
    if ( !raw )
        return false;
    const int flip = raw->sizes.flip;
    // This also accounts for non-square pixels and Fuji diagonal layouts.
    // Use a fresh handle for unpacking because the size-only call mutates it.
    if ( api ().adjust_sizes_info_only ( raw.get () ) )
        return false;
    const QSize dims ( raw->sizes.iwidth, raw->sizes.iheight );
    if ( !valid ( dims ) )
        return false;
    constexpr int qt[] = { 0, 1, 2, 3, 6, 7, 4, 5 };
    orientation        = flip >= 0 && flip < 8 ? qt[ flip ] : 0;
    size               = dims;
    return true;
}
catch ( ... )
{
    return false;
}

bool NativeRaw::read ( const QByteArray& file, QSize size, QSize target, QImage& out )
try
{
    const auto available = budget ();
    if ( !fits ( target, 4 ) || pixels ( target ) * 4 > available )
        return false;
    auto raw = openRaw ( file, available );
    if ( !raw )
        return false;
    const auto& a       = api ();
    const bool  reduced = target.width () < size.width () && target.height () < size.height ();
    if ( reduced && available >= 128 * MiB )
    {
        out = preview ( *raw, size, target );
        if ( !out.isNull () )
        {
            if ( !out.colorSpace ().isValid () )
                out.setColorSpace ( QColorSpace::SRgb );
            return true;
        }
    }
    auto& p     = raw->params;
    p.half_size = raw->idata.filters && target.width () * 2 <= size.width () && target.height () * 2 <= size.height ();
    const auto sensor = pixels ( { raw->sizes.raw_width, raw->sizes.raw_height } );
    const auto workPixels =
        p.half_size ? ( ( size.width () + 1 ) / 2LL ) * ( ( size.height () + 1 ) / 2 ) : pixels ( size );
    // Estimate unpacked samples, demosaic buffers, RGB bitmap and output
    // separately. LibRaw's own memory ceiling is independent of Qt's limit.
    const auto work = 32 * MiB + sensor * ( raw->idata.filters ? 2 : 8 ) + workPixels * 16;
    if ( work + pixels ( target ) * 4 > available )
        return false;
    p.output_bps =
        !reduced && fits ( size, 8 ) && fits ( target, 8 ) && work + pixels ( target ) * 8 <= available ? 16 : 8;
    p.output_color       = 1; // sRGB primaries
    p.gamm[ 0 ]          = 1.0 / 2.4;
    p.gamm[ 1 ]          = 12.92;
    p.use_camera_wb      = 1;
    p.no_auto_bright     = 1;
    p.adjust_maximum_thr = 0;
    // Some unpackers report truncated input via the callback rather than
    // the return code. Do not present zero-filled strips as camera pixels.
    bool damaged = false;
    // The offset parameter changed from int in 0.21 to INT64 in 0.22.
    a.set_dataerror_handler (
        raw.get (),
        [] ( void* flag, const char*, auto )
        {
            *static_cast<bool*> ( flag ) = true;
        },
        &damaged
    );
    if ( a.unpack ( raw.get () ) || damaged || a.dcraw_process ( raw.get () ) || damaged )
        return false;
    int                                                                       error = 0;
    std::unique_ptr<libraw_processed_image_t, decltype ( a.dcraw_clear_mem )> bitmap (
        a.dcraw_make_mem_image ( raw.get (), &error ),
        a.dcraw_clear_mem
    );
    if ( error || !bitmap )
        return false;
    raw.reset ();
    auto rgb = copyBitmap ( *bitmap );
    bitmap.reset ();
    if ( rgb.isNull () )
        return false;
    out = target == rgb.size () ? std::move ( rgb )
                                : rgb.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    if ( out.isNull () )
        return false;
    out.setColorSpace ( QColorSpace::SRgb );
    return true;
}
catch ( ... )
{
    return false;
}
