#pragma once
#include <optional>
#include <QColorSpace>
#include <QHash>
#include <QImage>
#include <QRectF>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

namespace view
{

enum class Mode
{
    Fit,
    Actual,
    Width,
    Height,
    Pair,
    PairRtl,
    Scroll,
    Manual
};
enum class Backdrop
{
    Dark,
    Black,
    White,
    Blur,
    Theme
};
enum class Alpha
{
    Grid,
    White,
    Black,
    None
};
enum class Sampling
{
    Bilinear,
    Bicubic,
    Lanczos,
    Pixel
};
enum class MouseInput
{
    Left,
    DoubleLeft,
    Middle,
    Right,
    Back,
    Forward,
    WheelUp,
    WheelDown
};
struct ViewPrefs
{
    Backdrop                   background = Backdrop::Theme;
    Alpha                      alpha      = Alpha::Grid;
    Sampling                   sampling   = Sampling::Bicubic;
    bool                       stretch = true, wheelTurn = false, animation = true, map = true, arrows = true;
    int                        comicWidth = 0, comicGap = 0;
    int                        filter = 1, sharpness = 20;
    bool                       lockZoom      = false;
    bool                       clickControls = false, clickSides = false;
    QHash<MouseInput, QString> mouseBindings;
};

class Canvas final : public QWidget
{
    Q_OBJECT
public:
    explicit Canvas ( QWidget* parent = nullptr );
    void setFrames ( QList<QImage> frames, Mode mode, bool preserve = false, std::optional<double> offset = {} );
    void setAnimationFrame ( const QImage& );
    void setMode ( Mode mode );
    void setPrefs ( ViewPrefs );
    void setMonitorSpace ( const QColorSpace& );
    void setHdrPages ( const QList<bool>& pages )
    {
        hdrPages = pages;
    }
    void fail ( const QString& error );
    void setSpinner ( bool );
    void cancelClick ();
    void setCropping ( bool );
    bool cropping () const
    {
        return cropMode;
    }
    QRect  selection () const;
    QImage displayed () const
    {
        return images.isEmpty () ? QImage () : images.first ();
    }
    Mode mode () const
    {
        return view;
    }
    double zoom () const
    {
        return scale * devicePixelRatioF ();
    }
    QPointF position () const
    {
        return origin;
    }
    void zoomAt ( double factor, QPointF pos = {} );
    void zoomStep ( int percentagePoints );
    void actual ( double ratio );
    void panTo ( Qt::Alignment alignment );
    void panOrNext ( int x, int y, bool page = false );
    void setContinuations ( bool before, bool after )
    {
        hasPrevious = before;
        hasNext     = after;
    }
    void notify ( const QString&, int timeout = 1800 );
    void setOverlayInset ( int px )
    {
        if ( overlayInset != px )
        {
            overlayInset = px;
            update ();
        }
    }
signals:
    void scaleChanged ();
    void step ( int delta );
    void continued ( int delta, double offset );
    void movePointer ( QPoint pos );
    void mouseCommand ( QString id, QPointF position );
    void cropReady ( bool ready );
    void selectArea ();

protected:
    void paintEvent ( QPaintEvent* ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void mouseReleaseEvent ( QMouseEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void mouseDoubleClickEvent ( QMouseEvent* ) override;
    void leaveEvent ( QEvent* ) override;
    void wheelEvent ( QWheelEvent* ) override;
    bool event ( QEvent* ) override;

private:
    QList<QImage> images;
    // Display copies never become the input to export, crop, clipboard or editing.
    QList<QImage>     paintImages;
    QList<bool>       hdrPages;
    QColorSpace       monitorSpace;
    quint64           colorRevision = 0;
    bool              colorBusy = false, colorPending = false;
    void              prepareDisplay ( bool animation = false );
    QList<QRectF>     pages;
    QList<QImage>     scaled;
    QImage            backdrop;
    QPixmap           checks;
    QPointF           origin, down, cornerA, cornerB;
    QSizeF            extent;
    QRectF            navigator;
    double            scale = 1., endScale = 1.;
    Mode              view = Mode::Fit;
    ViewPrefs         prefs;
    QVariantAnimation easing;
    QTimer            refine, toastTimer, spinnerTimer, hideArrows;
    QTimer            singleClick;
    QPointF           clickPosition;
    QString           pendingClick;
    bool              clickCandidate = false;
    double            wheelRemainder = 0.;
    int               spinner = 0, arrow = 0, overlayInset = 0;
    qint64            revision = 0;
    bool              drag = false, mapDrag = false, cropMode = false, selecting = false;
    bool              hasPrevious = false, hasNext = false, showArrows = false;
    QString           error, toast;
    QPointF           anchor;
    double            initialScale = 1.;
    QPointF           initialOrigin;
    void              layoutPages ();
    void              alignImage ( bool preserve = false, std::optional<double> offset = {} );
    void              clamp ();
    void              pan ( QPointF delta );
    void              zoomTo ( double target, QPointF focus, bool snap = true );
    void              invalidate ();
    void              resample ();
    void              updateBackground ();
    QPointF           toPhoto ( QPointF pos ) const;
    void              moveMap ( QPointF pos );
    int               edgeAt ( QPointF ) const;
    QString           leftClickAction ( QPointF ) const;
    void              paintMap ( QPainter& );
    void              paintArrows ( QPainter& );
    void              paintBubble ( QPainter&, const QString& msg, int y );
    void              paintCrop ( QPainter& );
};

} // namespace view
