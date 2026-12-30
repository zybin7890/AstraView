// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "rasters.h"

namespace
{
QByteArray identify ( QIODevice* device, const QByteArray& format )
{
    if ( !device || device->size () == 0 )
        return format == "apng" || format == "qoi" ? format : QByteArray{};
    if ( !device->isReadable () || device->isSequential () )
        return {};
    if ( format == "qoi" || format.isEmpty () )
        if ( device->peek ( 4 ) == "qoif" )
            return "qoi";
    if ( ( format == "apng" || format.isEmpty () ) && view::hasAnimationControl ( device ) )
        return "apng";
    return {};
}
} // namespace

class AstraRasterFormats final : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA ( IID QImageIOHandlerFactoryInterface_iid FILE "rasters.json" )
public:
    Capabilities capabilities ( QIODevice* device, const QByteArray& format ) const override
    {
        return identify ( device, format ).isEmpty () ? Capabilities{} : CanRead;
    }
    QImageIOHandler* create ( QIODevice* device, const QByteArray& format ) const override
    {
        auto type    = format.isEmpty () ? identify ( device, format ) : format;
        auto handler = type == "qoi" ? view::qoiReader () : view::animatedPngReader ();
        handler->setDevice ( device );
        handler->setFormat ( type );
        return handler;
    }
};
#include "rasters.moc"
