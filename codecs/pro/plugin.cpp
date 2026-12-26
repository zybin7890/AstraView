#include "decoder.h"

#include <jxl/decode.h>
#include <QImageIOPlugin>
#include <QImageReader>
#include <QIODevice>
#include <QtEndian>

namespace
{
using namespace Photo;
constexpr qint64 limit = 256LL << 20;
QByteArray       identify ( QIODevice* dev )
{
    if ( !dev || !dev->isReadable () || dev->isSequential () || dev->bytesAvailable () > limit )
        return {};
    const auto data = dev->peek ( 16 );
    if ( data.size () < 4 )
        return {};
    const auto p    = reinterpret_cast<const uchar*> ( data.constData () );
    const auto sign = JxlSignatureCheck ( p, size_t ( data.size () ) );
    if ( sign == JXL_SIG_CODESTREAM || sign == JXL_SIG_CONTAINER )
        return "jxl";
    if ( qFromBigEndian<quint32> ( p ) == 0xff4fff51u )
        return "j2k";
    if ( data.startsWith ( QByteArray (
             "\x00\x00\x00\x0c"
             "jP  \r\n\x87\n",
             12
         ) ) )
        return "jp2";
    if ( p[ 0 ] == 10 && ( p[ 1 ] == 0 || p[ 1 ] == 2 || p[ 1 ] == 3 || p[ 1 ] == 4 || p[ 1 ] == 5 ) && p[ 2 ] <= 1
         && ( p[ 3 ] == 1 || p[ 3 ] == 2 || p[ 3 ] == 4 || p[ 3 ] == 8 ) )
        return "pcx";
    return {};
}
class Reader final : public QImageIOHandler
{
    mutable bool               tried = false, valid = false;
    mutable QByteArray         bytes, kind;
    mutable Photo::Description info;
    mutable Jxl                xl;
    int                        last = -1, next = 0;
    QSize                      requested;
    bool                       header () const
    {
        if ( tried )
            return valid;
        tried = true;
        kind  = identify ( device () );
        if ( kind.isEmpty () )
            return false;
        const auto n = device ()->bytesAvailable ();
        if ( n <= 0 || n > limit )
            return false;
        bytes = device ()->read ( n );
        if ( bytes.size () != n )
            return false;
        if ( kind == "jxl" )
            valid = xl.inspect ( bytes, info );
        else
            valid = kind == "pcx" ? pcx ( bytes, info, nullptr ) : wavelet ( bytes, info, nullptr );
        if ( valid )
            setFormat ( kind );
        return valid;
    }

public:
    bool canRead () const override
    {
        return header () && next < info.count ();
    }
    int imageCount () const override
    {
        return header () ? info.count () : 0;
    }
    bool jumpToImage ( int n ) override
    {
        if ( n < 0 || n >= imageCount () )
            return false;
        next = n;
        return true;
    }
    bool jumpToNextImage () override
    {
        return jumpToImage ( last + 1 );
    }
    int currentImageNumber () const override
    {
        return last;
    }
    int loopCount () const override
    {
        return header () ? info.repeats : 0;
    }
    int nextImageDelay () const override
    {
        return info.delays.value ( last, 0 );
    }
    bool supportsOption ( ImageOption o ) const override
    {
        if ( o == Animation )
            return !tried && ( !device () || !device ()->size () ) ? format () == "jxl" : imageCount () > 1;
        return o == Size || o == ScaledSize || o == ImageFormat;
    }
    QVariant option ( ImageOption o ) const override
    {
        if ( o == ScaledSize )
            return requested;
        if ( o == Animation )
            return supportsOption ( o );
        if ( o == Size && header () )
            return info.size;
        if ( o == ImageFormat && header () )
            return int ( info.pixels );
        return {};
    }
    void setOption ( ImageOption o, const QVariant& v ) override
    {
        if ( o == ScaledSize )
            requested = v.toSize ();
    }
    bool read ( QImage* result ) override
    {
        if ( !result || !canRead () )
            return false;
        const auto target = requested.isValid () ? requested : info.size;
        QImage     im;
        if ( !validSize ( target ) || !allocateImage ( info.size, info.pixels, &im ) )
            return false;
        bool ok = kind == "jxl" ? xl.decode ( bytes, next, im )
                : kind == "pcx" ? pcx ( bytes, info, &im )
                                : wavelet ( bytes, info, &im );
        if ( !ok )
            return false;
        if ( target != im.size () )
        {
            const qint64 bytes = qint64 ( target.width () ) * target.height () * ( im.depth () / 8 );
            const qint64 max   = qint64 ( QImageReader::allocationLimit () ) << 20;
            if ( max > 0 && bytes > max )
                return false;
            im = im.scaled ( target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        }
        if ( im.isNull () )
            return false;
        *result = std::move ( im );
        last    = next++;
        return true;
    }
};
} // namespace
class AstraPhotoFormats final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "formats.json" )
public:
    Capabilities capabilities ( QIODevice* dev, const QByteArray& fmt ) const override
    {
        if ( !dev || dev->size () == 0 )
        {
            static const auto keys = QByteArray ( "jxl jp2 j2k j2c jpc pcx" ).split ( ' ' );
            return keys.contains ( fmt.toLower () ) ? CanRead : Capabilities{};
        }
        return identify ( dev ).isEmpty () ? Capabilities{} : CanRead;
    }
    QImageIOHandler* create ( QIODevice* dev, const QByteArray& fmt ) const override
    {
        auto reader = new Reader;
        reader->setDevice ( dev );
        reader->setFormat ( fmt );
        return reader;
    }
};
#include "plugin.moc"
