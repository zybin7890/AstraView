#include "canvas.h"

#include "design.h"
#include "operations.h"

#include <cmath>
#include <QApplication>
#include <QFutureWatcher>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QtConcurrentRun>
#include <QWheelEvent>
#include <utility>

namespace view
{
namespace
{
constexpr double minRatio = .0001, maxRatio = 64.;
QPointF          center ( const QSize& s )
{
    return { s.width () * .5, s.height () * .5 };
}

QList<QImage> displayCopies ( QList<QImage> frames, const QList<bool>& hdr, const QColorSpace& target )
{
    for ( int i = 0; i < frames.size (); ++i )
    {
        auto& image = frames[ i ];
        if ( hdr.value ( i ) || image.isNull () )
            continue;
        auto source = image.colorSpace ();
        if ( !source.isValid () )
            source = QColorSpace::SRgb;
        if ( source == target )
            continue;
        QImage converted;
        if ( image.colorSpace ().isValid () )
            converted = image.convertedToColorSpace ( target );
        else
        {
            converted = image.colorTransformed ( source.transformationToColorSpace ( target ) );
            converted.setColorSpace ( target );
        }
        if ( !converted.isNull () )
            image = std::move ( converted );
    }
    return frames;
}
} // namespace
Canvas::Canvas ( QWidget* parent )
    : QWidget ( parent )
{
    setObjectName ( "canvas" );
    setAccessibleName ( "图片画布" );
    setMinimumSize ( 180, 130 );
    setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Ignored );
    setFocusPolicy ( Qt::StrongFocus );
    setMouseTracking ( true );
    setAttribute ( Qt::WA_OpaquePaintEvent, true );
    singleClick.setSingleShot ( true );
    singleClick.setTimerType ( Qt::PreciseTimer );
    connect (
        &singleClick,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( isVisible () && !cropMode && !pendingClick.isEmpty () )
                emit mouseCommand ( std::exchange ( pendingClick, {} ), clickPosition );
        }
    );
    checks = QPixmap ( 20, 20 );
    checks.fill ( QColor ( "#303338" ) );
    QPainter checker ( &checks );
    checker.fillRect ( 0, 0, 10, 10, QColor ( "#444850" ) );
    checker.fillRect ( 10, 10, 10, 10, QColor ( "#444850" ) );
    refine.setSingleShot ( true );
    refine.setInterval ( 105 );
    connect ( &refine, &QTimer::timeout, this, &Canvas::resample );
    toastTimer.setSingleShot ( true );
    connect (
        &toastTimer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            toast.clear ();
            update ();
        }
    );
    hideArrows.setSingleShot ( true );
    connect (
        &hideArrows,
        &QTimer::timeout,
        this,
        [ this ]
        {
            showArrows = false;
            arrow      = 0;
            unsetCursor ();
            update ();
        }
    );
    spinnerTimer.setInterval ( 40 );
    connect (
        &spinnerTimer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            spinner = ( spinner + 24 ) % 360;
            update ( QRect ( width () - 55, 0, 55, 55 ) );
        }
    );
    easing.setStartValue ( 0. );
    easing.setEndValue ( 1. );
    easing.setDuration ( 135 );
    easing.setEasingCurve ( QEasingCurve::OutCubic );
    connect (
        &easing,
        &QVariantAnimation::valueChanged,
        this,
        [ this ] ( const QVariant& v )
        {
            scale  = initialScale + ( endScale - initialScale ) * v.toDouble ();
            origin = anchor - ( anchor - initialOrigin ) * ( scale / initialScale );
            clamp ();
            emit scaleChanged ();
            update ();
        }
    );
    connect (
        &easing,
        &QVariantAnimation::finished,
        this,
        [ this ]
        {
            invalidate ();
        }
    );
}

void Canvas::setMonitorSpace ( const QColorSpace& space )
{
    if ( space == monitorSpace )
        return;
    monitorSpace = space;
    prepareDisplay ();
    updateBackground ();
    invalidate ();
}

void Canvas::prepareDisplay ( bool animation )
{
    const auto version = ++colorRevision;
    colorPending       = false;
    paintImages        = images;
#if QT_VERSION >= QT_VERSION_CHECK( 6, 8, 0 )
    if ( !monitorSpace.isValidTarget () || images.isEmpty () )
        return;
#else
    if ( !monitorSpace.isValid () || images.isEmpty () )
        return;
#endif
    qsizetype bytes = 0;
    for ( int i = 0; i < images.size (); ++i )
    {
        const auto& frame  = images.at ( i );
        auto        source = frame.colorSpace ();
        if ( !source.isValid () )
            source = QColorSpace::SRgb;
        if ( !hdrPages.value ( i ) && source != monitorSpace )
            bytes += frame.sizeInBytes ();
    }
    if ( !bytes )
        return;
    if ( animation || bytes <= 8 * 1024 * 1024 )
    {
        paintImages = displayCopies ( images, hdrPages, monitorSpace );
        return;
    }
    // Keep at most one large conversion in flight. Coalesce navigation and
    // profile changes, and discard the result if the input has since changed.
    if ( colorBusy )
    {
        colorPending = true;
        return;
    }
    colorBusy    = true;
    auto watcher = new QFutureWatcher<QList<QImage>> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, watcher, version ]
        {
            colorBusy = false;
            watcher->deleteLater ();
            if ( colorPending )
            {
                prepareDisplay ();
                return;
            }
            if ( colorRevision != version )
                return;
            paintImages = watcher->result ();
            updateBackground ();
            invalidate ();
        }
    );
    watcher->setFuture ( QtConcurrent::run ( displayCopies, images, hdrPages, monitorSpace ) );
}

void Canvas::setFrames ( QList<QImage> frames, Mode mode, bool preserve, std::optional<double> offset )
{
    easing.stop ();
    setCropping ( false );
    error.clear ();
    images = std::move ( frames );
    prepareDisplay ();
    view = mode;
    layoutPages ();
    alignImage ( preserve, offset );
    updateBackground ();
    invalidate ();
}
void Canvas::setAnimationFrame ( const QImage& frame )
{
    if ( frame.isNull () || images.isEmpty () )
        return;
    if ( frame.size () != images.front ().size () )
        setFrames ( { frame }, view, true );
    else
    {
        images[ 0 ] = frame;
        prepareDisplay ( true );
        scaled.clear ();
        ++revision;
        refine.stop ();
        update ();
    }
}
void Canvas::setMode ( Mode mode )
{
    if ( images.isEmpty () )
    {
        view = mode;
        return;
    }
    easing.stop ();
    setCropping ( false );
    view = mode;
    layoutPages ();
    alignImage ( false );
    invalidate ();
}
void Canvas::setPrefs ( ViewPrefs value )
{
    cancelClick ();
    wheelRemainder = 0.;
    bool needAlign =
        prefs.stretch != value.stretch || prefs.comicWidth != value.comicWidth || prefs.comicGap != value.comicGap;
    bool needBackdrop = prefs.background != value.background;
    prefs             = value;
    if ( needAlign && view != Mode::Manual )
    {
        layoutPages ();
        alignImage ();
    }
    if ( needBackdrop )
        updateBackground ();
    invalidate ();
}
void Canvas::setSpinner ( bool busy )
{
    if ( busy )
        spinnerTimer.start ();
    else
        spinnerTimer.stop ();
    update ();
}
void Canvas::fail ( const QString& msg )
{
    setFrames ( {}, Mode::Fit );
    error = msg;
    update ();
}
void Canvas::notify ( const QString& msg, int timeout )
{
    toast = msg;
    toastTimer.start ( timeout );
    update ();
}
void Canvas::updateBackground ()
{
    backdrop = {};
    if ( !images.isEmpty () && prefs.background == Backdrop::Blur )
        backdrop = paintImages.front ().scaled ( 28, 28, Qt::IgnoreAspectRatio, Qt::FastTransformation );
}
void Canvas::layoutPages ()
{
    pages.clear ();
    extent = QSizeF ( 0, 0 );
    if ( images.isEmpty () )
        return;
    const qreal w = images.first ().width (), h = images.first ().height ();
    if ( view == Mode::Scroll )
    {
        qreal y = 0;
        for ( const auto& image : std::as_const ( images ) )
        {
            const auto pageH = image.height () * w / image.width ();
            pages.push_back ( QRectF ( 0, y, w, pageH ) );
            y += pageH
               + prefs.comicGap * w / qMax ( 1, prefs.comicWidth ? qMin ( prefs.comicWidth, width () ) : width () );
        }
        extent = { w, pages.constLast ().bottom () };
    }
    else if ( images.size () > 1 )
    {
        const auto rightW = images[ 1 ].width () * h / images[ 1 ].height ();
        const bool rtl    = view == Mode::PairRtl;
        pages.append ( QRectF ( rtl ? rightW : 0, 0, w, h ) );
        pages.append ( QRectF ( rtl ? 0 : w, 0, rightW, h ) );
        extent = { w + rightW, h };
    }
    else
    {
        pages.append ( QRectF ( 0, 0, w, h ) );
        extent = { w, h };
    }
}
void Canvas::alignImage ( bool preserve, std::optional<double> offset )
{
    if ( extent.isEmpty () )
        return;
    const qreal w = extent.width (), h = extent.height (), dpr = devicePixelRatioF ();
    const qreal sx = width () / w, sy = height () / h;
    if ( !preserve )
    {
        switch ( view )
        {
        case Mode::Actual:
            scale = 1. / dpr;
            break;
        case Mode::Width:
            scale = sx;
            break;
        case Mode::Height:
            scale = sy;
            break;
        case Mode::Scroll:
            scale = ( prefs.comicWidth ? qMin ( width (), prefs.comicWidth ) : width () ) / w;
            break;
        case Mode::Manual:
            break;
        default:
            scale = std::min ( sx, sy );
            if ( !prefs.stretch )
                scale = qMin ( 1. / dpr, scale );
            break;
        }
        scale  = qBound ( minRatio / dpr, scale, maxRatio / dpr );
        origin = { ( width () - w * scale ) / 2, ( height () - h * scale ) / 2 };
        if ( view == Mode::Width || view == Mode::Scroll )
            origin.setY ( 0 );
        if ( offset && view == Mode::Scroll )
        {
            // The old and new strip share a page, so keep its top at the same screen y.
            origin.setY (
                *offset < 0
                    ? -( pages.size () > 1 ? pages.at ( 1 ).top () : pages.first ().height () ) * scale - *offset
                    : -*offset
            );
        }
    }
    endScale = scale;
    clamp ();
    emit scaleChanged ();
}
void Canvas::clamp ()
{
    auto bound = [] ( double v, double viewport, double size )
    {
        return size <= viewport ? ( viewport - size ) / 2 : qBound ( viewport - size, v, 0. );
    };
    origin.setX ( bound ( origin.x (), width (), extent.width () * scale ) );
    origin.setY ( bound ( origin.y (), height (), extent.height () * scale ) );
    if ( view == Mode::Scroll && extent.height () * scale < height () )
        origin.setY ( 0 );
    if ( qAbs ( zoom () - 1 ) < 1e-6 )
    {
        const auto dpr = devicePixelRatioF ();
        origin.setX ( qRound ( origin.x () * dpr ) / dpr );
        origin.setY ( qRound ( origin.y () * dpr ) / dpr );
    }
}
void Canvas::invalidate ()
{
    ++revision;
    scaled.clear ();
    navigator = {};
    if ( !images.isEmpty () && prefs.sampling != Sampling::Pixel && prefs.filter
         && ( qAbs ( zoom () - 1 ) > .005 || prefs.filter == 2 ) )
        refine.start ();
    else
        refine.stop ();
    update ();
}
void Canvas::resample ()
{
    QList<QSize> sizes;
    bool         any = false;
    for ( int i = 0; i < pages.size (); ++i )
    {
        auto out = ( pages[ i ].size () * zoom () ).toSize ();
        if ( out.isEmpty () || qint64 ( out.width () ) * out.height () > 12 * 1024 * 1024 )
            out = {};
        else
            any = true;
        sizes.append ( out );
    }
    if ( !any )
        return;
    const auto serial  = revision;
    auto       watcher = new QFutureWatcher<QList<QImage>> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, watcher, serial ]
        {
            if ( revision == serial )
            {
                scaled = watcher->result ();
                update ();
            }
            watcher->deleteLater ();
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            [ input = paintImages,
                sizes,
                method  = int ( prefs.sampling ),
                sharpen = prefs.filter == 2 ? prefs.sharpness : 0 ] ()
            {
                QList<QImage> result;
                for ( int i = 0; i < sizes.size (); ++i )
                    result.append (
                        sizes[ i ].isEmpty () ? QImage{} : resamplePhoto ( input[ i ], sizes[ i ], method, sharpen )
                    );
                return result;
            }
        )
    );
}

void Canvas::zoomTo ( double target, QPointF focus, bool snap )
{
    if ( images.isEmpty () )
        return;
    auto dpr = devicePixelRatioF ();
    target   = qBound ( minRatio / dpr, target, maxRatio / dpr );
    if ( snap && qAbs ( target * dpr - 1 ) < .025 )
        target = 1. / dpr;
    easing.stop ();
    anchor        = focus;
    initialOrigin = origin;
    initialScale  = scale;
    endScale      = target;
    // Paired pages and the continuous strip retain their geometry until a new file is selected.
    if ( view != Mode::Scroll && view != Mode::Pair && view != Mode::PairRtl )
        view = Mode::Manual;
    ++revision;
    scaled.clear ();
    refine.stop ();
    if ( prefs.animation && qAbs ( scale - endScale ) > .00001 )
        easing.start ();
    else
    {
        scale  = endScale;
        origin = anchor - ( anchor - initialOrigin ) * ( scale / initialScale );
        clamp ();
        invalidate ();
        emit scaleChanged ();
    }
}
void Canvas::zoomAt ( double factor, QPointF pos )
{
    if ( pos.isNull () )
        pos = center ( size () );
    zoomTo ( endScale * factor, pos );
}
void Canvas::actual ( double ratio )
{
    zoomTo ( ratio / devicePixelRatioF (), center ( size () ) );
}
void Canvas::zoomStep ( int percentagePoints )
{
    // Successive presses start from the previous destination, even while easing.
    zoomTo ( endScale + percentagePoints * .01 / devicePixelRatioF (), center ( size () ), false );
}
void Canvas::panTo ( Qt::Alignment alignment )
{
    if ( images.isEmpty () )
        return;
    easing.stop ();
    scale         = endScale;
    const auto dx = width () - extent.width () * scale;
    const auto dy = height () - extent.height () * scale;
    origin.setX ( alignment & Qt::AlignLeft ? 0. : alignment & Qt::AlignRight ? dx : dx / 2 );
    origin.setY ( alignment & Qt::AlignTop ? 0. : alignment & Qt::AlignBottom ? dy : dy / 2 );
    clamp ();
    invalidate ();
    emit scaleChanged ();
}

void Canvas::pan ( QPointF delta )
{
    easing.stop ();
    endScale = scale;
    origin += delta;
    if ( view == Mode::Scroll && !pages.isEmpty () )
    {
        if ( origin.y () > 0 && hasPrevious )
        {
            const auto overlap = -origin.y ();
            clamp ();
            emit continued ( -1, overlap );
            return;
        }
        const qreal edge =
            origin.y () + ( pages.size () > 1 ? pages.at ( 1 ).top () : pages.first ().height () ) * scale;
        if ( edge <= 0 && hasNext )
        {
            clamp ();
            emit continued ( 1, -edge );
            return;
        }
    }
    clamp ();
    update ();
}
void Canvas::panOrNext ( int x, int y, bool page )
{
    const int delta = x ? x : y;
    if ( images.isEmpty () )
    {
        emit step ( delta );
        return;
    }
    const bool horizontal = x != 0;
    const auto old        = horizontal ? origin.x () : origin.y ();
    const auto range      = horizontal ? extent.width () * scale - width () : extent.height () * scale - height ();
    bool       atBoundary = range < .5 || ( delta < 0 && old >= -.5 ) || ( delta > 0 && old <= -range + .5 );
    if ( atBoundary
         && !( view == Mode::Scroll && !horizontal && ( ( delta < 0 && hasPrevious ) || ( delta > 0 && hasNext ) ) ) )
    {
        emit step ( view == Mode::PairRtl && horizontal ? -delta : delta );
        return;
    }
    const auto length = ( horizontal ? width () : height () ) * ( page ? .87 : .20 );
    pan ( { -x * length, -y * length } );
}

QPointF Canvas::toPhoto ( QPointF pos ) const
{
    const auto pt = ( pos - origin ) / scale;
    if ( images.isEmpty () )
        return {};
    return {
        qBound ( 0., pt.x (), double ( images[ 0 ].width () ) ),
        qBound ( 0., pt.y (), double ( images[ 0 ].height () ) )
    };
}
void Canvas::setCropping ( bool enabled )
{
    cancelClick ();
    cropMode = enabled;
    cornerA = cornerB = {};
    selecting         = false;
    if ( enabled )
    {
        setCursor ( Qt::CrossCursor );
        setFocus ();
    }
    else
        unsetCursor ();
    emit cropReady ( false );
    update ();
}
QRect Canvas::selection () const
{
    if ( !cropMode || images.isEmpty () )
        return {};
    return QRectF ( cornerA, cornerB ).normalized ().toAlignedRect ().intersected ( images[ 0 ].rect () );
}
void Canvas::paintBubble ( QPainter& p, const QString& msg, int y )
{
    const auto text = p.fontMetrics ().elidedText ( msg, Qt::ElideRight, qMax ( 50, width () - 68 ) );
    const int  w    = p.fontMetrics ().horizontalAdvance ( text ) + 32;
    QRectF     box ( ( width () - w ) / 2, y, w, 34 );
    p.setPen ( QColor ( 255, 255, 255, 43 ) );
    p.setBrush ( QColor ( 22, 25, 29, 229 ) );
    p.drawRoundedRect ( box, 10, 10 );
    p.setPen ( Qt::white );
    p.drawText ( box, Qt::AlignCenter, text );
}
void Canvas::paintCrop ( QPainter& p )
{
    const auto pick = selection ();
    if ( !pick.isEmpty () )
    {
        auto         rect = QRectF ( origin + QPointF ( pick.topLeft () ) * scale, QSizeF ( pick.size () ) * scale );
        QPainterPath path;
        path.addRect ( QRectF ( this->rect () ) );
        path.addRect ( rect );
        p.fillPath ( path, QColor ( 0, 0, 0, 146 ) );
        p.setPen ( QPen ( Qt::white, 1.0 ) );
        p.setBrush ( Qt::NoBrush );
        p.drawRect ( rect );
        const qreal arm = qMin ( 16., qMin ( rect.width (), rect.height () ) / 4. );
        p.setPen ( QPen ( Qt::white, 3., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        for ( int dx : { -1, 1 } )
            for ( int dy : { -1, 1 } )
            {
                QPointF corner ( dx > 0 ? rect.left () : rect.right (), dy > 0 ? rect.top () : rect.bottom () );
                p.drawPolyline ( QPolygonF{ corner + QPointF ( dx * arm, 0 ), corner, corner + QPointF ( 0, dy * arm ) } );
            }
        p.setPen ( QColor ( 255, 255, 255, 125 ) );
        for ( int i = 1; i <= 2; ++i )
        {
            auto x = rect.left () + rect.width () * i / 3, y = rect.top () + rect.height () * i / 3;
            p.drawLine ( QPointF ( x, rect.top () ), QPointF ( x, rect.bottom () ) );
            p.drawLine ( QPointF ( rect.left (), y ), QPointF ( rect.right (), y ) );
        }
    }
    QString text = pick.isEmpty () ? "拖动选择裁剪区域    Esc 取消"
                                   : QString ( "%1 × %2" ).arg ( pick.width () ).arg ( pick.height () );
    if ( !pick.isEmpty () )
        text += width () > 450 ? "    Enter 另存    Ctrl+C 复制    Esc 取消" : "    Enter 另存    Esc 取消";
    paintBubble ( p, text, 18 );
}
void Canvas::paintMap ( QPainter& p )
{
    navigator = {};
    if ( !prefs.map || images.isEmpty () || view == Mode::Scroll || cropMode || width () < 420 || height () < 280 )
        return;
    if ( extent.width () * scale <= width () + 1 && extent.height () * scale <= height () + 1 )
        return;
    auto scaledSize = extent.scaled ( QSizeF ( 132, 95 ), Qt::KeepAspectRatio );
    if ( scaledSize.width () < 12 || scaledSize.height () < 12 )
        return;
    navigator = QRectF (
        QPointF ( width () - scaledSize.width () - 21, height () - scaledSize.height () - 20 - overlayInset ),
        scaledSize
    );
    p.setPen ( QPen ( QColor ( 255, 255, 255, 54 ), 1 ) );
    p.setBrush ( QColor ( 20, 23, 28, 218 ) );
    p.drawRoundedRect ( navigator.adjusted ( -6, -6, 6, 6 ), 8, 8 );
    auto ratio = navigator.width () / extent.width ();
    p.setRenderHint ( QPainter::SmoothPixmapTransform, false );
    for ( int i = 0; i < pages.size (); ++i )
        p.drawImage (
            QRectF ( navigator.topLeft () + pages[ i ].topLeft () * ratio, pages[ i ].size () * ratio ),
            paintImages[ i ]
        );
    const auto   area = QRectF ( navigator.topLeft () - origin * ratio / scale, QSizeF ( size () ) * ratio / scale )
                            .intersected ( navigator );
    QPainterPath clip;
    clip.addRect ( navigator );
    clip.addRect ( area );
    p.fillPath ( clip, QColor ( 0, 0, 0, 125 ) );
    p.setPen ( QPen ( colors ().accent, 1.4 ) );
    p.setBrush ( Qt::NoBrush );
    p.drawRect ( area );
}
void Canvas::paintArrows ( QPainter& p )
{
    if ( !showArrows || !prefs.arrows || drag || cropMode || width () < 400 )
        return;
    for ( int side : { -1, 1 } )
    {
        auto c = QPointF ( side < 0 ? 30 : width () - 30, height () / 2 );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( 18, 22, 26, side == arrow ? 220 : 130 ) );
        p.drawEllipse ( c, 20, 20 );
        p.setPen ( QPen ( Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.drawPolyline ( QPolygonF (
            { c + QPointF ( -side * 2.5, -6 ), c + QPointF ( side * 3.5, 0 ), c + QPointF ( -side * 2.5, 6 ) }
        ) );
    }
}
void Canvas::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.fillRect (
        rect (),
        images.isEmpty () ? colors ().canvas : prefs.background == Backdrop::Black   ? QColor ( Qt::black )
        : prefs.background == Backdrop::White ? QColor ( Qt::white )
                                              : prefs.background == Backdrop::Theme ? colors ().canvas : QColor ( "#212121" )
    );
    if ( !backdrop.isNull () )
    {
        p.setRenderHint ( QPainter::SmoothPixmapTransform );
        p.drawImage ( rect (), backdrop );
        p.fillRect ( rect (), QColor ( 7, 10, 14, 136 ) );
    }
    p.setRenderHint ( QPainter::Antialiasing );
    for ( int i = 0; i < pages.size (); ++i )
    {
        const auto& img = ( i < scaled.size () && !scaled[ i ].isNull () ) ? scaled[ i ] : paintImages.at ( i );
        QRectF      box ( origin + pages[ i ].topLeft () * scale, pages[ i ].size () * scale );
        if ( !box.intersects ( rect () ) )
            continue;
        if ( img.hasAlphaChannel () && prefs.alpha != Alpha::None )
        {
            const auto canvas = rect ().intersected ( box.toAlignedRect () );
            if ( prefs.alpha == Alpha::Grid )
                p.drawTiledPixmap ( canvas, checks );
            else
                p.fillRect ( canvas, prefs.alpha == Alpha::White ? Qt::white : Qt::black );
        }
        p.setRenderHint (
            QPainter::SmoothPixmapTransform,
            prefs.filter && prefs.sampling != Sampling::Pixel && qAbs ( zoom () - 1 ) > .0001
        );
        // Clip source geometry as well as destination on very large images.
        auto visible = box.intersected ( rect ().adjusted ( -1, -1, 1, 1 ) );
        auto src     = QRectF (
            ( visible.left () - box.left () ) * img.width () / box.width (),
            ( visible.top () - box.top () ) * img.height () / box.height (),
            visible.width () * img.width () / box.width (),
            visible.height () * img.height () / box.height ()
        );
        p.drawImage ( visible, img, src );
    }
    if ( !error.isEmpty () )
        paintBubble ( p, error, height () / 2 - 17 );
    paintMap ( p );
    paintArrows ( p );
    if ( cropMode )
        paintCrop ( p );
    if ( !toast.isEmpty () )
        paintBubble ( p, toast, qMax ( 8, height () - 57 - overlayInset ) );
    if ( spinnerTimer.isActive () )
    {
        p.setPen ( QPen ( colors ().accent, 2.4, Qt::SolidLine, Qt::RoundCap ) );
        p.drawArc ( QRectF ( width () - 36, 16, 18, 18 ), spinner * 16, 268 * 16 );
    }
}
void Canvas::resizeEvent ( QResizeEvent* e )
{
    if ( images.isEmpty () )
        return;
    easing.stop ();
    if ( view == Mode::Manual )
        origin += center ( e->size () ) - center ( e->oldSize () );
    if ( view == Mode::Scroll && prefs.comicGap )
        layoutPages ();
    const auto oldScale = scale, oldY = origin.y ();
    alignImage ( view == Mode::Manual );
    if ( view == Mode::Scroll || view == Mode::Width )
    {
        origin.setY ( oldY * scale / oldScale );
        clamp ();
    }
    invalidate ();
}
void Canvas::moveMap ( QPointF pos )
{
    if ( navigator.isEmpty () )
        return;
    origin = center ( size () ) - ( pos - navigator.topLeft () ) * ( extent.width () / navigator.width () ) * scale;
    clamp ();
    update ();
}
int Canvas::edgeAt ( QPointF pos ) const
{
    if ( cropMode || !prefs.arrows || width () < 400 || qAbs ( pos.y () - height () * .5 ) > 23 )
        return 0;
    return qAbs ( pos.x () - 30 ) < 23 ? -1 : qAbs ( pos.x () - width () + 30 ) < 23 ? 1 : 0;
}
void Canvas::cancelClick ()
{
    singleClick.stop ();
    pendingClick.clear ();
    clickCandidate = false;
}
QString Canvas::leftClickAction ( QPointF p ) const
{
    if ( prefs.clickSides && width () >= 400 )
    {
        if ( p.x () < width () / 8. )
            return view == Mode::PairRtl ? "next" : "previous";
        if ( p.x () >= width () * 7. / 8. )
            return view == Mode::PairRtl ? "previous" : "next";
    }
    return prefs.mouseBindings.value (
        MouseInput::Left,
        prefs.clickControls ? QString ( "toggleControls" ) : QString ()
    );
}
void Canvas::mousePressEvent ( QMouseEvent* e )
{
    setFocus ( Qt::MouseFocusReason );
    cancelClick ();
    auto button = [ this, e ] ( MouseInput key, const QString& fallback )
    {
        emit mouseCommand ( prefs.mouseBindings.value ( key, fallback ), e->position () );
    };
    if ( e->button () == Qt::RightButton )
    {
        button ( MouseInput::Right, "contextPopup" );
        return;
    }
    if ( e->button () == Qt::BackButton || e->button () == Qt::ForwardButton )
    {
        if ( e->button () == Qt::BackButton )
            button ( MouseInput::Back, "previous" );
        else
            button ( MouseInput::Forward, "next" );
        return;
    }
    if ( e->button () == Qt::MiddleButton )
    {
        button ( MouseInput::Middle, "toggleSize" );
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
    easing.stop ();
    down = e->position ();
    if ( cropMode )
    {
        selecting = true;
        cornerA = cornerB = toPhoto ( down );
        update ();
        return;
    }
    if ( showArrows && edgeAt ( down ) )
    {
        emit step ( edgeAt ( down ) * ( view == Mode::PairRtl ? -1 : 1 ) );
        return;
    }
    if ( navigator.contains ( down ) )
    {
        mapDrag = true;
        moveMap ( down );
        return;
    }
    drag             = true;
    clickPosition    = down;
    const auto click = leftClickAction ( down );
    clickCandidate   = !images.isEmpty () && e->modifiers () == Qt::NoModifier && !click.isEmpty () && click != "none";
    if ( extent.width () * scale > width () || extent.height () * scale > height () )
        setCursor ( Qt::ClosedHandCursor );
}
void Canvas::mouseMoveEvent ( QMouseEvent* e )
{
    auto pos = e->position ();
    emit movePointer ( pos.toPoint () );
    if ( selecting )
    {
        cornerB = toPhoto ( pos );
        update ();
        return;
    }
    if ( mapDrag )
    {
        moveMap ( pos );
        return;
    }
    if ( drag )
    {
        if ( clickCandidate )
        {
            if ( ( pos - clickPosition ).manhattanLength () < QApplication::startDragDistance () )
                return;
            clickCandidate = false;
        }
        pan ( pos - down );
        down = pos;
        return;
    }
    if ( cropMode )
        return;
    auto next    = edgeAt ( pos );
    bool visible = pos.x () < 80 || pos.x () > width () - 80;
    if ( visible != showArrows || next != arrow )
    {
        showArrows = visible;
        arrow      = next;
        update ();
    }
    setCursor (
        arrow                                                                            ? Qt::PointingHandCursor
        : navigator.contains ( pos )                                                     ? Qt::CrossCursor
        : ( extent.width () * scale > width () || extent.height () * scale > height () ) ? Qt::OpenHandCursor
                                                                                         : Qt::ArrowCursor
    );
    hideArrows.start ( 1850 );
}
void Canvas::mouseReleaseEvent ( QMouseEvent* e )
{
    if ( e->button () != Qt::LeftButton )
        return;
    const bool clicked = drag && clickCandidate && rect ().contains ( e->position ().toPoint () )
                      && ( e->position () - clickPosition ).manhattanLength () < QApplication::startDragDistance ();
    drag = mapDrag = selecting = clickCandidate = false;
    if ( cropMode )
    {
        cornerB = toPhoto ( e->position () );
        emit cropReady ( !selection ().isEmpty () );
        update ();
    }
    else
    {
        unsetCursor ();
        if ( clicked )
        {
            // A double-click first delivers an ordinary click. Wait for the system interval before dispatching.
            pendingClick = leftClickAction ( clickPosition );
            singleClick.start ( QApplication::doubleClickInterval () );
        }
    }
}
void Canvas::mouseDoubleClickEvent ( QMouseEvent* e )
{
    cancelClick ();
    if ( e->button () == Qt::LeftButton && !cropMode && !edgeAt ( e->position () )
         && !navigator.contains ( e->position () ) )
    {
        drag = false;
        emit mouseCommand ( prefs.mouseBindings.value ( MouseInput::DoubleLeft, "window" ), e->position () );
    }
}
void Canvas::leaveEvent ( QEvent* )
{
    showArrows = false;
    arrow      = 0;
    update ();
}
void Canvas::wheelEvent ( QWheelEvent* e )
{
    qreal delta = e->angleDelta ().y () / 120.;
    if ( delta == 0 && !e->pixelDelta ().isNull () )
        delta = e->pixelDelta ().y () / 90.;
    if ( delta == 0 )
    {
        e->ignore ();
        return;
    }
    e->accept ();
    cancelClick ();
    const bool ctrl    = e->modifiers ().testFlag ( Qt::ControlModifier );
    const auto binding = prefs.mouseBindings.value ( delta > 0 ? MouseInput::WheelUp : MouseInput::WheelDown );
    if ( !cropMode && e->modifiers () == Qt::NoModifier && !binding.isEmpty () )
    {
        if ( e->phase () == Qt::ScrollBegin || delta * wheelRemainder < 0 )
            wheelRemainder = 0.;
        wheelRemainder += delta;
        if ( std::abs ( wheelRemainder ) >= 1. )
        {
            wheelRemainder = std::fmod ( wheelRemainder, 1. );
            emit mouseCommand ( binding, e->position () );
        }
        return;
    }
    wheelRemainder = 0.;
    if ( !ctrl && ( view == Mode::Scroll || view == Mode::Width ) )
    {
        pan ( { 0, e->pixelDelta ().isNull () ? delta * height () * .17 : double ( e->pixelDelta ().y () ) } );
    }
    else if ( !ctrl && ( prefs.wheelTurn || e->modifiers ().testFlag ( Qt::ShiftModifier ) ) )
    {
        emit step ( delta > 0 ? -1 : 1 );
    }
    else
        zoomAt ( std::pow ( 1.2, delta ), e->position () );
}
bool Canvas::event ( QEvent* e )
{
    if ( e->type () == QEvent::Hide || e->type () == QEvent::WindowDeactivate || e->type () == QEvent::FocusOut )
    {
        cancelClick ();
        drag = mapDrag = selecting = false;
        wheelRemainder             = 0.;
    }
    if ( e->type () == QEvent::NativeGesture )
    {
        auto* g = static_cast<QNativeGestureEvent*> ( e );
        if ( g->gestureType () == Qt::ZoomNativeGesture )
        {
            zoomAt ( 1. + g->value (), g->position () );
            return true;
        }
    }
    return QWidget::event ( e );
}
} // namespace view
