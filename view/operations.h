#pragma once
#include "pixels.h"
#include "source.h"

#include <QRect>
#include <QSize>

namespace view
{

struct Effects
{
    int    turns  = 0;
    bool   mirror = false;
    bool   flip   = false;
    AvTone tone{ 0, 0, 0, 100, 0, 0, 0, 0 };
    bool   toneActive () const;
    bool   active () const
    {
        return turns % 4 || mirror || flip || toneActive ();
    }
    bool same ( const Effects& ) const;
};

enum class Resize
{
    Original,
    Inside,
    Width,
    Height,
    Fill,
    Stretch,
    Pad
};
struct Encoding
{
    int  pngCompression  = -1;
    bool progressiveJpeg = false, optimizeJpeg = false;
};
struct Conversion
{
    QString    destination, prefix;
    QByteArray format = "png";
    QSize      size{ 1920, 1080 };
    Resize     resize   = Resize::Original;
    bool       enlarge  = false;
    int        quality  = 92;
    int        sampling = 0, sharpness = 0;
    Encoding   encoding;
    Effects    effects;
    int        rotate      = 0;
    bool       manageColor = true, autoRotate = true, preserveExif = false;
};

QImage      apply ( const QImage& image, const Effects& effects );
QImage      resamplePhoto ( const QImage& input, QSize size, int method, int sharpness );
QImage      resizeTo ( const QImage&, const Conversion& options );
AvHistogram histogram ( const QImage& );
QString     writeFloatTiff ( QIODevice&, const Photo&, const Cancel& cancel = {} );
QString     saveFloatTiff ( const Entry&, const QString& path );
QString     saveImage ( const QImage&, const QString& path, const QByteArray& format, int quality );
struct Converted
{
    QString path, error;
};
struct Preview
{
    QImage  image;
    QSize   pixels;
    QString filename, error;
    qint64  bytes = 0;
};
Preview   previewOne ( const Entry&, const Conversion&, const Cancel& cancel = {} );
Converted convertOne ( const Entry&, const Conversion&, const Cancel& cancel = {} );
QString   validatedStem ( const QString& stem );
} // namespace view
