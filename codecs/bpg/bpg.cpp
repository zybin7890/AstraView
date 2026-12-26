#include "decoder.h"

#include <QImageIOPlugin>
#include <QImageReader>
#include <QIODevice>
#include <QVariant>

namespace
{
bool signature ( QIODevice* device )
{
    return device && device->isReadable () && device->peek ( 4 ) == QByteArrayLiteral ( "BPG\xfb" );
}

class Handler final : public QImageIOHandler
{
    mutable std::unique_ptr<bpg::File> file;
    mutable bool                       checked = false;
    bpg::Decoder                       decoder;
    QSize                              scaled;
    int                                current = -1, next = 0;

    bool parsed () const
    {
        if ( checked )
            return bool ( file );
        checked  = true;
        auto* in = device ();
        if ( !signature ( in ) )
            return false;
        const qint64 position   = in->pos ();
        const bool   sequential = in->isSequential ();
        const qint64 length     = sequential ? bpg::MaxBytes + 1 : in->size () - position;
        if ( !sequential && ( length <= 0 || length > bpg::MaxBytes ) )
            return false;
        try
        {
            auto data = in->read ( length );
            if ( !sequential && ( !in->seek ( position ) || data.size () != length ) )
                return false;
            auto parsed = std::make_unique<bpg::File> ();
            if ( !parsed->parse ( std::move ( data ) ) )
                return false;
            file = std::move ( parsed );
            setFormat ( "bpg" );
            return true;
        }
        catch ( const std::bad_alloc& )
        {
            return false;
        }
    }

    QImage::Format pixelFormat () const
    {
        if ( file->depth > 8 )
            return file->alpha ? QImage::Format_RGBA64 : QImage::Format_RGBX64;
        return file->alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32;
    }

public:
    bool canRead () const override
    {
        return next < imageCount ();
    }
    int imageCount () const override
    {
        return parsed () ? int ( file->frames.size () ) : 0;
    }
    int currentImageNumber () const override
    {
        return current;
    }
    int loopCount () const override
    {
        return imageCount () > 1 ? file->repeats : 0;
    }
    int nextImageDelay () const override
    {
        return current >= 0 && parsed () ? file->frames[ current ].delay : 0;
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

    bool supportsOption ( ImageOption option ) const override
    {
        if ( option == Animation )
        {
            // QMovie enumerates formats using empty devices.
            if ( !device () || ( !device ()->isSequential () && device ()->size () == 0 ) )
                return format () == "bpg";
            return imageCount () > 1;
        }
        return option == Size || option == ScaledSize || option == ImageFormat;
    }
    QVariant option ( ImageOption option ) const override
    {
        if ( option == ScaledSize )
            return scaled;
        if ( option == Animation )
            return supportsOption ( Animation );
        if ( option == Size && parsed () )
            return file->size;
        if ( option == ImageFormat && parsed () )
            return int ( pixelFormat () );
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
        const QSize target = scaled.isValid () ? scaled : file->size;
        if ( !bpg::validSize ( target ) )
            return false;
        QImage    out;
        const int limit = QImageReader::allocationLimit ();
        if ( limit > 0
             && qint64 ( target.width () ) * target.height () * ( file->depth > 8 ? 8 : 4 )
                    > qint64 ( limit ) * 1024 * 1024 )
            return false;
        try
        {
            if ( !allocateImage ( file->size, pixelFormat (), &out ) )
                return false;
            if ( !decoder.read ( *file, next, out ) )
            {
                next    = imageCount ();
                decoder = {};
                return false;
            }
            if ( target != file->size )
                out = out.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
            if ( out.isNull () )
                return false;
            if ( ( out.format () == QImage::Format_RGBA64 || out.format () == QImage::Format_RGBX64 )
                 && device ()->property ( "astraHdrFrame" ).isValid () )
                device ()->setProperty ( "astraHdrFrame", out );
            *image  = std::move ( out );
            current = next++;
            return true;
        }
        catch ( const std::bad_alloc& )
        {
            next    = imageCount ();
            decoder = {};
            return false;
        }
    }
};
} // namespace

class AstraBpgPlugin final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "bpg.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& format ) const override
    {
        if ( !device || ( !device->isSequential () && device->size () == 0 ) )
            return format.toLower () == "bpg" ? CanRead : Capabilities{};
        return signature ( device ) ? CanRead : Capabilities{};
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& ) const override
    {
        auto* handler = new Handler;
        handler->setDevice ( device );
        handler->setFormat ( "bpg" );
        return handler;
    }
};

#include "bpg.moc"
