// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#ifdef ASTRA_USE_RAW
#include "raw/nativeraw.h"
#endif
#include "dds.h"
#ifdef ASTRA_USE_HEIF
#include "heif/nativeheif.h"
#endif
#include <memory>
#include <QImageReader>
#ifdef ASTRA_USE_AVIF
#include "nativeavif.h"
#endif
// clang-format off
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageIOPlugin>
#include <QtEndian>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
// clang-format on

namespace
{
using Microsoft::WRL::ComPtr;
constexpr qint64 maxBytes = 256LL << 20;
bool             validSize ( QSize size )
{
    return !size.isEmpty () && size.width () <= 65535 && size.height () <= 65535
        && qint64 ( size.width () ) * size.height () <= ( 128LL << 20 );
}

QByteArray identify ( QIODevice* dev, QByteArray hint = {} )
{
    if ( !dev || !dev->isReadable () || dev->isSequential () || dev->size () - dev->pos () > maxBytes )
        return {};
    const auto h = dev->peek ( 32 );
    if ( h.size () < 12 )
        return {};
    if ( h.startsWith ( "DDS " ) )
        return "dds";
    if ( h.startsWith ( "II\xbc" ) && ( h[ 3 ] == 1 || h[ 3 ] == 0 ) )
        return "jxr";
    if ( h.mid ( 4, 4 ) == "ftyp" )
    {
        const auto length = qFromBigEndian<quint32> ( h.constData () );
        if ( length < 16 || length > 4096 || length % 4 )
            return {};
        const auto box = dev->peek ( length );
        if ( box.size () != length )
            return {};
        QByteArray format;
        for ( int i = 8; i < box.size (); i += 4 )
        {
            if ( i == 12 )
                continue;
            const auto brand = box.mid ( i, 4 );
            if ( brand == "avif" || brand == "avis" )
                return "avif";
            if ( brand == "crx " )
                return "cr3";
            if ( brand == "heic" || brand == "heix" || brand == "hevc" || brand == "hevx" )
                format = "heic";
            if ( format.isEmpty () && ( brand == "mif1" || brand == "msf1" ) )
                format = "heif";
        }
        return format;
    }
    if ( h.startsWith ( "FUJIFILMCCD-RAW " ) )
        return "raf";
    if ( h.mid ( 6, 8 ) == "HEAPCCDR" && h.startsWith ( "II" ) )
        return "crw";
    if ( h.startsWith ( QByteArray ( "\0MRM", 4 ) ) )
        return "mrw";
    if ( h.startsWith ( "IIRO" ) || h.startsWith ( "MMOR" ) || h.startsWith ( "IIRS" ) )
        return "orf";
    if ( h.startsWith ( QByteArray ( "IIU\0", 4 ) ) )
        return "rw2";
    const bool le = h.startsWith ( QByteArray ( "II*\0", 4 ) );
    if ( !le && !h.startsWith ( QByteArray ( "MM\0*", 4 ) ) )
        return {};
    if ( h.mid ( 8, 4 ) == QByteArray ( "CR\2\0", 4 ) )
        return "cr2";

    // A TIFF signature alone also matches Qt's TIFF handler.
    if ( hint.isEmpty () )
        if ( auto file = qobject_cast<QFile*> ( dev ) )
            hint = QFileInfo ( file->fileName () ).suffix ().toLatin1 ().toLower ();
    const auto buf = dev->peek ( 65536 );
    auto       u16 = [ le ] ( const QByteArray& data, int p )
    {
        const auto b = data.constData () + p;
        return le ? qFromLittleEndian<quint16> ( b ) : qFromBigEndian<quint16> ( b );
    };
    auto u32 = [ le ] ( const QByteArray& data, int p )
    {
        const auto b = data.constData () + p;
        return le ? qFromLittleEndian<quint32> ( b ) : qFromBigEndian<quint32> ( b );
    };
    const auto off = u32 ( buf, 4 );
    if ( off < 8 || off + 2LL > buf.size () )
        return {};
    const int  count = u16 ( buf, off );
    bool       raw   = false;
    quint32    sub = 0, subCount = 0;
    QByteArray maker;
    for ( int i = 0, p = off + 2; i < count && p + 12 <= buf.size (); ++i, p += 12 )
    {
        const auto tag = u16 ( buf, p );
        if ( tag == 50706 && u16 ( buf, p + 2 ) == 1 && u32 ( buf, p + 4 ) == 4 )
            return "dng";
        if ( tag == 330 && ( u16 ( buf, p + 2 ) == 4 || u16 ( buf, p + 2 ) == 13 ) )
        {
            subCount = u32 ( buf, p + 4 );
            sub      = u32 ( buf, p + 8 );
        }
        if ( tag == 33422 || ( tag == 262 && u16 ( buf, p + 8 ) == 32803 ) )
            raw = true;
        if ( tag == 271 && u16 ( buf, p + 2 ) == 2 && u32 ( buf, p + 4 ) > 4 && u32 ( buf, p + 8 ) < buf.size () )
            maker = buf.mid ( u32 ( buf, p + 8 ), qMin ( u32 ( buf, p + 4 ), 64u ) ).toUpper ();
    }
    // In many ARWs a large preview precedes the raw SubIFD. In NEFs the
    // first SubIFD can itself be another preview. Follow bounded offsets
    // without reading megabytes or moving the caller's stream position.
    if ( !raw && subCount )
    {
        const qint64 start = dev->pos (), length = dev->size () - start;
        auto         at = [ & ] ( quint32 offset, int bytes ) -> QByteArray
        {
            if ( offset < 8 || offset >= length )
                return {};
            const auto n = qMin<qint64> ( bytes, length - offset );
            if ( offset + n <= buf.size () )
                return buf.mid ( offset, n );
            if ( !dev->seek ( start + offset ) )
                return {};
            auto data = dev->read ( n );
            if ( !dev->seek ( start ) )
                return {};
            return data;
        };
        const int  n       = int ( qMin ( subCount, 16u ) );
        const auto offsets = subCount > 1 ? at ( sub, 4 * n ) : QByteArray{};
        for ( int i = 0; !raw && i < n; ++i )
        {
            if ( subCount > 1 && 4 * i + 4 > offsets.size () )
                break;
            const auto pos       = subCount == 1 ? sub : u32 ( offsets, 4 * i );
            const auto directory = at ( pos, 2 + 512 * 12 );
            if ( directory.size () < 2 )
                continue;
            const int entries = u16 ( directory, 0 );
            for ( int j = 0, p = 2; j < entries && p + 12 <= directory.size (); ++j, p += 12 )
            {
                const auto tag = u16 ( directory, p );
                if ( tag == 33422 || ( tag == 262 && u16 ( directory, p + 8 ) == 32803 ) )
                {
                    raw = true;
                    break;
                }
            }
        }
    }
    if ( !raw )
        return {};
    if ( maker.contains ( "NIKON" ) )
        return hint == "nrw" ? "nrw" : "nef";
    if ( maker.contains ( "SONY" ) )
        return hint == "sr2" || hint == "srf" ? hint : QByteArray ( "arw" );
    if ( maker.contains ( "PENTAX" ) )
        return "pef";
    if ( maker.contains ( "SAMSUNG" ) )
        return "srw";
    if ( maker.contains ( "HASSELBLAD" ) )
        return "3fr";
    if ( maker.contains ( "PANASONIC" ) )
        return "raw";
    if ( maker.contains ( "EPSON" ) )
        return "erf";
    if ( maker.contains ( "KODAK" ) )
        return hint == "dcr" ? "dcr" : "kdc";
    if ( maker.contains ( "LEICA" ) )
        return "rwl";
    if ( maker.contains ( "LEAF" ) )
        return "mos";
    return "raw";
}

int transform ( IWICBitmapFrameDecode* frame )
{
    ComPtr<IWICMetadataQueryReader> reader;
    if ( FAILED ( frame->GetMetadataQueryReader ( &reader ) ) )
        return 0;
    for ( auto path : { L"/ifd/{ushort=274}", L"/app1/ifd/{ushort=274}", L"/exif/ifd/{ushort=274}" } )
    {
        PROPVARIANT value{};
        int         n = 0;
        if ( SUCCEEDED ( reader->GetMetadataByName ( path, &value ) ) && value.vt == VT_UI2 )
            n = value.uiVal;
        PropVariantClear ( &value );
        // EXIF 5 transposes, 7 reflects across the other diagonal.
        constexpr int flags[] = { 0, 0, 1, 3, 2, 6, 4, 5, 7 };
        if ( n >= 1 && n <= 8 )
            return flags[ n ];
    }
    return 0;
}

QColorSpace colorSpace ( IWICImagingFactory* factory, IWICBitmapFrameDecode* frame )
{
    ComPtr<IWICColorContext> context;
    UINT                     count = 0;
    if ( SUCCEEDED ( factory->CreateColorContext ( &context ) )
         && SUCCEEDED ( frame->GetColorContexts ( 1, context.GetAddressOf (), &count ) ) && count == 1 )
    {
        UINT size = 0;
        if ( SUCCEEDED ( context->GetProfileBytes ( 0, nullptr, &size ) ) && size && size <= ( 4u << 20 ) )
        {
            QByteArray bytes ( size, Qt::Uninitialized );
            if ( SUCCEEDED ( context->GetProfileBytes ( size, reinterpret_cast<BYTE*> ( bytes.data () ), &size ) ) )
            {
                auto color = QColorSpace::fromIccProfile ( bytes );
                if ( color.isValid () && color.colorModel () == QColorSpace::ColorModel::Rgb )
                    return color;
            }
        }
    }
    return QColorSpace::SRgb;
}

// All COM objects, including the backing buffer, live on the reader's thread.
struct Apartment
{
    HRESULT hr = CoInitializeEx ( nullptr, COINIT_MULTITHREADED );
    ~Apartment ()
    {
        if ( SUCCEEDED ( hr ) )
            CoUninitialize ();
    }
};
struct Decode
{
    Apartment  com;
    QByteArray data;
#ifdef ASTRA_USE_RAW
    bool cameraRaw     = false;
    int  floatChannels = 0;
#endif
    std::unique_ptr<Dds> dds;
#ifdef ASTRA_USE_HEIF
    std::unique_ptr<NativeHeif> heif;
#endif
#ifdef ASTRA_USE_AVIF
    std::unique_ptr<NativeAvif> native;
#endif
    ComPtr<IWICImagingFactory>    factory;
    ComPtr<IWICStream>            stream;
    ComPtr<IWICBitmapDecoder>     decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    QSize                         size;
    int                           orientation = 0;

    void open ( QIODevice* dev, const QByteArray& key )
    {
        if ( key.isEmpty () )
            return;
        auto length = dev->size () - dev->pos ();
        if ( length <= 0 || length > maxBytes )
            return;
        const auto start = dev->pos ();
        data             = dev->read ( length );
        if ( !dev->seek ( start ) || data.size () != length )
            return;
#ifdef ASTRA_USE_HEIF
        if ( key == "heic" || key == "heif" )
        {
            heif = std::make_unique<NativeHeif> ();
            if ( heif->parse ( data, size, orientation ) )
            {
                if ( dev->property ( "astraHeifExif" ).isValid () )
                    dev->setProperty ( "astraHeifExif", heif->exif );
                return;
            }
            heif.reset ();
        }
#endif
        if ( key == "dds" )
        {
            dds  = std::make_unique<Dds> ();
            size = dds->parse ( data );
            return;
        }
#ifdef ASTRA_USE_AVIF
        if ( key == "avif" )
        {
            native = std::make_unique<NativeAvif> ();
            if ( native->parse ( data, size, orientation ) )
                return;
            native.reset ();
        }
#endif
#ifdef ASTRA_USE_RAW
        // Only formats already identified as camera RAW use this decoder.
        if ( key != "jxr" && key != "avif" && key != "heic" && key != "heif"
             && NativeRaw::probe ( data, size, orientation, floatChannels ) )
        {
            if ( floatChannels && dev->property ( "astraDngChannels" ).isValid () )
                dev->setProperty ( "astraDngChannels", floatChannels );
            cameraRaw = true;
            return;
        }
#endif
        openWic ( key );
    }

    void openWic ( const QByteArray& key )
    {
        if ( FAILED ( com.hr ) && com.hr != RPC_E_CHANGED_MODE )
            return;
        size               = {};
        const auto  length = data.size ();
        const bool  heif   = key == "heic" || key == "heif" || key == "avif";
        const auto& codec  = key == "jxr" ? CLSID_WICWmpDecoder : heif ? CLSID_WICHeifDecoder : CLSID_WICRAWDecoder;
        UINT        w = 0, h = 0;
        if ( FAILED (
                 CoCreateInstance ( CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS ( &factory ) )
             )
             || FAILED ( factory->CreateStream ( &stream ) )
             || FAILED ( stream->InitializeFromMemory ( reinterpret_cast<BYTE*> ( data.data () ), UINT ( length ) ) )
             || FAILED ( CoCreateInstance ( codec, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS ( &decoder ) ) )
             || FAILED ( decoder->Initialize ( stream.Get (), WICDecodeMetadataCacheOnDemand ) )
             || FAILED ( decoder->GetFrame ( 0, &frame ) ) || FAILED ( frame->GetSize ( &w, &h ) ) || w > 65535
             || h > 65535 || !validSize ( QSize ( w, h ) ) )
            return;
        size        = QSize ( w, h );
        orientation = transform ( frame.Get () );
    }
};

class Handler final : public QImageIOHandler
{
    mutable std::unique_ptr<Decode> state;
    QSize                           scaled;
    int                             current = -1;
    int                             next    = 0;

    // Metadata and seeking must remain available after the last successful read.
    bool parsed () const
    {
        if ( !state )
        {
            const auto key = identify ( device (), format () );
            state          = std::make_unique<Decode> ();
            state->open ( device (), key );
            if ( state->size.isValid () )
                setFormat ( key );
        }
        return state->size.isValid ();
    }

public:
    bool canRead () const override
    {
        return next < imageCount ();
    }
    int imageCount () const override
    {
        if ( !parsed () )
            return 0;
#ifdef ASTRA_USE_AVIF
        if ( state->native )
            return state->native->count ();
#endif
        return 1;
    }
    int currentImageNumber () const override
    {
        return current;
    }
    bool jumpToImage ( int index ) override
    {
        if ( index < 0 || index >= imageCount () )
            return false;
        next = index;
        return true;
    }
    bool jumpToNextImage () override
    {
        return jumpToImage ( current + 1 );
    }
#ifdef ASTRA_USE_AVIF
    int loopCount () const override
    {
        return parsed () && state->native ? state->native->repeats () : 0;
    }
    int nextImageDelay () const override
    {
        return parsed () && state->native ? state->native->delay () : 0;
    }
#endif
    bool supportsOption ( ImageOption option ) const override
    {
#ifdef ASTRA_USE_AVIF
        // Qt probes supported movie formats with an empty device.
        if ( option == Animation )
            return device () && device ()->size () ? imageCount () > 1 : format () == "avif" || format () == "avifs";
#endif
        return option == Size || option == ScaledSize || option == ImageTransformation;
    }
    QVariant option ( ImageOption option ) const override
    {
        if ( option == ScaledSize )
            return scaled;
        if ( option == Animation )
            return supportsOption ( Animation );
        if ( option == Size && parsed () )
            return state->size;
        if ( option == ImageTransformation && parsed () )
            return state->orientation;
        return {};
    }
    void setOption ( ImageOption option, const QVariant& value ) override
    {
        if ( option == ScaledSize )
            scaled = value.toSize ();
    }
    bool read ( QImage* image ) override
    {
        if ( !image || !canRead () )
            return false;
        auto&       s      = *state;
        const QSize target = scaled.isValid () ? scaled : s.size;
        QImage      out;
        if ( !validSize ( target ) )
            return false;
#ifdef ASTRA_USE_HEIF
        if ( s.heif )
        {
            if ( !s.heif->read ( out, target ) )
                return false;
            current = next++;
            *image  = std::move ( out );
            return true;
        }
#endif
#ifdef ASTRA_USE_RAW
        if ( s.cameraRaw )
        {
            const bool rawSamples = device ()->property ( "astraDngOriginal" ).toBool ();
            bool       enhanced   = false;
            if ( NativeRaw::read ( s.data, s.size, target, out, rawSamples, enhanced ) )
            {
                if ( device ()->property ( "astraDngEnhanced" ).isValid () )
                    device ()->setProperty ( "astraDngEnhanced", enhanced );
                current = next++;
                *image  = std::move ( out );
                return true;
            }
            if ( rawSamples )
                return false; // A rendered fallback cannot supply raw samples.
            // A vendor WIC decoder may know a compression variant LibRaw
            // identifies but cannot unpack. Keep the reader geometry stable.
            const auto original  = s.size;
            const auto transform = s.orientation;
            s.cameraRaw          = false;
            s.openWic ( "raw" );
            if ( !s.frame || s.size != original || s.orientation != transform )
            {
                s.size = {};
                return false;
            }
        }
#endif
        if ( s.dds )
        {
            const auto limit = QImageReader::allocationLimit ();
            if ( limit > 0
                 && qint64 ( target.width () ) * target.height () * ( s.dds->isBc6 () ? 8 : 4 )
                        > qint64 ( limit ) * 1024 * 1024 )
                return false;
            if ( !s.dds->read ( s.data, out ) )
                return false;
            if ( target != s.size )
                out = out.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
            if ( out.isNull () )
                return false;
            current = next++;
            *image  = std::move ( out );
            return true;
        }
#ifdef ASTRA_USE_AVIF
        if ( s.native )
        {
            if ( !allocateImage ( target, s.native->outputFormat (), &out ) )
                return false;
            if ( s.native->read ( out, next ) )
            {
                // QMovie stores a QPixmap and can quantize HDR to 8 bits. When the
                // viewer opts in, share just this unmodified frame via its device.
                if ( out.format () == QImage::Format_RGBA64 && device ()->property ( "astraHdrFrame" ).isValid () )
                    device ()->setProperty ( "astraHdrFrame", out );
                current = next++;
                *image  = std::move ( out );
                return true;
            }
            // WIC provides only the poster, never substitute it for a damaged frame.
            if ( s.native->count () > 1 || out.format () == QImage::Format_RGBA64 )
            {
                next = s.native->count ();
                return false;
            }
            s.native.reset ();
            const auto original = s.size;
            s.openWic ( "avif" );
            if ( original != s.size )
                return false;
        }
#endif
        if ( out.isNull () && !allocateImage ( target, QImage::Format_ARGB32, &out ) )
            return false;
        ComPtr<IWICFormatConverter> converter;
        if ( FAILED ( s.factory->CreateFormatConverter ( &converter ) )
             || FAILED ( converter->Initialize (
                 s.frame.Get (),
                 GUID_WICPixelFormat32bppBGRA,
                 WICBitmapDitherTypeNone,
                 nullptr,
                 0,
                 WICBitmapPaletteTypeCustom
             ) ) )
            return false;
        IWICBitmapSource*        source = converter.Get ();
        ComPtr<IWICBitmapScaler> scaler;
        if ( target != s.size )
        {
            if ( FAILED ( s.factory->CreateBitmapScaler ( &scaler ) )
                 || FAILED (
                     scaler->Initialize ( source, target.width (), target.height (), WICBitmapInterpolationModeFant )
                 ) )
                return false;
            source = scaler.Get ();
        }
        if ( FAILED (
                 source->CopyPixels ( nullptr, UINT ( out.bytesPerLine () ), UINT ( out.sizeInBytes () ), out.bits () )
             ) )
            return false;
        out.setColorSpace ( colorSpace ( s.factory.Get (), s.frame.Get () ) );
        current = next++;
        *image  = std::move ( out );
        return true;
    }
};
} // namespace

class AstraImageFormats final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "formats.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& format ) const override
    {
        if ( !device || device->size () == 0 )
        {
            static const auto keys = QByteArray (
                "jxr wdp hdp dds heif heic hif avif avifs cr2 cr3 nef nrw arw sr2 srf dng orf raf rw2 pef srw raw rwl "
                "3fr erf kdc dcr mos mrw crw"
            )
                                         .split ( ' ' );
            return keys.contains ( format.toLower () ) ? CanRead : Capabilities{};
        }
        return identify ( device, format ).isEmpty () ? Capabilities{} : CanRead;
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& format ) const override
    {
        auto handler = new Handler;
        handler->setDevice ( device );
        handler->setFormat ( format );
        return handler;
    }
};
#include "wic.moc"
