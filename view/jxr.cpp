// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include <cstring>
#include <QColorSpace>
#include <QImage>
#include <QImageIOPlugin>
#include <QIODevice>
#include <QVariant>

extern "C"
{
#include <JXRGlue.h>
}
#undef min
#undef max

namespace
{
constexpr qsizetype inputLimit  = 256LL << 20;
constexpr qsizetype outputLimit = 512LL << 20;
bool                hasHeader ( QIODevice* device )
{
    return device && device->isReadable () && device->peek ( 4 ) == "II\xbc\x01";
}

// libjxr's generic converter can silently swap red and blue for 24-bit
// streams. Keep the native channel order and describe it accurately to Qt.
struct Layout
{
    QImage::Format format = QImage::Format_Invalid;
    int            bytes  = 0;
    bool           expand = false;
};
Layout nativeFormat ( const PKPixelFormatGUID& id )
{
    const auto is = [ &id ] ( const PKPixelFormatGUID& other )
    {
        return std::memcmp ( &id, &other, sizeof ( id ) ) == 0;
    };
    if ( is ( GUID_PKPixelFormat24bppBGR ) )
        return { QImage::Format_BGR888, 3 };
    if ( is ( GUID_PKPixelFormat24bppRGB ) )
        return { QImage::Format_RGB888, 3 };
    if ( is ( GUID_PKPixelFormat32bppBGRA ) )
        return { QImage::Format_ARGB32, 4 };
    if ( is ( GUID_PKPixelFormat32bppPBGRA ) )
        return { QImage::Format_ARGB32_Premultiplied, 4 };
    if ( is ( GUID_PKPixelFormat32bppRGBA ) )
        return { QImage::Format_RGBA8888, 4 };
    if ( is ( GUID_PKPixelFormat32bppPRGBA ) )
        return { QImage::Format_RGBA8888_Premultiplied, 4 };
    if ( is ( GUID_PKPixelFormat32bppBGR ) )
        return { QImage::Format_RGB32, 4 };
    if ( is ( GUID_PKPixelFormat32bppRGB ) )
        return { QImage::Format_RGBX8888, 4 };
    if ( is ( GUID_PKPixelFormat8bppGray ) )
        return { QImage::Format_Grayscale8, 1 };
    if ( is ( GUID_PKPixelFormat16bppGray ) )
        return { QImage::Format_Grayscale16, 2 };
    if ( is ( GUID_PKPixelFormat48bppRGB ) )
        return { QImage::Format_RGBX64, 6, true };
    if ( is ( GUID_PKPixelFormat64bppRGBA ) )
        return { QImage::Format_RGBA64, 8 };
    if ( is ( GUID_PKPixelFormat64bppPRGBA ) )
        return { QImage::Format_RGBA64_Premultiplied, 8 };
    return {};
}

class JxrHandler final : public QImageIOHandler
{
    mutable QByteArray     data;
    mutable WMPStream*     stream  = nullptr;
    mutable PKImageDecode* decoder = nullptr;
    mutable Layout         layout;
    mutable QSize          dimensions;
    mutable Transformation orientation = TransformationNone;
    mutable bool           opened      = false;
    QSize                  requested;
    bool                   consumed = false;

    bool prepare () const
    {
        if ( opened )
            return dimensions.isValid ();
        opened = true;
        if ( !hasHeader ( device () ) || device ()->bytesAvailable () > inputLimit )
            return false;
        data = device ()->read ( inputLimit + 1 );
        if ( data.size () < 32 || data.size () > inputLimit )
            return false;
        if ( CreateWS_Memory ( &stream, data.data (), data.size () ) || PKImageDecode_Create_WMP ( &decoder )
             || decoder->Initialize ( decoder, stream ) )
            return false;
        const auto& meta  = decoder->WMP.wmiDEMisc;
        const auto  valid = [ this ] ( U32 pos, U32 len )
        {
            return pos > 0 && len > 0 && quint64 ( pos ) + len <= quint64 ( data.size () );
        };
        if ( !valid ( meta.uImageOffset, meta.uImageByteCount )
             || ( ( meta.uAlphaOffset || meta.uAlphaByteCount )
                  && !valid ( meta.uAlphaOffset, meta.uAlphaByteCount ) ) )
            return false;
        PKPixelFormatGUID id{};
        if ( decoder->GetPixelFormat ( decoder, &id ) )
            return false;
        layout = nativeFormat ( id );
        PKPixelInfo info{};
        info.pGUIDPixFmt = &id;
        if ( !layout.bytes || PixelFormatLookup ( &info, LOOKUP_FORWARD ) || info.cbitUnit != U32 ( layout.bytes * 8 ) )
            return false;
        decoder->WMP.wmiSCP.uAlphaMode = ( info.grBit & PK_pixfmtHasAlpha ) ? 2 : 0;

        // Decode unrotated scanlines. Let QImageReader apply the orientation
        // exactly once, and only when the viewer's auto-rotate option is on.
        constexpr Transformation transforms[] = {
            TransformationNone,
            TransformationFlip,
            TransformationMirror,
            TransformationRotate180,
            TransformationRotate90,
            TransformationMirrorAndRotate90,
            TransformationFlipAndRotate90,
            TransformationRotate270
        };
        const auto tag = unsigned ( decoder->WMP.wmiI.oOrientation );
        if ( tag >= 8 )
            return false;
        orientation                          = transforms[ tag ];
        decoder->WMP.wmiI.oOrientation       = O_NONE;
        decoder->WMP.wmiI_Alpha.oOrientation = O_NONE;
        I32 width{}, height{};
        if ( decoder->GetSize ( decoder, &width, &height ) || width < 1 || height < 1 || width > 131072
             || height > 131072 )
            return false;
        const auto stride = ( qsizetype ( width ) * ( layout.expand ? 8 : layout.bytes ) + 3 ) & ~qsizetype ( 3 );
        if ( stride * height > outputLimit || qint64 ( width ) * height > ( 128LL << 20 ) )
            return false;
        dimensions = QSize ( width, height );
        return true;
    }

public:
    ~JxrHandler () override
    {
        if ( decoder )
        {
            decoder->fStreamOwner = 0;
            decoder->Release ( &decoder );
        }
        if ( stream )
            CloseWS_Memory ( &stream );
    }
    bool canRead () const override
    {
        if ( consumed || !( opened ? dimensions.isValid () : hasHeader ( device () ) ) )
            return false;
        setFormat ( "jxr" );
        return true;
    }
    bool supportsOption ( ImageOption o ) const override
    {
        return o == Size || o == ScaledSize || o == ImageTransformation || o == ImageFormat;
    }
    QVariant option ( ImageOption o ) const override
    {
        if ( o == ScaledSize )
            return requested;
        if ( !supportsOption ( o ) || !prepare () )
            return {};
        if ( o == Size )
            return dimensions;
        if ( o == ImageTransformation )
            return int ( orientation );
        return int ( layout.format );
    }
    void setOption ( ImageOption o, const QVariant& value ) override
    {
        if ( o == ScaledSize )
            requested = value.toSize ();
    }
    bool read ( QImage* dest ) override
    {
        if ( !dest || consumed || !prepare () )
            return false;
        consumed = true;
        QImage image;
        if ( !allocateImage ( dimensions, layout.format, &image ) )
            return false;
        image.fill ( 0 );
        const PKRect area{ 0, 0, dimensions.width (), dimensions.height () };
        if ( decoder->Copy ( decoder, &area, image.bits (), U32 ( image.bytesPerLine () ) ) )
            return false;
        if ( layout.expand )
        {
            for ( int y = 0; y < image.height (); ++y )
            {
                auto* line = reinterpret_cast<quint16*> ( image.scanLine ( y ) );
                for ( int x = image.width () - 1; x >= 0; --x )
                {
                    const auto pixel =
                        QRgba64::fromRgba64 ( line[ 3 * x ], line[ 3 * x + 1 ], line[ 3 * x + 2 ], 65535 );
                    std::memcpy ( line + 4 * x, &pixel, sizeof ( pixel ) );
                }
            }
        }
        else if ( layout.format == QImage::Format_RGB32 || layout.format == QImage::Format_RGBX8888 )
        {
            for ( int y = 0; y < image.height (); ++y )
            {
                auto* line = image.scanLine ( y );
                for ( int x = 0; x < image.width (); ++x )
                    line[ 4 * x + 3 ] = 255;
            }
        }
        const auto& m = decoder->WMP.wmiDEMisc;
        if ( m.uColorProfileByteCount && m.uColorProfileByteCount <= ( 4U << 20 )
             && quint64 ( m.uColorProfileOffset ) + m.uColorProfileByteCount <= quint64 ( data.size () ) )
        {
            auto space = QColorSpace::fromIccProfile ( data.mid ( m.uColorProfileOffset, m.uColorProfileByteCount ) );
            if ( space.isValid () )
                image.setColorSpace ( space );
        }
        if ( !requested.isEmpty () && requested != dimensions )
        {
            if ( qint64 ( requested.width () ) * requested.height () > outputLimit / 8 )
                return false;
            image = image.scaled ( requested, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        }
        if ( image.isNull () )
            return false;
        *dest = std::move ( image );
        return true;
    }
};
} // namespace

class AstraJxrPlugin final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID "org.qt-project.Qt.QImageIOHandlerFactoryInterface" FILE "jxr.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& format ) const override
    {
        if ( !format.isEmpty () )
            return ( format == "jxr" || format == "hdp" || format == "wdp" ) ? CanRead : Capabilities{};
        return hasHeader ( device ) ? CanRead : Capabilities{};
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& format ) const override
    {
        auto* handler = new JxrHandler;
        handler->setDevice ( device );
        handler->setFormat ( format );
        return handler;
    }
};
#include "jxr.moc"
