#pragma once
#include "source.h"

#include <QCache>
#include <QSet>
#include <QThreadPool>
#include <QWidget>

namespace view
{

class Thumbnails final : public QObject
{
    Q_OBJECT
public:
    explicit Thumbnails ( QObject* );
    ~Thumbnails () override;
    QImage get ( const Entry& );
    void   reset ( bool color, bool rotate = true );
signals:
    void ready ( const QString& );

private:
    QThreadPool             pool;
    QCache<QString, QImage> cache{ 48 * 1024 };
    QSet<QString>           pending;
    Cancel                  cancel      = std::make_shared<std::atomic_bool> ( false );
    bool                    manageColor = true, autoRotate = true;
};
class Filmstrip final : public QWidget
{
    Q_OBJECT
public:
    explicit Filmstrip ( Thumbnails*, QWidget* parent = nullptr );
    void populate ( const QList<Entry>& entries );
    void select ( int index, int count = 1 );
signals:
    void jump ( int index );
    void grid ();

protected:
    void paintEvent ( QPaintEvent* ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void wheelEvent ( QWheelEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void leaveEvent ( QEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void keyPressEvent ( QKeyEvent* ) override;

private:
    int          indexAt ( int x ) const;
    int          capacity () const;
    int          startX () const;
    void         center ();
    int          first = 0, selected = -1, hover = -1, span = 1;
    QList<Entry> entries;
    Thumbnails*  thumbs;
};
int choosePage ( QWidget* parent, Thumbnails* thumbs, const QList<Entry>& entries, int current );
} // namespace view
