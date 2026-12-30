#include "design.h"

#include <cmath>
#include <QAbstractItemView>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QIconEngine>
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
const Colors darkColors{
    "#15171a", "#1c1f23", "#262a2f", "#353a41", "#404750", "#3e444c",
    "#eef2f4", "#b5bdc8", "#838d9c", "#81bfff", "#203f5f", true
};
const Colors lightColors{
    "#eff1f4", "#f6f7f9", "#ffffff", "#e9edf2", "#dbe2ea", "#d7dde5",
    "#1c232b", "#536071", "#788393", "#095fb6", "#dcecff", false
};
const Colors* activeColors = &darkColors;
int activeTheme = -1;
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
                opt->state & State_Enabled ? colors ().text : colors ().disabled,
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
            auto tint = ( opt->state & State_Enabled ) ? QColor ( "#066cc7" ) : colors ().disabled;
            p->setPen ( QPen ( checked ? tint : colors ().muted, 1.1 ) );
            p->setBrush ( checked ? tint : colors ().panel );
            if ( element == PE_IndicatorRadioButton )
            {
                if ( checked )
                {
                    if ( opt->state & State_Enabled )
                        tint = colors ().accent;
                    p->setBrush ( colors ().panel );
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
void symbol ( QPainter& p, Glyph glyph, QColor color )
{
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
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
        if ( color == colors ().accent )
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
        circle ( 12, 12, 6 );
        p.setBrush ( color );
        p.drawPie ( QRectF ( 6, 6, 12, 12 ), 90 * 16, 180 * 16 );
        for ( int i = 0; i < 8; ++i )
        {
            line ( 12, 1.5, 12, 3.2 );
            p.translate ( 12, 12 );
            p.rotate ( 45 );
            p.translate ( -12, -12 );
        }
        break;
    }
}

// Keep the same icon across screen and palette changes. Paint at the actual
// target size instead of resampling three raster copies per action.
class SymbolEngine final : public QIconEngine
{
    Glyph glyph;
    QColor ink;
public:
    SymbolEngine ( Glyph glyph, QColor ink ) : glyph ( glyph ), ink ( ink ) {}
    QIconEngine* clone () const override { return new SymbolEngine ( glyph, ink ); }
    void paint ( QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state ) override
    {
        const auto& c = colors ();
        const auto tint = mode == QIcon::Disabled ? c.disabled
                        : state == QIcon::On ? c.accent
                        : ink.isValid () ? ink : c.text;
        p->save ();
        auto side = qMin ( rect.width (), rect.height () );
        p->translate ( QRectF ( rect ).center () - QPointF ( side / 2., side / 2. ) );
        p->scale ( side / 24., side / 24. );
        symbol ( *p, glyph, tint );
        p->restore ();
    }
    QPixmap pixmap ( const QSize& size, QIcon::Mode mode, QIcon::State state ) override
    {
        return scaledPixmap ( size, mode, state, 1. );
    }
    QPixmap scaledPixmap ( const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale ) override
    {
        QPixmap px ( size * scale );
        px.setDevicePixelRatio ( scale );
        px.fill ( Qt::transparent );
        QPainter p ( &px );
        paint ( &p, QRect ( QPoint (), size ), mode, state );
        return px;
    }
};
} // namespace

const Colors& colors () { return *activeColors; }

QIcon icon ( Glyph glyph, QColor color )
{
    return QIcon ( new SymbolEngine ( glyph, color ) );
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
    line->setStyleSheet ( "background:palette(mid)" );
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
    const auto& c = colors ();
    BOOL enabled = c.dark;
    auto hwnd = reinterpret_cast<HWND> ( wid );
    int rounding = w->windowType () == Qt::Popup ? 3 : 2;
    auto rgb = [] ( QColor value ) { return RGB ( value.red (), value.green (), value.blue () ); };
    const COLORREF border = rgb ( c.outline ), caption = rgb ( c.window ), text = rgb ( c.text );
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
    p.setBrush ( isChecked () ? QColor ( underMouse () ? "#167ddd" : "#096ac6" )
                                : ( underMouse () ? colors ().muted : colors ().disabled ) );
    p.drawRoundedRect ( QRectF ( 0, 0, 36, 20 ), 10, 10 );
    p.setBrush ( Qt::white );
    p.drawEllipse ( QPointF ( 10 + 16 * position, 10 ), isDown () ? 8 : 7, 7 );
    if ( hasFocus () )
    {
        p.setBrush ( Qt::NoBrush );
        p.setPen ( QPen ( colors ().accent, 1.5 ) );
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
        QPen ( enabled ? colors ().text : colors ().disabled, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin )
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
            p.setBrush ( colors ().hover );
            p.setPen ( hasFocus () ? QPen ( colors ().accent ) : QPen ( Qt::NoPen ) );
            p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 6, 6 );
        }
        auto area = rect ().adjusted ( 6, 0, -24, 0 );
        p.setPen ( isEnabled () ? colors ().text : colors ().muted );
        p.drawText (
            area,
            Qt::AlignVCenter | Qt::AlignRight,
            fontMetrics ().elidedText ( currentText (), Qt::ElideRight, area.width () )
        );
        p.setPen ( Qt::NoPen );
        p.setBrush ( underMouse () ? colors ().pressed : colors ().hover );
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
            QDoubleSpinBox { background:palette(base); border:1px solid palette(mid); border-radius:6px; padding:5px 7px; min-height:20px; }
            QDoubleSpinBox:focus { border-color:#68b6f4; }
            QDoubleSpinBox::up-button, QDoubleSpinBox::down-button { width:17px; border:none; background:transparent; }
            QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover { background:palette(midlight); }
            QSpinBox::up-arrow, QSpinBox::down-arrow { width:10px; height:8px; }
        )" );
        ok->setIcon ( icon ( Glyph::Check, QColor ( "#10283b" ) ) );
        cancel->setIcon ( icon ( Glyph::Close, colors ().text ) );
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
    auto font = qApp->font ();
#ifdef Q_OS_WIN
    font.setFamilies ( { "Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei" } );
#else
    font.setFamilies ( { "Noto Sans", "Noto Sans CJK SC", "DejaVu Sans" } );
#endif
    font.setPixelSize ( 14 );
    qApp->setFont ( font );
    applyTheme ( 0 );
}

void applyTheme ( int preference )
{
    const auto* next = preference == 1 ? &lightColors : &darkColors;
    if ( activeTheme == preference )
        return;
    activeColors = next;
    activeTheme = preference;
    const auto& c = colors ();
    QPalette p;
    p.setColor ( QPalette::Window, c.window );
    p.setColor ( QPalette::Base, c.panel );
    p.setColor ( QPalette::AlternateBase, c.canvas );
    p.setColor ( QPalette::Button, c.panel );
    p.setColor ( QPalette::Light, c.selection );
    p.setColor ( QPalette::Midlight, c.hover );
    p.setColor ( QPalette::Mid, c.outline );
    p.setColor ( QPalette::Dark, c.pressed );
    p.setColor ( QPalette::Shadow, c.muted );
    p.setColor ( QPalette::PlaceholderText, c.muted );
    p.setColor ( QPalette::ToolTipBase, c.panel );
    p.setColor ( QPalette::ToolTipText, c.text );
    p.setColor ( QPalette::Highlight, QColor ( "#0967be" ) );
    p.setColor ( QPalette::HighlightedText, Qt::white );
    p.setColor ( QPalette::Link, c.accent );
    for ( auto role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText } )
    {
        p.setColor ( role, c.text );
        p.setColor ( QPalette::Disabled, role, c.disabled );
    }
    qApp->setPalette ( p );
    qApp->setStyleSheet ( R"(
        QMainWindow, QDialog, QMessageBox { background:palette(window); color:palette(text); }
        QLabel { background:transparent; }
        QMessageBox QLabel { color:palette(text); }
        QToolTip { color:palette(text); background:palette(base); border:1px solid palette(mid); padding:5px 8px; }
        QToolButton { border:1px solid transparent; border-radius:7px; padding:0; background:transparent; }
        QToolButton:hover { background:palette(midlight); }
        QToolButton:pressed { background:palette(dark); }
        QToolButton:checked { color:palette(link); background:palette(light); }
        QToolButton::menu-indicator { image:none; width:0; }
        QPushButton { border-radius:7px; background:palette(base); border:1px solid palette(mid); padding:7px 14px; min-height:18px; }
        QPushButton:hover { background:palette(midlight); }
        QPushButton:pressed { background:palette(dark); }
        QDialog QPushButton:default, QPushButton[primary="true"] { background:#0967be; color:#fff; border-color:#0967be; font-weight:600; }
        QDialog QPushButton:default:hover, QPushButton[primary="true"]:hover { background:#0758aa; border-color:#0758aa; }
        QDialog QPushButton:default:pressed, QPushButton[primary="true"]:pressed { background:#05498f; }
        QPushButton:disabled { background:palette(window); border-color:palette(mid); color:palette(shadow); }
        QMenu { background:palette(base); color:palette(text); border:1px solid palette(mid); border-radius:10px; padding:5px; font-size:13px; }
        QMenu::item { padding:7px 30px 7px 27px; border-radius:6px; }
        QMenu::item:selected { background:palette(light); color:palette(link); }
        QMenu::item:disabled { color:palette(shadow); }
        QMenu::separator { height:1px; background:palette(mid); margin:5px 9px; }
        QLineEdit, QComboBox, QSpinBox, QListWidget, QTextBrowser, QPlainTextEdit, QTableWidget {
            background:palette(base); border:1px solid palette(mid); border-radius:7px; padding:5px 7px; }
        QComboBox, QSpinBox { min-height:20px; }
        QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:center right; width:22px; border:0; background:transparent; }
        QComboBox::down-arrow, QSpinBox::up-arrow, QSpinBox::down-arrow { width:0; height:0; }
        QComboBox QAbstractItemView { background:palette(base); border:1px solid palette(mid); padding:5px; border-radius:8px; outline:none; }
        QComboBox QAbstractItemView::item { min-height:26px; padding:1px 6px; border-radius:5px; }
        QComboBox QAbstractItemView::item:selected, QListWidget::item:selected { background:palette(light); color:palette(link); }
        QSpinBox::up-button, QSpinBox::down-button { width:17px; border:none; background:transparent; }
        QSpinBox::up-button:hover, QSpinBox::down-button:hover { background:palette(midlight); border-radius:4px; }
        QListWidget::item { padding:4px; border-radius:5px; }
        QSlider::groove:horizontal { background:palette(mid); height:4px; border-radius:2px; }
        QSlider::sub-page:horizontal { background:palette(link); border-radius:2px; }
        QSlider::handle:horizontal { background:palette(link); border:2px solid palette(base); width:12px; margin:-6px 0; border-radius:8px; }
        QSlider::handle:horizontal:focus { border-color:palette(text); }
        QScrollArea { border:0; background:transparent; }
        QScrollBar:vertical { width:10px; background:transparent; }
        QScrollBar::handle:vertical { background:palette(mid); border-radius:4px; min-height:22px; margin:0 1px; }
        QScrollBar::handle:vertical:hover { background:palette(shadow); }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }
        QProgressBar { border:none; background:palette(midlight); text-align:center; border-radius:4px; }
        QProgressBar::chunk { background:#0967be; border-radius:4px; }
        QCheckBox { spacing:7px; }
        QCheckBox::indicator { width:16px; height:16px; }
        QToolButton:focus, QPushButton:focus, QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border:1px solid palette(link); }
    )" );
    for ( auto* window : qApp->topLevelWidgets () )
        if ( window->isVisible () )
            darkTitleBar ( window );
}
} // namespace view
