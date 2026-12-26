#pragma once
#include <memory>
#include <QImage>
#include <QImageIOHandler>

namespace Photo
{
inline bool validSize ( QSize s )
{
    return !s.isEmpty () && s.width () <= 65535 && s.height () <= 65535
        && qint64 ( s.width () ) * s.height () <= ( 128ll << 20 );
}
struct Description
{
    QSize          size;
    QImage::Format pixels = QImage::Format_RGBA8888;
    QVector<int>   delays;
    int            repeats = 0;
    int            count () const
    {
        return validSize ( size ) ? qMax ( 1, int ( delays.size () ) ) : 0;
    }
};
class Jxl
{
    struct State;
    std::unique_ptr<State> state;

public:
    Jxl ();
    ~Jxl ();
    bool inspect ( const QByteArray& bytes, Description& info );
    bool decode ( const QByteArray& bytes, int index, QImage& image );
};
bool wavelet ( const QByteArray& bytes, Description& info, QImage* image );
bool pcx ( const QByteArray& bytes, Description& info, QImage* image );
} // namespace Photo
