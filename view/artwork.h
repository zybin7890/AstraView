#pragma once
#include "source.h"
class QIODevice;
namespace view
{
QImage photoshopComposite ( QIODevice& device, int thumbSide, const Cancel& cancel, QString& error );
QImage clipPreview ( QIODevice& device, int thumbSide, const Cancel& cancel, QString& error );
} // namespace view
