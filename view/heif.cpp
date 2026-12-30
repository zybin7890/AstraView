// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "../codecs/heif/brand.h"
#include "../codecs/heif/nativeheif.h"

#include <QImageIOPlugin>

namespace
{
bool heifFile ( QIODevice* device )
{
    if ( !device || !device->isReadable () || device->isSequential ()
         || device->size () - device->pos () > ( 256LL << 20 ) )
        return false;
    const auto key = isoPhotoBrand ( device );
    return key == "heic" || key == "heif";
}

class HeifReader final : public QImageIOHandler
{
    // NativeHeif reads the encoded buffer without copying it. Keep the buffer
    // alive until all item handles and the decoder context have been released.
    mutable QByteArray bytes;
    mutable NativeHeif decoder;
    mutable QSize      size;
    mutable int        orientation = 0;
    mutable bool       checked     = false;
    QSize              scaled;
    bool               consumed = false;

public:
    bool canRead () const override
    {
        if ( !checked )
        {
            checked = true;
            if ( !heifFile ( device () ) )
                return false;
            const auto start  = device ()->pos ();
            const auto length = device ()->size () - start;
            bytes             = device ()->read ( length );
            if ( !device ()->seek ( start ) || bytes.size () != length
                 || !decoder.parse ( device (), bytes, size, orientation ) )
                return false;
        }
        return !consumed && !size.isEmpty ();
    }
    bool supportsOption ( ImageOption key ) const override
    {
        return key == Size || key == ScaledSize || key == ImageTransformation || key == ImageFormat;
    }
    QVariant option ( ImageOption key ) const override
    {
        if ( key == ScaledSize )
            return scaled;
        // QImageReader applies the transform after read(). At that point the
        // frame has been consumed, but its orientation must remain available.
        if ( !supportsOption ( key ) || ( !consumed && !canRead () ) )
            return {};
        if ( key == Size )
            return size;
        if ( key == ImageTransformation )
            return orientation;
        return QImage::Format_RGBA8888;
    }
    void setOption ( ImageOption key, const QVariant& value ) override
    {
        if ( key == ScaledSize )
            scaled = value.toSize ();
    }
    bool read ( QImage* image ) override
    {
        if ( !image || !canRead () )
            return false;
        const auto target = scaled.isValid () ? scaled : size;
        if ( target.isEmpty () || target.width () > 65535 || target.height () > 65535
             || qint64 ( target.width () ) * target.height () > ( 128LL << 20 ) )
            return false;
        consumed = true;
        return decoder.read ( device (), *image, target );
    }
};
} // namespace

class AstraHeifPlugin final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "heif.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& key ) const override
    {
        if ( key.isEmpty () )
            return heifFile ( device ) ? CanRead : Capabilities{};
        return key == "astra-heif" || key == "heif" || key == "heic" || key == "hif" ? CanRead : Capabilities{};
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& key ) const override
    {
        auto* reader = new HeifReader;
        reader->setDevice ( device );
        reader->setFormat ( key.isEmpty () ? isoPhotoBrand ( device ) : key );
        return reader;
    }
};
#include "heif.moc"
