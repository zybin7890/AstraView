#include "design.h"

#include <cmath>
#include <QAbstractItemView>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QLibraryInfo>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QPushButton>
#include <QScreen>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTranslator>
#include <QVariantAnimation>
#include <QWheelEvent>
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <dwmapi.h>
// clang-format on
#endif

namespace view
{
namespace
{
class ViewStyle final : public QProxyStyle
{
public:
    ViewStyle ()
        : QProxyStyle ( QStyleFactory::create ( "Fusion" ) )
    {
    }
    QIcon standardIcon ( StandardPixmap id, const QStyleOption* option, const QWidget* widget ) const override
    {
        // Some desktop themes request stock button icons even for QMessageBox.
        switch ( id )
        {
        case SP_DialogOkButton:
        case SP_DialogApplyButton:
        case SP_DialogYesButton:
        case SP_DialogYesToAllButton:
            return icon ( Glyph::Check );
        case SP_DialogCancelButton:
        case SP_DialogCloseButton:
        case SP_DialogNoButton:
        case SP_DialogNoToAllButton:
            return icon ( Glyph::Close );
        default:
            return QProxyStyle::standardIcon ( id, option, widget );
        }
    }
    int styleHint (
        StyleHint           hint,
        const QStyleOption* option,
        const QWidget*      widget,
        QStyleHintReturn*   data
    ) const override
    {
        // Menu-style combo scrollers can cover the first and last rows of a
        // four-item list. Use a regular list view and an actual scroll bar.
        if ( hint == SH_ComboBox_Popup )
            return 0;
        // Keep the command order on short screens instead of flowing the
        // last few actions into a second, mostly empty column.
        if ( hint == SH_Menu_Scrollable )
            return 1;
        return QProxyStyle::styleHint ( hint, option, widget, data );
    }
    void drawPrimitive (
        PrimitiveElement    element,
        const QStyleOption* opt,
        QPainter*           p,
        const QWidget*      w
    ) const override
    {
        if ( element == PE_IndicatorArrowDown || element == PE_IndicatorArrowUp || element == PE_IndicatorArrowRight
             || element == PE_IndicatorArrowLeft )
        {
            p->save ();
            p->setRenderHint ( QPainter::Antialiasing );
            p->translate ( QRectF ( opt->rect ).center () );
            p->rotate (
                element == PE_IndicatorArrowDown    ? 0
                : element == PE_IndicatorArrowUp    ? 180
                : element == PE_IndicatorArrowRight ? -90
                                                    : 90
            );
            p->setPen ( QPen (
                opt->state & State_Enabled ? QColor ( "#ededed" ) : QColor ( "#828282" ),
                1.15,
                Qt::SolidLine,
                Qt::RoundCap,
                Qt::RoundJoin
            ) );
            p->drawPolyline ( QPolygonF{ { -3, -1.5 }, { 0, 1.5 }, { 3, -1.5 } } );
            p->restore ();
            return;
        }
        if ( element == PE_IndicatorCheckBox || element == PE_IndicatorRadioButton
             || element == PE_IndicatorItemViewItemCheck )
        {
            bool checked = opt->state & State_On;
            p->save ();
            p->setRenderHint ( QPainter::Antialiasing );
            auto box  = QRectF ( opt->rect ).adjusted ( .9, .9, -.9, -.9 );
            auto c    = box.center ();
            auto tint = ( opt->state & State_Enabled ) ? QColor ( "#1484e3" ) : QColor ( "#686868" );
            p->setPen ( QPen ( checked ? tint : QColor ( "#a9a9a9" ), 1.1 ) );
            p->setBrush ( checked ? tint : QColor ( 32, 32, 32, 80 ) );
            if ( element == PE_IndicatorRadioButton )
            {
                if ( checked )
                {
                    if ( w && w->window ()->objectName () == "picturePopup" )
                        tint = QColor ( "#f3f3f3" );
                    else if ( opt->state & State_Enabled )
                        tint = QColor ( "#329afa" );
                    p->setBrush ( QColor ( 25, 25, 25, 98 ) );
                    p->setPen ( QPen ( tint, 1.0 ) );
                }
                p->drawEllipse ( box );
                if ( checked )
                {
                    p->setBrush ( tint );
                    p->setPen ( Qt::NoPen );
                    const auto radius = qMin ( box.width (), box.height () ) * .32;
                    p->drawEllipse ( c, radius, radius );
                }
            }
            else
            {
                p->drawRoundedRect ( box, 2.7, 2.7 );
                if ( checked )
                {
                    p->setPen ( QPen ( Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
                    p->drawPolyline (
                        QPolygonF{ c + QPointF ( -3, 0 ), c + QPointF ( -1, 2.1 ), c + QPointF ( 3.6, -2.5 ) }
                    );
                }
            }
            p->restore ();
            return;
        }
        QProxyStyle::drawPrimitive ( element, opt, p, w );
    }
    void polish ( QWidget* widget ) override
    {
        QProxyStyle::polish ( widget );
        if ( qobject_cast<QMenu*> ( widget ) )
            widget->setAttribute ( Qt::WA_TranslucentBackground );
    }
};
class WindowFinish final : public QObject
{
public:
    explicit WindowFinish ( QObject* owner )
        : QObject ( owner )
    {
    }
    bool eventFilter ( QObject* o, QEvent* e ) override
    {
        const auto t = e->type ();
        if ( t == QEvent::Show || t == QEvent::WinIdChange )
        {
            auto w = qobject_cast<QWidget*> ( o );
            if ( w && w->isWindow ()
                 && ( qobject_cast<QDialog*> ( w ) || w->windowType () == Qt::Popup
                      || w->objectName () == "AstraView" ) )
                darkTitleBar ( w );
        }
        return false;
    }
};
QPixmap symbol ( Glyph glyph, QColor color )
{
    QPixmap img ( 72, 72 );
    img.fill ( Qt::transparent );
    QPainter p ( &img );
    p.setRenderHint ( QPainter::Antialiasing );
    p.scale ( 3, 3 );
    p.setPen ( QPen ( color, 1.72, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    auto line = [ & ] ( qreal x, qreal y, qreal u, qreal v )
    {
        p.drawLine ( QPointF ( x, y ), QPointF ( u, v ) );
    };
    auto poly = [ & ] ( std::initializer_list<QPointF> points )
    {
        p.drawPolyline ( points.begin (), int ( points.size () ) );
    };
    auto rect = [ & ] ( qreal x, qreal y, qreal w, qreal h, qreal r = 2. )
    {
        p.drawRoundedRect ( QRectF ( x, y, w, h ), r, r );
    };
    auto circle = [ & ] ( qreal x, qreal y, qreal r )
    {
        p.drawEllipse ( QPointF ( x, y ), r, r );
    };
    auto dot = [ & ] ( qreal x, qreal y, qreal r = 1.3 )
    {
        p.save ();
        p.setPen ( Qt::NoPen );
        p.setBrush ( color );
        circle ( x, y, r );
        p.restore ();
    };
    auto fill = [ & ] ( std::initializer_list<QPointF> points )
    {
        p.save ();
        p.setBrush ( color );
        p.drawPolygon ( points.begin (), int ( points.size () ) );
        p.restore ();
    };
    switch ( glyph )
    {
    case Glyph::Folder:
    case Glyph::Open:
        poly ( { { 2.5, 18 }, { 2.5, 5.5 }, { 3.5, 4.5 }, { 9, 4.5 }, { 11.5, 7 }, { 19, 7 }, { 20, 8 }, { 20, 10 } } );
        poly ( { { 2.5, 18 }, { 3.5, 19.5 }, { 18.5, 19.5 }, { 21.8, 10.5 }, { 5.8, 10.5 }, { 2.5, 18 } } );
        break;
    case Glyph::Back:
    case Glyph::Forward:
    case Glyph::First:
    case Glyph::Last:
        if ( glyph == Glyph::Forward || glyph == Glyph::Last )
        {
            p.translate ( 24, 0 );
            p.scale ( -1, 1 );
        }
        poly ( { { 15, 5 }, { 8, 12 }, { 15, 19 } } );
        if ( glyph == Glyph::First || glyph == Glyph::Last )
            line ( 4, 5, 4, 19 );
        break;
    case Glyph::Grid:
        for ( int x : { 3, 13 } )
            for ( int y : { 3, 13 } )
                rect ( x, y, 7, 7, 1.5 );
        break;
    case Glyph::Strip:
        rect ( 2.5, 4, 19, 16, 2.5 );
        line ( 3, 14, 21, 14 );
        line ( 9, 14, 9, 20 );
        line ( 15, 14, 15, 20 );
        break;
    case Glyph::View:
    case Glyph::File:
        rect ( 2.5, 4, 19, 16 );
        circle ( 8, 9, 1.6 );
        poly ( { { 3, 18 }, { 9, 12.5 }, { 12, 15.2 }, { 16, 10.5 }, { 21, 15 } } );
        break;
    case Glyph::Width:
        line ( 3, 5, 3, 19 );
        line ( 21, 5, 21, 19 );
        line ( 6, 12, 18, 12 );
        poly ( { { 9, 9 }, { 6, 12 }, { 9, 15 } } );
        poly ( { { 15, 9 }, { 18, 12 }, { 15, 15 } } );
        break;
    case Glyph::Actual:
        rect ( 2, 4, 20, 16 );
        poly ( { { 6, 10 }, { 8, 8 }, { 8, 16 } } );
        dot ( 12, 10, 0.9 );
        dot ( 12, 14, 0.9 );
        poly ( { { 14, 10 }, { 16, 8 }, { 16, 16 } } );
        break;
    case Glyph::Fit:
    case Glyph::Full:
    case Glyph::ExitFull:
        p.translate ( 12, 12 );
        if ( glyph == Glyph::Fit )
            rect ( -5, -3.5, 10, 7, 1.3 );
        for ( int i = 0; i < 4; ++i )
        {
            if ( glyph == Glyph::ExitFull )
                poly ( { { -9, -4 }, { -4, -4 }, { -4, -9 } } );
            else
                poly ( { { -9, -4 }, { -9, -9 }, { -4, -9 } } );
            p.rotate ( 90 );
        }
        break;
    case Glyph::Double:
        rect ( 2, 4, 20, 16 );
        line ( 12, 4, 12, 20 );
        break;
    case Glyph::Vertical:
        rect ( 5, 2, 14, 20 );
        line ( 5, 10, 19, 10 );
        line ( 5, 14, 19, 14 );
        break;
    case Glyph::Sort:
        line ( 4, 6, 13, 6 );
        line ( 4, 11, 11, 11 );
        line ( 4, 16, 8, 16 );
        line ( 17, 5, 17, 19 );
        poly ( { { 13, 15 }, { 17, 19 }, { 21, 15 } } );
        break;
    case Glyph::Minus:
    case Glyph::Plus:
        line ( 5, 12, 19, 12 );
        if ( glyph == Glyph::Plus )
            line ( 12, 5, 12, 19 );
        break;
    case Glyph::Reset:
    case Glyph::RotateL:
    case Glyph::Rotate:
        if ( glyph != Glyph::Rotate )
        {
            p.translate ( 24, 0 );
            p.scale ( -1, 1 );
        }
        p.drawArc ( QRectF ( 3.5, 3.5, 17, 17 ), 27 * 16, 299 * 16 );
        poly ( { { 20.5, 3.5 }, { 20.5, 9 }, { 15, 9 } } );
        break;
    case Glyph::Flip:
        line ( 12, 2.5, 12, 21.5 );
        poly ( { { 8, 5 }, { 2, 18 }, { 8, 18 }, { 8, 5 } } );
        poly ( { { 16, 5 }, { 22, 18 }, { 16, 18 }, { 16, 5 } } );
        break;
    case Glyph::Info:
        circle ( 12, 12, 9 );
        line ( 12, 11, 12, 16 );
        dot ( 12, 7.7, 1.1 );
        break;
    case Glyph::Save:
        line ( 12, 3, 12, 15 );
        poly ( { { 7, 10 }, { 12, 15 }, { 17, 10 } } );
        poly ( { { 4, 15 }, { 4, 20 }, { 20, 20 }, { 20, 15 } } );
        break;
    case Glyph::Convert:
        poly ( { { 4, 10 }, { 4, 6 }, { 20, 6 }, { 16, 2 } } );
        poly ( { { 20, 14 }, { 20, 18 }, { 4, 18 }, { 8, 22 } } );
        line ( 20, 6, 16, 10 );
        line ( 4, 18, 8, 14 );
        break;
    case Glyph::Heart:
    {
        QPainterPath heart;
        heart.moveTo ( 12, 20.6 );
        heart.cubicTo ( 10, 18.6, 2.5, 14.1, 2.5, 8.7 );
        heart.cubicTo ( 2.5, 3, 9, 1.7, 12, 6.6 );
        heart.cubicTo ( 15, 1.7, 21.5, 3, 21.5, 8.7 );
        heart.cubicTo ( 21.5, 14.1, 14, 18.6, 12, 20.6 );
        if ( color == accent )
            p.fillPath ( heart, color );
        p.drawPath ( heart );
        break;
    }
    case Glyph::Sliders:
        for ( int i = 0; i < 3; ++i )
        {
            qreal y = 5.5 + i * 6.5, x = i == 1 ? 15 : 8.5;
            line ( 3, y, x - 2.2, y );
            line ( x + 2.2, y, 21, y );
            circle ( x, y, 2.2 );
        }
        break;
    case Glyph::Play:
        fill ( { { 7, 5 }, { 19, 12 }, { 7, 19 } } );
        break;
    case Glyph::Pause:
        p.fillRect ( QRectF ( 6, 5, 4, 14 ), color );
        p.fillRect ( QRectF ( 14, 5, 4, 14 ), color );
        break;
    case Glyph::PreviousFrame:
    case Glyph::NextFrame:
        if ( glyph == Glyph::PreviousFrame )
        {
            p.translate ( 24, 0 );
            p.scale ( -1, 1 );
        }
        fill ( { { 5, 6 }, { 14, 12 }, { 5, 18 } } );
        line ( 18, 5, 18, 19 );
        break;
    case Glyph::Close:
        line ( 6, 6, 18, 18 );
        line ( 18, 6, 6, 18 );
        break;
    case Glyph::More:
    case Glyph::Dots:
        for ( int x : { 5, 12, 19 } )
            dot ( x, 12, 1.6 );
        break;
    case Glyph::Down:
        poly ( { { 6, 9 }, { 12, 15 }, { 18, 9 } } );
        break;
    case Glyph::Crop:
        poly ( { { 6, 2 }, { 6, 18 }, { 22, 18 } } );
        poly ( { { 2, 6 }, { 18, 6 }, { 18, 22 } } );
        break;
    case Glyph::Copy:
        rect ( 8, 8, 13, 13 );
        poly ( { { 15, 5 }, { 15, 3 }, { 3, 3 }, { 3, 15 }, { 5, 15 } } );
        break;
    case Glyph::Paste:
        rect ( 5, 5, 14, 16 );
        rect ( 8.5, 2, 7, 5 );
        line ( 9, 12, 15, 12 );
        line ( 9, 16, 13, 16 );
        break;
    case Glyph::Print:
        rect ( 2.5, 8, 19, 9 );
        rect ( 6, 3, 12, 5 );
        rect ( 6, 14, 12, 7 );
        dot ( 18, 11, 0.8 );
        break;
    case Glyph::Trash:
    case Glyph::Remove:
        line ( 3, 6, 21, 6 );
        line ( 9, 3, 15, 3 );
        poly ( { { 5, 6 }, { 6.5, 21 }, { 17.5, 21 }, { 19, 6 } } );
        line ( 10, 10, 10, 17 );
        line ( 14, 10, 14, 17 );
        break;
    case Glyph::Settings:
        p.translate ( 12, 12 );
        circle ( 0, 0, 3 );
        for ( int i = 0; i < 8; ++i )
        {
            poly ( { { -3, -7.3 }, { -2, -7.8 }, { -1.4, -9.7 }, { 1.4, -9.7 }, { 2, -7.8 }, { 3, -7.3 } } );
            p.rotate ( 45 );
        }
        break;
    case Glyph::Clock:
        circle ( 12, 12, 9 );
        poly ( { { 12, 6.5 }, { 12, 12 }, { 15.5, 14 } } );
        break;
    case Glyph::Pin:
        poly (
            { { 14, 3 }, { 21, 10 }, { 18, 10 }, { 13, 15 }, { 13, 20 }, { 4, 11 }, { 9, 11 }, { 14, 6 }, { 14, 3 } }
        );
        line ( 8.5, 15.5, 3, 21 );
        break;
    case Glyph::Help:
        circle ( 12, 12, 9 );
        p.drawArc ( QRectF ( 9.2, 6.8, 5.6, 5.6 ), 180 * 16, -270 * 16 );
        line ( 12, 12.4, 12, 13.6 );
        dot ( 12, 16.8, 1 );
        break;
    case Glyph::Check:
        poly ( { { 4, 12 }, { 9, 17 }, { 20, 6 } } );
        break;
    case Glyph::Search:
        circle ( 10.5, 10.5, 7 );
        line ( 15.5, 15.5, 21, 21 );
        break;
    case Glyph::Keyboard:
        rect ( 1, 4, 22, 16 );
        line ( 7, 16, 17, 16 );
        for ( auto y : { 8, 12 } )
            for ( auto x : { 5, 8, 11, 14, 17, 20 } )
                dot ( x, y, .7 );
        break;
    case Glyph::Mouse:
        rect ( 5, 2, 14, 20, 7 );
        line ( 12, 2, 12, 9 );
        line ( 5, 9, 19, 9 );
        break;
    case Glyph::Globe:
        circle ( 12, 12, 10 );
        p.drawEllipse ( QRectF ( 7, 2, 10, 20 ) );
        line ( 3, 9, 21, 9 );
        line ( 3, 15, 21, 15 );
        break;
    case Glyph::Bookmark:
        poly ( { { 5, 22 }, { 5, 3 }, { 6, 2 }, { 18, 2 }, { 19, 3 }, { 19, 22 }, { 12, 17 }, { 5, 22 } } );
        break;
    case Glyph::Palette:
    {
        QPainterPath outline;
        outline.moveTo ( 12, 21 );
        outline.cubicTo ( -1, 21, -2, 2, 12, 2 );
        outline.cubicTo ( 23, 2, 25, 16, 15, 15 );
        outline.cubicTo ( 9, 14, 18, 21, 12, 21 );
        p.drawPath ( outline );
        dot ( 6.5, 11 );
        dot ( 9, 7 );
        dot ( 14, 6.5 );
        dot ( 17.5, 10 );
        break;
    }
    case Glyph::Text:
        poly ( { { 5, 2 }, { 15, 2 }, { 20, 7 }, { 20, 22 }, { 5, 22 }, { 5, 2 } } );
        line ( 15, 2, 15, 7 );
        line ( 15, 7, 20, 7 );
        for ( int y : { 10, 14, 18 } )
            line ( 8, y, 16, y );
        break;
    case Glyph::Rename:
        poly ( { { 11, 6 }, { 3, 6 }, { 3, 18 }, { 11, 18 } } );
        poly ( { { 18, 6 }, { 21, 6 }, { 21, 18 }, { 18, 18 } } );
        line ( 14, 3, 14, 21 );
        line ( 12, 3, 16, 3 );
        line ( 12, 21, 16, 21 );
        line ( 6, 12, 10, 12 );
        break;
    case Glyph::List:
        for ( auto y : { 6, 12, 18 } )
        {
            dot ( 3, y, 1 );
            line ( 7, y, 21, y );
        }
        break;
    case Glyph::Hdr:
        rect ( 3, 3, 18, 18 );
        line ( 8, 12, 16, 12 );
        break;
    }
    p.end ();
    img.setDevicePixelRatio ( 3 );
    return img;
}
} // namespace

QIcon icon ( Glyph glyph, QColor color )
{
    QIcon result;
    result.addPixmap ( symbol ( glyph, color ), QIcon::Normal, QIcon::Off );
    result.addPixmap ( symbol ( glyph, accent ), QIcon::Normal, QIcon::On );
    result.addPixmap ( symbol ( glyph, QColor ( "#66717a" ) ), QIcon::Disabled, QIcon::Off );
    return result;
}
QToolButton* tool ( Glyph glyph, const QString& name, const QString& tip, int side )
{
    auto b = new QToolButton;
    b->setObjectName ( name );
    b->setIcon ( icon ( glyph ) );
    b->setIconSize ( QSize ( 21, 21 ) );
    b->setFixedSize ( side, side );
    b->setToolTip ( tip );
    b->setAccessibleName ( tip );
    b->setCursor ( Qt::PointingHandCursor );
    b->setFocusPolicy ( Qt::StrongFocus );
    return b;
}
QLabel* label ( const QString& text, const QString& style )
{
    auto l = new QLabel ( text );
    l->setTextFormat ( Qt::PlainText );
    if ( !style.isEmpty () )
        l->setStyleSheet ( style );
    return l;
}
QWidget* divider ( bool horizontal )
{
    auto line = new QWidget;
    if ( horizontal )
        line->setFixedHeight ( 1 );
    else
        line->setFixedSize ( 1, 19 );
    line->setStyleSheet ( "background:#373b41" );
    return line;
}
void darkTitleBar ( QWidget* w )
{
#ifdef Q_OS_WIN
    if ( !w )
        return;
    const auto wid = w->internalWinId ();
    if ( !wid )
        return;
    BOOL           enabled  = TRUE;
    auto           hwnd     = reinterpret_cast<HWND> ( wid );
    int            rounding = w->windowType () == Qt::Popup ? 3 : 2;
    const COLORREF border   = 0x00413B37U; // #373b41
    const COLORREF caption  = 0x00212121U; // #212121
    const COLORREF text     = 0x00F5F3F1U; // #f1f3f5
    DwmSetWindowAttribute ( hwnd, 20, &enabled, sizeof ( enabled ) );
    DwmSetWindowAttribute ( hwnd, 33, &rounding, sizeof ( rounding ) );
    DwmSetWindowAttribute ( hwnd, 34, &border, sizeof ( border ) );
    DwmSetWindowAttribute ( hwnd, 35, &caption, sizeof ( caption ) );
    DwmSetWindowAttribute ( hwnd, 36, &text, sizeof ( text ) );
#else
    Q_UNUSED ( w )
#endif
}
Switch::Switch ( bool value, QWidget* owner )
    : QCheckBox ( owner )
    , position ( value ? 1. : 0. )
    , slide ( new QVariantAnimation ( this ) )
{
    setCursor ( Qt::PointingHandCursor );
    setFixedSize ( 36, 20 );
    setChecked ( value );
    slide->setDuration ( 115 );
    slide->setEasingCurve ( QEasingCurve::OutCubic );
    connect (
        slide,
        &QVariantAnimation::valueChanged,
        this,
        [ this ] ( const QVariant& v )
        {
            position = v.toReal ();
            update ();
        }
    );
    connect (
        this,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool checked )
        {
            slide->stop ();
            const auto target = checked ? 1. : 0.;
            if ( !isVisible () || !QApplication::isEffectEnabled ( Qt::UI_AnimateCombo ) )
            {
                position = target;
                update ();
                return;
            }
            slide->setStartValue ( position );
            slide->setEndValue ( target );
            slide->start ();
        }
    );
}
void Switch::checkStateSet ()
{
    QCheckBox::checkStateSet ();
    // A silent change (for example, an HDR monitor update) bypasses toggled().
    // Stop any previous transition before synchronizing the thumb.
    if ( signalsBlocked () )
    {
        slide->stop ();
        position = isChecked () ? 1. : 0.;
        update ();
    }
}
void Switch::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( Qt::NoPen );
    if ( !isEnabled () )
        p.setOpacity ( .5 );
    p.setBrush (
        isChecked () ? QColor ( underMouse () ? "#43aaff" : "#249afa" )
                     : QColor ( underMouse () ? "#636363" : "#515151" )
    );
    p.drawRoundedRect ( QRectF ( 0, 0, 36, 20 ), 10, 10 );
    p.setBrush ( Qt::white );
    p.drawEllipse ( QPointF ( 10 + 16 * position, 10 ), isDown () ? 8 : 7, 7 );
    if ( hasFocus () )
    {
        p.setBrush ( Qt::NoBrush );
        p.setPen ( Qt::white );
        p.drawRoundedRect ( QRectF ( .5, .5, 35, 19 ), 10, 10 );
    }
}
namespace
{
void paintArrow ( QPainter& p, QPointF center, bool up, bool enabled )
{
    p.save ();
    p.translate ( center );
    if ( up )
        p.rotate ( 180. );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen (
        QPen ( enabled ? QColor ( "#dcdee0" ) : QColor ( "#818181" ), 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin )
    );
    p.drawPolyline ( QPolygonF{ { -3, -1.3 }, { 0, 1.4 }, { 3, -1.3 } } );
    p.restore ();
}
} // namespace
Combo::Combo ( QWidget* parent )
    : QComboBox ( parent )
{
    setFocusPolicy ( Qt::StrongFocus );
}
void Combo::wheelEvent ( QWheelEvent* e )
{
    if ( hasFocus () )
        QComboBox::wheelEvent ( e );
    else
        e->ignore ();
}
void Combo::showPopup ()
{
    auto popup = view ()->window ();
    if ( popup->windowType () == Qt::Popup )
    {
        popup->setAttribute ( Qt::WA_TranslucentBackground );
        popup->setAutoFillBackground ( false );
        if ( auto frame = qobject_cast<QFrame*> ( popup ) )
            frame->setFrameShape ( QFrame::NoFrame );
    }
    QComboBox::showPopup ();
}
void Combo::paintEvent ( QPaintEvent* event )
{
    const bool compact = property ( "inlineChoice" ).toBool ();
    if ( !compact )
        QComboBox::paintEvent ( event );
    QPainter p ( this );
    if ( compact )
    {
        p.setRenderHint ( QPainter::Antialiasing );
        if ( underMouse () || hasFocus () )
        {
            p.setBrush ( QColor ( "#343434" ) );
            p.setPen ( hasFocus () ? QPen ( accent ) : QPen ( Qt::NoPen ) );
            p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 6, 6 );
        }
        auto area = rect ().adjusted ( 6, 0, -24, 0 );
        p.setPen ( isEnabled () ? light : muted );
        p.drawText (
            area,
            Qt::AlignVCenter | Qt::AlignRight,
            fontMetrics ().elidedText ( currentText (), Qt::ElideRight, area.width () )
        );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( 255, 255, 255, underMouse () ? 33 : 23 ) );
        p.drawRoundedRect ( QRectF ( width () - 18, height () * .5 - 8, 16, 16 ), 4, 4 );
    }
    paintArrow ( p, QPointF ( width () - ( compact ? 10 : 12 ), height () * .5 ), false, isEnabled () );
}
Stepper::Stepper ( QWidget* parent )
    : QSpinBox ( parent )
{
    setFocusPolicy ( Qt::StrongFocus );
}
void Stepper::wheelEvent ( QWheelEvent* e )
{
    if ( hasFocus () )
        QSpinBox::wheelEvent ( e );
    else
        e->ignore ();
}
void Stepper::paintEvent ( QPaintEvent* event )
{
    QSpinBox::paintEvent ( event );
    QPainter p ( this );
    paintArrow ( p, QPointF ( width () - 10, height () * .32 ), true, isEnabled () && value () < maximum () );
    paintArrow ( p, QPointF ( width () - 10, height () * .68 ), false, isEnabled () && value () > minimum () );
}
bool runInput ( QInputDialog& prompt, const QString& cancelText )
{
    // Setting both captions creates Qt's button box. Keep Qt's native order,
    // validation, focus handling and Enter/Escape semantics.
    prompt.setOkButtonText ( "确定" );
    prompt.setCancelButtonText ( cancelText );
    auto box    = prompt.findChild<QDialogButtonBox*> ();
    auto ok     = box ? box->button ( QDialogButtonBox::Ok ) : nullptr;
    auto cancel = box ? box->button ( QDialogButtonBox::Cancel ) : nullptr;
    if ( ok && cancel )
    {
        prompt.layout ()->setContentsMargins ( 18, 16, 18, 16 );
        prompt.layout ()->setSpacing ( 10 );
        const int fieldWidth = qBound ( 220, prompt.screen ()->availableGeometry ().width () - 60, 336 );
        if ( auto editor = prompt.findChild<QAbstractSpinBox*> () )
            editor->setMinimumWidth ( fieldWidth );
        else if ( auto text = prompt.findChild<QLineEdit*> () )
            text->setMinimumWidth ( fieldWidth );
        ok->setObjectName ( "inputConfirm" );
        prompt.setStyleSheet ( R"(
            QPushButton { min-height:20px; padding:5px 14px; }
            QPushButton#inputConfirm:enabled { background:#8bcbff; color:#10283b; border-color:#8bcbff; }
            QPushButton#inputConfirm:enabled:hover { background:#a0d5ff; }
            QPushButton#inputConfirm:enabled:pressed { background:#72b6ee; }
            QPushButton#inputConfirm:focus { border-color:#e2f2ff; }
            QInputDialog > QLineEdit { min-height:20px; }
            QDoubleSpinBox { background:#121518; border:1px solid #383f48; border-radius:6px; padding:5px 7px; min-height:20px; }
            QDoubleSpinBox:focus { border-color:#68b6f4; }
            QDoubleSpinBox::up-button, QDoubleSpinBox::down-button { width:17px; border:none; background:transparent; }
            QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover { background:#4b4b4b; }
            QSpinBox::up-arrow, QSpinBox::down-arrow { width:10px; height:8px; }
        )" );
        ok->setIcon ( icon ( Glyph::Check, QColor ( "#10283b" ) ) );
        cancel->setIcon ( icon ( Glyph::Close, QColor ( "#eef2f4" ) ) );
        for ( auto button : { ok, cancel } )
            button->setIconSize ( QSize ( 18, 18 ) );
        const int width = qMax ( 96, qMax ( ok->sizeHint ().width (), cancel->sizeHint ().width () ) );
        ok->setFixedWidth ( width );
        cancel->setFixedWidth ( width );
    }
    return prompt.exec () == QDialog::Accepted;
}
Secret passwordPrompt ( QWidget* parent, const QString& archive, bool retry )
{
    QInputDialog prompt ( parent );
    prompt.setObjectName ( "archivePassword" );
    prompt.setWindowTitle ( "打开加密压缩包" );
    const auto file = QFileInfo ( archive ).fileName ();
    prompt.setLabelText (
        ( retry ? QString ( "密码不正确或压缩包损坏，请重新输入。\n" ) : QString ( "请输入压缩包密码。\n" ) ) + file
        + "\n密码仅在本次打开期间使用。"
    );
    for ( auto label : prompt.findChildren<QLabel*> () )
        label->setTextFormat ( Qt::PlainText );
    prompt.setTextEchoMode ( QLineEdit::Password );
    prompt.setInputMethodHints ( Qt::ImhHiddenText | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText );
    if ( !runInput ( prompt, "跳过" ) )
        return {};
    auto value = prompt.textValue ();
    prompt.setTextValue ( {} );
    if ( value.isEmpty () || value.contains ( '\n' ) || value.contains ( '\r' ) || value.contains ( QChar ( 0 ) ) )
        return {};
    auto secret = std::make_shared<ArchivePassword> ( value );
    value.fill ( QChar ( 0 ) );
    return secret;
}
void styleApp ()
{
    auto language = new QTranslator ( qApp );
    for (
        const auto& path :
        { QCoreApplication::applicationDirPath () + "/translations",
            QLibraryInfo::path ( QLibraryInfo::TranslationsPath ) }
    )
    {
        if ( language->load ( "qtbase_zh_CN", path ) )
        {
            qApp->installTranslator ( language );
            break;
        }
    }
    qApp->setStyle ( new ViewStyle );
    qApp->installEventFilter ( new WindowFinish ( qApp ) );
    QPalette p;
    p.setColor ( QPalette::Window, QColor ( "#212121" ) );
    p.setColor ( QPalette::WindowText, light );
    p.setColor ( QPalette::Text, light );
    p.setColor ( QPalette::PlaceholderText, QColor ( "#9da6b0" ) );
    p.setColor ( QPalette::Base, QColor ( "#121417" ) );
    p.setColor ( QPalette::AlternateBase, QColor ( "#21252a" ) );
    p.setColor ( QPalette::ToolTipBase, QColor ( "#30343b" ) );
    p.setColor ( QPalette::ToolTipText, light );
    p.setColor ( QPalette::Button, QColor ( "#292e34" ) );
    p.setColor ( QPalette::ButtonText, light );
    p.setColor ( QPalette::Highlight, accent );
    p.setColor ( QPalette::HighlightedText, QColor ( "#092721" ) );
    p.setColor ( QPalette::Link, accent );
    for ( const auto role : { QPalette::Text, QPalette::WindowText, QPalette::ButtonText } )
        p.setColor ( QPalette::Disabled, role, QColor ( "#757f88" ) );
    qApp->setPalette ( p );
    auto font = qApp->font ();
#ifdef Q_OS_WIN
    font.setFamilies ( { "Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei" } );
#else
    font.setFamilies ( { "Noto Sans", "Noto Sans CJK SC", "DejaVu Sans" } );
#endif
    font.setPixelSize ( 14 );
    qApp->setFont ( font );
    qApp->setStyleSheet ( R"(
        QMainWindow, QDialog, QMessageBox { background: #212121; color: #eef2f4; }
        QLabel { background: transparent; }
        QMessageBox QLabel { color: #eef2f4; background: transparent; }
        QDialog QPushButton:default, QMessageBox QPushButton:default { background:#0074cc; color:#fff; border-color:#0074cc; font-weight:600; }
        QDialog QPushButton:default:hover, QMessageBox QPushButton:default:hover { background:#1589e2; }
        QToolTip { color:#f3f5f9; background:#30343b; border:1px solid #4b525a; padding:5px; }
        QToolButton { border:1px solid transparent; border-radius:7px; padding:0; background:transparent; }
        QToolButton:hover { background:#30353b; }
        QToolButton:pressed { background:#40474f; }
        QToolButton:checked { color:#b9dcff; background:#27445d; }
        QToolButton::menu-indicator { image:none; width:0; }
        QPushButton { border-radius:7px; color:#eef2f4; background:#2b3036; border:1px solid #3b424b; padding:7px 14px; min-height:18px; }
        QPushButton:hover { background:#363e46; border-color:#575f69; }
        QPushButton:pressed { background:#25292f; }
        QPushButton[primary="true"] { background:#0074cc; color:#fff; border-color:#0074cc; font-weight:600; }
        QPushButton[primary="true"]:hover { background:#1589e2; }
        QPushButton:disabled { background:#22282d; color:#88939f; border-color:#2a3037; }
        QToolButton:focus, QPushButton:focus, QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border:1px solid #68b6f4; }
        QMenu { background:#303030; color:#f5f5f5; border:1px solid #535353; border-radius:10px; padding:6px; font-size:13px; }
        QMenu::item { padding:7px 30px 7px 27px; border-radius:5px; }
        QMenu::item:selected { background:#464646; }
        QMenu::item:disabled { color:#858d97; }
        QMenu::separator { height:1px; background:#393f46; margin:5px 9px; }
        QLineEdit, QComboBox, QSpinBox, QListWidget, QTextBrowser, QPlainTextEdit {
            background:#121518; border:1px solid #383f48; border-radius:6px; padding:5px 7px; }
        QComboBox, QSpinBox { min-height:20px; }
        QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:center right; width:22px; border:0; background:transparent; }
        QComboBox::down-arrow, QSpinBox::up-arrow, QSpinBox::down-arrow { width:0; height:0; }
        QComboBox QAbstractItemView { background:#303030; border:1px solid #555; padding:5px; border-radius:8px; selection-background-color:#185986; selection-color:#fff; outline:none; }
        QComboBox QAbstractItemView::item { min-height:26px; padding:1px 6px; border-radius:5px; }
        QComboBox QAbstractItemView::item:selected { background:#28557b; color:#fff; }
        QSpinBox::up-button, QSpinBox::down-button { width:17px; border:none; background:transparent; }
        QSpinBox::up-button:hover, QSpinBox::down-button:hover { background:#4b4b4b; border-radius:4px; }
        QListWidget::item { padding:4px; border-radius:4px; }
        QListWidget::item:selected { color:#e4faf6; background:#28433f; }
        QSlider::groove:horizontal { background:#444b54; height:4px; border-radius:2px; }
        QSlider::sub-page:horizontal { background:#2599f4; border-radius:2px; }
        QSlider::handle:horizontal { background:#edf6ff; width:13px; margin:-5px 0; border-radius:6px; }
        QSlider::handle:horizontal:focus { background:white; }
        QScrollArea { border:0; background:transparent; }
        QScrollBar:vertical { width:10px; background:transparent; }
        QScrollBar::handle:vertical { background:#505760; border-radius:4px; min-height:22px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }
        QProgressBar { border:none; background:#343b43; text-align:center; border-radius:4px; }
        QProgressBar::chunk { background:#468e83; border-radius:4px; }
        QCheckBox { spacing:7px; }
        QCheckBox::indicator { width:16px; height:16px; }
    )" );
}
} // namespace view
