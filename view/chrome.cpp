#include "window.h"
#ifdef Q_OS_WIN
#include "monitor.h"
#endif
#include "design.h"
#include "filmstrip.h"
#include "panels.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionToolButton>
#include <QVariantAnimation>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QToolTip>
#include <QWindow>
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>
// clang-format on
#endif

namespace view
{
namespace
{
QString withShortcut ( const QString& label, const QAction* action )
{
    const auto key = action->shortcut ().toString ( QKeySequence::NativeText );
    return key.isEmpty () ? label : label + " (" + key + ")";
}
void shortcutHint ( QAbstractButton* button, QAction* action, const QString& label )
{
    auto refresh = [ button, action, label ]
    {
        const auto tip = withShortcut ( label, action );
        button->setToolTip ( tip );
        button->setAccessibleName ( tip );
    };
    QObject::connect ( action, &QAction::changed, button, refresh );
    refresh ();
}

// Some Qt versions treat a groove click as PageUp/PageDown even when the
// style requests absolute positioning. Keep handle drags native and map
// clicks on the track to the same range the handle can actually travel.
class PageSlider final : public QSlider
{
    bool seeking = false;
    bool seek ( QMouseEvent* event, bool first = false )
    {
        QStyleOptionSlider opt;
        initStyleOption ( &opt );
        const auto handle = style ()->subControlRect ( QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this );
        if ( first && handle.contains ( event->position ().toPoint () ) )
            return false;
        const auto track = style ()->subControlRect ( QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this );
        if ( first )
        {
            seeking = true;
            setSliderDown ( true );
        }
        const int x = event->position ().toPoint ().x () - track.left () - handle.width () / 2;
        setSliderPosition (
            QStyle::sliderValueFromPosition (
                minimum (),
                maximum (),
                x,
                track.width () - handle.width (),
                opt.upsideDown
            )
        );
        event->accept ();
        return true;
    }

public:
    PageSlider ()
        : QSlider ( Qt::Horizontal )
    {
    }
    void mousePressEvent ( QMouseEvent* event ) override
    {
        if ( event->button () != Qt::LeftButton || !seek ( event, true ) )
            QSlider::mousePressEvent ( event );
    }
    void mouseMoveEvent ( QMouseEvent* event ) override
    {
        if ( seeking )
            seek ( event );
        else
            QSlider::mouseMoveEvent ( event );
    }
    void mouseReleaseEvent ( QMouseEvent* event ) override
    {
        if ( !seeking || event->button () != Qt::LeftButton )
            return QSlider::mouseReleaseEvent ( event );
        seek ( event );
        seeking = false;
        setSliderDown ( false );
    }
};
class FileCaption final : public QLabel
{
public:
    FileCaption ()
    {
        setTextFormat ( Qt::PlainText );
        setStyleSheet ( "font-size:14px;font-weight:600;" );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        // The title shares its row with adaptive commands. Elide only after
        // the layout has assigned the final width, including on first show.
        QPainter p ( this );
        p.setPen ( colors ().text );
        p.drawText ( rect (), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics ().elidedText ( text (), Qt::ElideMiddle, width () ) );
    }
};

class BarButton final : public QToolButton
{
    QVariantAnimation blend;
    qreal amount = 0;

    void hover ( qreal target )
    {
        blend.stop ();
        if ( !isVisible () || !QApplication::isEffectEnabled ( Qt::UI_General )
             || window ()->property ( "reduceMotion" ).toBool () )
        {
            amount = target;
            update ();
            return;
        }
        blend.setStartValue ( amount );
        blend.setEndValue ( target );
        blend.setDuration ( target > amount ? 135 : 95 );
        blend.start ();
    }

public:
    BarButton ()
    {
        setCursor ( Qt::PointingHandCursor );
        setFocusPolicy ( Qt::NoFocus );
        blend.setEasingCurve ( QEasingCurve::OutCubic );
        connect ( &blend, &QVariantAnimation::valueChanged, this, [ this ] ( const QVariant& value )
        {
            amount = value.toReal ();
            update ();
        } );
    }
    void enterEvent ( QEnterEvent* event ) override
    {
        QToolButton::enterEvent ( event );
        hover ( 1. );
    }
    void leaveEvent ( QEvent* event ) override
    {
        QToolButton::leaveEvent ( event );
        hover ( 0. );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        QStyleOptionToolButton opt;
        initStyleOption ( &opt );
        const auto& c = colors ();
        QColor fill = isDown () ? c.pressed : isChecked () ? c.selection : c.hover;
        if ( !isDown () && !isChecked () )
            fill.setAlphaF ( isEnabled () ? amount : 0. );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( hasFocus () ? QPen ( c.accent, 1.5 ) : QPen ( Qt::NoPen ) );
        p.setBrush ( fill );
        p.drawRoundedRect ( QRectF ( rect () ).adjusted ( 1, 1, -1, -1 ), 8, 8 );
        opt.state &= ~(QStyle::State_Sunken | QStyle::State_MouseOver);
        opt.features &= ~QStyleOptionToolButton::HasMenu;
        style ()->drawControl ( QStyle::CE_ToolButtonLabel, &opt, &p, this );
    }
};

// The view stays useful when no file is open, including on short windows.
class EmptyArt final : public QWidget
{
public:
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        const auto& c = colors ();
        p.setRenderHint ( QPainter::Antialiasing );
        p.translate ( width () / 2., height () / 2. );
        const QRectF photo ( -39, -29, 78, 58 );
        p.save ();
        p.translate ( -5, -4 );
        p.rotate ( -12 );
        p.setPen ( QPen ( c.outline, 1.25 ) );
        p.setBrush ( c.panel );
        p.drawRoundedRect ( photo, 10, 10 );
        p.restore ();
        p.translate ( 4, 4 );
        p.rotate ( 6 );
        p.setPen ( QPen ( c.accent, 1.7 ) );
        p.setBrush ( c.selection );
        p.drawRoundedRect ( photo, 10, 10 );
        p.setBrush ( c.accent );
        p.setPen ( Qt::NoPen );
        p.drawEllipse ( QPointF ( -17, -11 ), 5.5, 5.5 );
        QPainterPath hills;
        hills.moveTo ( -30, 14 );
        hills.lineTo ( -16, 1 );
        hills.quadTo ( -13, -2, -10, 1 );
        hills.lineTo ( -5, 6 );
        hills.lineTo ( 10, -9 );
        hills.quadTo ( 13, -12, 16, -9 );
        hills.lineTo ( 30, 5 );
        hills.lineTo ( 30, 16 );
        hills.quadTo ( 30, 20, 26, 20 );
        hills.lineTo ( -26, 20 );
        hills.quadTo ( -30, 20, -30, 16 );
        hills.closeSubpath ();
        p.fillPath ( hills, c.accent );
    }
};

class CaptionGlyph final : public QToolButton
{
    int type;

public:
    CaptionGlyph ( int type, const QString& name, const QString& tip )
        : type ( type )
    {
        setObjectName ( name );
        setToolTip ( tip );
        setAccessibleName ( tip );
        setFixedSize ( 37, 42 );
        setFocusPolicy ( Qt::NoFocus );
        setCursor ( Qt::ArrowCursor );
        setAttribute ( Qt::WA_Hover );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        if ( underMouse () && isEnabled () )
        {
            p.setRenderHint ( QPainter::Antialiasing );
            p.setPen ( Qt::NoPen );
            p.setBrush (
                type == 3 ? QColor ( isDown () ? "#a21f15" : "#c42b1c" ) : ( isDown () ? colors ().pressed : colors ().hover )
            );
            p.drawRoundedRect ( rect ().adjusted ( 1, 2, -1, -2 ), 4, 4 );
            p.setRenderHint ( QPainter::Antialiasing, false );
        }
        p.translate ( width () / 2, height () / 2 );
        p.setPen ( QPen ( type == 3 && underMouse () ? QColor ( Qt::white ) : colors ().text, 1 ) );
        if ( type == 0 )
        {
            p.drawLine ( -6, 6, 6, -6 );
            p.drawLine ( -6, 6, -1, 6 );
            p.drawLine ( -6, 6, -6, 1 );
            p.drawLine ( 6, -6, 1, -6 );
            p.drawLine ( 6, -6, 6, -1 );
        }
        else if ( type == 1 )
            p.drawLine ( -6, 0, 6, 0 );
        else if ( type == 2 )
        {
            if ( window ()->isMaximized () )
            {
                p.drawRect ( -6, -3, 9, 9 );
                p.drawLine ( -3, -4, -3, -6 );
                p.drawLine ( -3, -6, 6, -6 );
                p.drawLine ( 6, -6, 6, 3 );
                p.drawLine ( 6, 3, 4, 3 );
            }
            else
                p.drawRect ( -5, -5, 10, 10 );
        }
        else
        {
            p.drawLine ( -6, -6, 6, 6 );
            p.drawLine ( -6, 6, 6, -6 );
        }
    }
};
void fade ( QWidget* widget, bool shown, bool animate )
{
    widget->setAttribute ( Qt::WA_TransparentForMouseEvents, !shown );
    auto fx = static_cast<QGraphicsOpacityEffect*> ( widget->graphicsEffect () );
    if ( !fx )
    {
        fx = new QGraphicsOpacityEffect ( widget );
        fx->setOpacity ( widget->isVisible () ? 1. : 0. );
        widget->setGraphicsEffect ( fx );
    }
    auto animation = fx->findChild<QPropertyAnimation*> ();
    if ( !animation )
    {
        animation = new QPropertyAnimation ( fx, "opacity", fx );
        animation->setEasingCurve ( QEasingCurve::OutCubic );
        QObject::connect (
            animation,
            &QPropertyAnimation::finished,
            widget,
            [ = ]
            {
                if ( fx->opacity () == 0. )
                    widget->hide ();
            }
        );
    }
    animation->stop ();
    if ( !animate || !widget->window ()->isVisible () || !QApplication::isEffectEnabled ( Qt::UI_General ) )
    {
        fx->setOpacity ( shown ? 1. : 0. );
        widget->setVisible ( shown );
        return;
    }
    if ( shown )
        widget->show ();
    animation->setDuration ( shown ? 145 : 110 );
    animation->setStartValue ( fx->opacity () );
    animation->setEndValue ( shown ? 1. : 0. );
    animation->start ();
}
} // namespace
void Window::prepareChrome ()
{
    startPanel = new QWidget ( sheet );
    startPanel->setObjectName ( "startPanel" );
    auto intro = new QVBoxLayout ( startPanel );
    intro->setContentsMargins ( 0, 0, 0, 0 );
    intro->setSpacing ( 6 );
    intro->setAlignment ( Qt::AlignCenter );
    auto art = new EmptyArt;
    art->setFixedSize ( 114, 94 );
    art->setObjectName ( "emptyArt" );
    intro->addWidget ( art, 0, Qt::AlignHCenter );
    auto heading = label ( "将图片拖到这里", "font-size:21px;font-weight:600;" );
    heading->setObjectName ( "emptyHeading" );
    intro->addWidget ( heading, 0, Qt::AlignHCenter );
    intro->addWidget ( label ( "也支持文件夹和压缩包", "font-size:14px;color:palette(shadow);" ),
                      0, Qt::AlignHCenter );
    auto openRow = new QHBoxLayout;
    openRow->setContentsMargins ( 0, 13, 0, 0 );
    openRow->setSpacing ( 10 );
    auto startButton = [ & ] ( QString id, QString text, Glyph glyph, bool primary )
    {
        auto b = new QPushButton ( icon ( glyph, primary ? QColor ( Qt::white ) : QColor{} ), text );
        b->setObjectName ( "start_" + id );
        b->setProperty ( "primary", primary );
        b->setMinimumSize ( 124, 39 );
        b->setIconSize ( QSize ( 18, 18 ) );
        b->setCursor ( Qt::PointingHandCursor );
        auto action = actions[ id ];
        shortcutHint ( b, action, text );
        connect ( b, &QPushButton::clicked, action, &QAction::trigger );
        openRow->addWidget ( b );
    };
    startButton ( "open", "打开图片", Glyph::View, true );
    startButton ( "folder", "打开文件夹", Glyph::Folder, false );
    intro->addLayout ( openRow );

    top = new QWidget ( sheet );
    top->setObjectName ( "titleMenu" );
    top->setFixedHeight ( 46 );
    auto header = new QVBoxLayout ( top );
    header->setContentsMargins ( 0, 0, 0, 0 );
    header->setSpacing ( 0 );
    caption = new QWidget;
    caption->setObjectName ( "caption" );
    caption->setFixedHeight ( top->height () );
    caption->setStyleSheet ( "#caption{background:palette(base);border-bottom:1px solid palette(mid);}" );
    auto line = new QHBoxLayout ( caption );
    line->setContentsMargins ( 11, 0, 3, 0 );
    line->setSpacing ( 0 );
    auto mark = label ( "" );
    mark->setFixedSize ( 22, 24 );
    mark->setPixmap ( qApp->windowIcon ().pixmap ( QSize ( 20, 20 ), devicePixelRatioF () ) );
    mark->setAttribute ( Qt::WA_TransparentForMouseEvents );
    line->addWidget ( mark );
    line->addSpacing ( 6 );
    fileTitle = new FileCaption;
    fileTitle->setAttribute ( Qt::WA_TransparentForMouseEvents );
    fileTitle->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
    fileTitle->setMinimumWidth ( 48 );
    line->addWidget ( fileTitle, 1 );
    sizeText = label ( "", "font-size:12px;color:palette(shadow);padding:0 12px 0 6px;" );
    sizeText->setObjectName ( "imageDimensions" );
    sizeText->setAttribute ( Qt::WA_TransparentForMouseEvents );
    line->addWidget ( sizeText );
    full = new CaptionGlyph ( 0, "fullscreen", "全屏" );
    shortcutHint ( full, actions[ "window" ], "全屏" );
    auto mini      = new CaptionGlyph ( 1, "minimize", "最小化" );
    maximizeButton = new CaptionGlyph ( 2, "maximize", "最大化" );
    auto quit      = new CaptionGlyph ( 3, "exit", "关闭" );
    line->addWidget ( full );
    line->addWidget ( mini );
    line->addWidget ( maximizeButton );
    line->addWidget ( quit );
    connect ( full, &QToolButton::clicked, this, &Window::fullscreen );
    connect ( mini, &QToolButton::clicked, this, &Window::showMinimized );
    connect (
        maximizeButton,
        &QToolButton::clicked,
        this,
        [ this ]
        {
            if ( isFullScreen () )
                fullscreen ();
            else
                isMaximized () ? showNormal () : showMaximized ();
        }
    );
    connect ( quit, &QToolButton::clicked, this, &Window::close );
    header->addWidget ( caption );
    commands = new QWidget;
    commands->setObjectName ( "commands" );
    commands->setFixedHeight ( 38 );
    commands->setSizePolicy ( QSizePolicy::Fixed, QSizePolicy::Fixed );
    commands->setStyleSheet ( R"(
        QToolButton { font-size:13px; color:palette(text); border:0; }
    )" );
    auto buttons = new QHBoxLayout ( commands );
    buttons->setContentsMargins ( 4, 0, 6, 0 );
    buttons->setSpacing ( 0 );
    auto barButton = [ & ] ( QString id, QString text, int w, QMenu* menu = nullptr )
    {
        auto b = new BarButton;
        b->setObjectName ( id );
        b->setFixedSize ( w, 34 );
        b->setText ( text );
        b->setAccessibleName ( text );
        b->setCursor ( Qt::PointingHandCursor );
        b->setFocusPolicy ( Qt::NoFocus );
        if ( menu )
        {
            menu->setProperty ( "trigger", id );
            b->setMenu ( menu );
            b->setPopupMode ( QToolButton::InstantPopup );
        }
        buttons->addWidget ( b );
        return b;
    };
    shortcutHint ( barButton ( "fileButton", "文件", 46, fileMenu ), actions[ "filePopup" ], "文件" );
    auto exifButton = barButton ( "exifButton", "EXIF", 60 );
    exifButton->setToolButtonStyle ( Qt::ToolButtonTextBesideIcon );
    exifButton->setIcon ( icon ( Glyph::Info ) );
    exifButton->setIconSize ( QSize ( 15, 15 ) );
    shortcutHint ( exifButton, actions[ "exif" ], "显示或隐藏图片 / EXIF 信息" );
    connect ( exifButton, &QToolButton::clicked, this, &Window::toggleInfo );
    shortcutHint ( barButton ( "bookmarkButton", "书签", 48, bookmarkMenu ), actions[ "bookmarkPopup" ], "书签" );
    shortcutHint ( barButton ( "groupButton", "分组", 44, groupMenu ), actions[ "groupPopup" ], "分组" );
    shortcutHint ( barButton ( "zoomButton", "缩放", 46, zoomMenu ), actions[ "zoomPopup" ], "缩放" );
    auto hdr = barButton ( "hdrButton", "HDR", 59 );
    hdr->setIconSize ( QSize ( 18, 18 ) );
    hdr->setIcon ( icon ( Glyph::Hdr ) );
    hdr->setToolButtonStyle ( Qt::ToolButtonTextBesideIcon );
    shortcutHint ( hdr, actions[ "hdr" ], "HDR" );
    connect ( hdr, &QToolButton::clicked, this, &Window::hdrInfo );
    auto imageButton = barButton ( "pictureButton", "图像", 73 );
    connect ( imageButton, &QToolButton::clicked, this, &Window::displayPopup );
    imageButton->setIconSize ( QSize ( 28, 18 ) );
    imageButton->setToolButtonStyle ( Qt::ToolButtonTextBesideIcon );
    shortcutHint ( imageButton, actions[ "imagePopup" ], "图像" );
    shortcutHint ( barButton ( "slideButton", "幻灯片", 61, slideMenu ), actions[ "slidePopup" ], "幻灯片放映" );
    shortcutHint ( barButton ( "copyButton", "复制到", 61, copyMenu ), actions[ "libraryPopup" ], "复制到" );
    pinTop = barButton ( "pinTopButton", "", 31 );
    shortcutHint ( pinTop, actions[ "pinTop" ], "锁定菜单栏" );
    pinTop->setIcon ( icon ( Glyph::Pin ) );
    pinTop->setIconSize ( QSize ( 14, 14 ) );
    pinTop->setCheckable ( true );
    connect ( pinTop, &QToolButton::clicked, actions[ "pinTop" ], &QAction::trigger );
    auto moreMenu = new QMenu ( this );
    moreMenu->setObjectName ( "moreMenu" );
    auto more = barButton ( "moreButton", "", 34, moreMenu );
    more->setAccessibleName ( "更多操作" );
    more->setToolTip ( "更多操作" );
    more->setIcon ( icon ( Glyph::Dots ) );
    more->setIconSize ( QSize ( 20, 20 ) );
    connect ( moreMenu, &QMenu::aboutToShow, this, [ this, moreMenu ]
    {
        moreMenu->clear ();
        refreshActions ();
        auto hidden = [ this ] ( const char* name )
        {
            return commands->findChild<QToolButton*> ( name )->isHidden ();
        };
        if ( hidden ( "exifButton" ) )
            moreMenu->addAction ( actions[ "exif" ] );
        if ( hidden ( "pictureButton" ) )
            moreMenu->addAction ( actions[ "imagePopup" ] );
        if ( hidden ( "hdrButton" ) )
            moreMenu->addAction ( actions[ "hdr" ] );
        for ( auto menu : { zoomMenu, bookmarkMenu, groupMenu, slideMenu, copyMenu } )
        {
            if ( auto button = commands->findChild<QToolButton*> ( menu->property ( "trigger" ).toString () );
                 button && button->isHidden () )
            {
                // Context menu preferences apply only to the context menu.
                menu->menuAction ()->setVisible ( true );
                moreMenu->addMenu ( menu );
            }
        }
        moreMenu->addSeparator ();
        moreMenu->addAction ( actions[ "convert" ] );
        moreMenu->addAction ( actions[ "adjust" ] );
        moreMenu->addAction ( actions[ "strip" ] );
        if ( pinTop->isHidden () )
            moreMenu->addAction ( actions[ "pinTop" ] );
        moreMenu->addMenu ( helpMenu );
    } );
    auto settingsButton = barButton ( "preferencesButton", "", 34 );
    shortcutHint ( settingsButton, actions[ "settings" ], "设置" );
    settingsButton->setIcon ( icon ( Glyph::Settings ) );
    settingsButton->setIconSize ( QSize ( 19, 19 ) );
    connect ( settingsButton, &QToolButton::clicked, actions[ "settings" ], &QAction::trigger );
    line->insertWidget ( line->indexOf ( full ), commands );
    line->insertWidget ( line->indexOf ( full ), divider () );
    auto closeHint = [ this ]
    {
        chromeTimer.start ( 480 );
        canvas->setFocus ();
    };
    for ( auto m : { fileMenu, slideMenu, copyMenu, pictureMenu, zoomMenu, groupMenu, bookmarkMenu, contextMenu, moreMenu } )
        connect ( m, &QMenu::aboutToHide, &chromeTimer, closeHint );

    bottom = new QWidget ( sheet );
    bottom->setObjectName ( "bottomControls" );
    bottom->setFixedHeight ( 52 );
    bottom->setStyleSheet ( R"(
        QWidget#bottomControls { background:palette(base); border:1px solid palette(mid); border-radius:14px; }
        QSlider { background:transparent; border:none; }
        QToolButton, QPushButton { border:1px solid transparent; border-radius:8px; background:transparent;
            color:palette(text); font-size:13px; padding:0; }
        QPushButton:hover { background:palette(midlight); }
        QPushButton:pressed { background:palette(dark); }
        QPushButton:focus { border-color:palette(link); }
        QSlider::handle:horizontal { background:palette(link); width:12px; border:0; margin:-5px 0; border-radius:6px; }
        QSlider::groove:horizontal {background:palette(mid);height:3px;}
        QSlider::sub-page:horizontal {background:palette(link);height:3px;}
    )" );
    auto controls = new QHBoxLayout ( bottom );
    controls->setContentsMargins ( 9, 5, 9, 5 );
    controls->setSpacing ( 2 );
    auto controlButton = [] ( Glyph glyph, const QString& name )
    {
        auto b = new BarButton;
        b->setIcon ( icon ( glyph ) );
        b->setIconSize ( QSize ( 20, 20 ) );
        b->setFixedSize ( 35, 36 );
        b->setObjectName ( name );
        return b;
    };
    auto cmd = [ & ] ( Glyph glyph, QString name, QString tip, const QString& action )
    {
        auto b = controlButton ( glyph, name );
        b->setFocusPolicy ( Qt::NoFocus );
        shortcutHint ( b, actions[ action ], tip );
        auto command = actions[ action ];
        b->setEnabled ( command->isEnabled () );
        connect ( command, &QAction::enabledChanged, b, &QToolButton::setEnabled );
        connect ( b, &QToolButton::clicked, command, &QAction::trigger );
        controls->addWidget ( b );
        return b;
    };
    cmd ( Glyph::Open, "openButton", "打开", "open" );
    cmd ( Glyph::Grid, "selectButton", "选择图片", "select" );
    indexControl = new QPushButton;
    indexControl->setFixedSize ( 71, 28 );
    indexControl->setCursor ( Qt::PointingHandCursor );
    indexControl->setObjectName ( "counter" );
    shortcutHint ( indexControl, actions[ "select" ], "选择图片" );
    connect ( indexControl, &QPushButton::clicked, this, &Window::selectPage );
    controls->addWidget ( indexControl );
    pageSlider = new PageSlider;
    pageSlider->setObjectName ( "pageSlider" );
    pageSlider->setAccessibleName ( "图片位置" );
    pageSlider->setMinimumWidth ( 20 );
    pageSlider->setFocusPolicy ( Qt::NoFocus );
    // Do not cancel and restart full-resolution decodes for each pixel of a drag.
    pageSlider->setTracking ( false );
    controls->addWidget ( pageSlider, 1 );
    connect (
        pageSlider,
        &QSlider::sliderMoved,
        this,
        [ this ] ( int n )
        {
            if ( n < 0 || n >= entries.size () )
                return;
            indexControl->setText ( QString ( "%1 / %2" ).arg ( n + 1 ).arg ( entries.size () ) );
            if ( prefs.hints )
            {
                const auto name = pageSlider->fontMetrics ().elidedText ( entries[ n ].label (), Qt::ElideMiddle, 350 );
                const auto x =
                    QStyle::sliderPositionFromValue ( 0, pageSlider->maximum (), n, pageSlider->width () - 12 ) + 6;
                QToolTip::showText (
                    pageSlider->mapToGlobal ( QPoint ( x, -42 ) ),
                    "<span>" + name.toHtmlEscaped () + "</span>",
                    pageSlider
                );
            }
        }
    );
    connect (
        pageSlider,
        &QSlider::sliderReleased,
        this,
        [ this ]
        {
            QToolTip::hideText ();
            updateTitle ();
        }
    );
    connect (
        pageSlider,
        &QSlider::valueChanged,
        this,
        [ this ] ( int n )
        {
            if ( n != current && !entries.isEmpty () )
                navigate ( n );
        }
    );
    auto pagesEnd = divider ();
    pagesEnd->setObjectName ( "pagesEnd" );
    controls->addWidget ( pagesEnd );
    turnLeft  = controlButton ( Glyph::Back, "previousButton" );
    turnRight = controlButton ( Glyph::Forward, "nextButton" );
    for ( auto b : { turnLeft, turnRight } )
    {
        int        delta   = b == turnLeft ? -1 : 1;
        const auto page    = actions[ delta < 0 ? "previous" : "next" ];
        const auto jump    = actions[ delta < 0 ? "previous10" : "next10" ];
        auto       refresh = [ b, page, jump ]
        {
            const QString tip =
                withShortcut ( page->text (), page ) + "\n" + withShortcut ( "右键" + jump->text (), jump );
            b->setToolTip ( tip );
            b->setAccessibleName ( tip );
        };
        connect ( page, &QAction::changed, b, refresh );
        connect ( jump, &QAction::changed, b, refresh );
        refresh ();
        b->setFocusPolicy ( Qt::NoFocus );
        b->setContextMenuPolicy ( Qt::CustomContextMenu );
        controls->addWidget ( b );
        connect (
            b,
            &QToolButton::clicked,
            this,
            [ this, delta ]
            {
                turn ( delta );
            }
        );
        connect (
            b,
            &QToolButton::customContextMenuRequested,
            this,
            [ this, delta ]
            {
                turn ( delta * 10 );
            }
        );
    }
    controls->addWidget ( divider () );
    cmd ( Glyph::Minus, "zoomOutButton", "缩小", "zoomOut" );
    zoomControl = new QPushButton;
    zoomControl->setObjectName ( "zoomPercent" );
    zoomControl->setFixedSize ( 61, 28 );
    zoomControl->setCursor ( Qt::PointingHandCursor );
    shortcutHint ( zoomControl, actions[ "zoomDialog" ], "缩放比例" );
    connect ( zoomControl, &QPushButton::clicked, this, &Window::showZoom );
    controls->addWidget ( zoomControl );
    cmd ( Glyph::Plus, "zoomInButton", "放大", "zoomIn" );
    cmd ( Glyph::Fit, "fitButton", "适合窗口", "mode0" );
    cmd ( Glyph::RotateL, "rotateLeftButton", "逆时针旋转", "rotateL" );
    cmd ( Glyph::Rotate, "rotateRightButton", "顺时针旋转", "rotateR" );
    cmd ( Glyph::Crop, "cropButton", "裁剪", "crop" );
    cmd ( Glyph::Info, "infoButton", "图片 / EXIF 信息", "exif" );
    shortcutHint ( exif->findChild<QToolButton*> ( "exifClose" ), actions[ "exif" ], "关闭" );
    shortcutHint ( exif->findChild<QToolButton*> ( "exifCopy" ), actions[ "copyInfo" ], "复制图片 / EXIF 信息" );
    shortcutHint ( exif->findChild<QPushButton*> ( "exifPrompts" ), actions[ "prompts" ], "查看生成提示词" );
    pinBottom = cmd ( Glyph::Pin, "lockControls", "锁定控制栏", "pinBottom" );
    pinBottom->setIconSize ( QSize ( 15, 15 ) );
    pinBottom->setCheckable ( true );
    tinyTitle = label ( "", "background:rgba(20,23,28,207);color:white;font-size:13px;padding:5px 10px;border-radius:7px;" );
    tinyTitle->setParent ( sheet );
    tinyTitle->hide ();
    tinyTitle->setAttribute ( Qt::WA_TransparentForMouseEvents );
    animBar = new QWidget ( sheet );
    animBar->setObjectName ( "animationControls" );
    animBar->setStyleSheet ( "QWidget#animationControls{background:palette(base);border:1px solid palette(mid);border-radius:10px;}" );
    auto frames = new QHBoxLayout ( animBar );
    frames->setContentsMargins ( 5, 3, 9, 3 );
    frames->setSpacing ( 3 );
    playFrame     = tool ( Glyph::Pause, "playFrame", "播放 / 暂停动画", 29 );
    auto previous = tool ( Glyph::PreviousFrame, "previousFrame", "上一帧 / 上一页", 29 );
    auto next     = tool ( Glyph::NextFrame, "nextFrame", "下一帧 / 下一页", 29 );
    shortcutHint ( previous, actions[ "framePrev" ], "上一帧 / 上一页" );
    shortcutHint ( next, actions[ "frameNext" ], "下一帧 / 下一页" );
    connect ( actions[ "framePlay" ], &QAction::changed, this, &Window::updateMovieState );
    frames->addWidget ( previous );
    frames->addWidget ( playFrame );
    frames->addWidget ( next );
    connect ( previous, &QToolButton::clicked, actions[ "framePrev" ], &QAction::trigger );
    connect ( next, &QToolButton::clicked, actions[ "frameNext" ], &QAction::trigger );
    connect ( playFrame, &QToolButton::clicked, this, &Window::toggleMovie );
    frameSlider = new QSlider ( Qt::Horizontal );
    frameSlider->setAccessibleName ( "动画帧" );
    connect ( frameSlider, &QSlider::valueChanged, this, &Window::seekFrame );
    frames->addWidget ( frameSlider, 1 );
    frameText = label ( "1 / 1", "font-size:12px;color:palette(shadow)" );
    frameText->setMinimumWidth ( 53 );
    frameText->setAlignment ( Qt::AlignCenter );
    frames->addWidget ( frameText );
    animBar->hide ();
    bottom->hide ();
    sheet->setMouseTracking ( true );
    top->setMouseTracking ( true );
    caption->setMouseTracking ( true );
    commands->setMouseTracking ( true );
    for ( auto w : sheet->findChildren<QWidget*> () )
        w->setMouseTracking ( true );
}
void Window::updateTitle ()
{
    if ( !fileTitle || !zoomControl )
        return;
    const auto prefix =
        current >= 0 && !entries[ current ].clipboard ()
            ? ( entries[ current ].inArchive () ? QFileInfo ( entries[ current ].path ).fileName ()
                                                : QFileInfo ( entries[ current ].path ).dir ().dirName () )
                  + " > "
            : QString{};
    // The native window manager receives Qt's application-name suffix automatically.
    const auto title =
        current < 0
            ? QString ( "AstraView" )
            : QString ( "%1%2 [%3/%4]" ).arg ( prefix, fileLabel () ).arg ( current + 1 ).arg ( entries.size () );
    setWindowTitle ( title );
    const auto text = current < 0 ? title : title + " - AstraView";
    const auto titleName = current < 0 ? QString ( "AstraView" ) : fileLabel ();
    fileTitle->setText ( titleName );
    sizeText->setVisible ( loaded () && width () >= 760 );
    if ( loaded () )
        sizeText->setText ( QString ( "%1 × %2" ).arg ( photo.image.width () ).arg ( photo.image.height () ) );
    fileTitle->setToolTip ( current >= 0 ? entries[ current ].location () : text );
    tinyTitle->setText ( tinyTitle->fontMetrics ().elidedText ( text, Qt::ElideMiddle, width () - 32 ) );
    tinyTitle->adjustSize ();
    if ( !pageSlider->isSliderDown () )
        indexControl->setText (
            current < 0 ? "0 / 0" : QString ( "%1 / %2" ).arg ( current + 1 ).arg ( entries.size () )
        );
    zoomControl->setText (
        current < 0 ? "100%" : QString::number ( canvas->zoom () * 100, 'f', canvas->zoom () < .1 ? 1 : 0 ) + "%"
    );
}
void Window::refreshBars ()
{
    if ( !top )
        return;
    updateTitle ();
    refreshActions ();
    auto imageButton = commands->findChild<QToolButton*> ( "pictureButton" );
    if ( imageButton->property ( "viewMode" ) != int ( prefs.mode ) )
    {
        imageButton->setProperty ( "viewMode", int ( prefs.mode ) );
        imageButton->setIcon ( modeIcon ( prefs.mode, false ) );
        auto active = actions.value ( "mode" + QString::number ( int ( prefs.mode ) ) );
        imageButton->setAccessibleDescription ( active ? active->text () : QString () );
    }
    setProperty ( "reduceMotion", !prefs.canvas.animation );
    pinTop->setChecked ( prefs.lockTop );
    pinBottom->setChecked ( prefs.lockBottom );
    turnLeft->setEnabled ( entries.size () > 1 );
    turnRight->setEnabled ( entries.size () > 1 );
    QSignalBlocker block ( pageSlider );
    pageSlider->setRange ( 0, qMax ( 0, int ( entries.size () - 1 ) ) );
    pageSlider->setValue ( qMax ( 0, current ) );
    pageSlider->setEnabled ( entries.size () > 1 );
    const auto count  = QString::number ( entries.size () );
    const auto target = indexControl->fontMetrics ().horizontalAdvance ( count + " / " + count ) + 12;
    indexControl->setFixedWidth ( qBound ( 71, target, width () >= 640 ? 120 : 82 ) );
    zoomControl->setEnabled ( loaded () );
    const QString maximizeLabel = isMaximized () || isFullScreen () ? "还原" : "最大化";
    maximizeButton->setToolTip ( withShortcut ( maximizeLabel, actions[ "maximize" ] ) );
    maximizeButton->setAccessibleName ( maximizeButton->toolTip () );
}
void Window::applyBorder ()
{
#ifdef Q_OS_WIN
    if ( internalWinId () && qApp->platformName () == "windows" )
    {
        // Windows 11 DWMWA_BORDER_COLOR, DEFAULT / NONE. Do not recreate
        // the native window: the title and controls are independent overlays.
        const COLORREF color = prefs.showBorder ? 0xffffffffu : 0xfffffffeu;
        DwmSetWindowAttribute ( reinterpret_cast<HWND> ( internalWinId () ), 34, &color, sizeof ( color ) );
    }
#endif
    rearrange ();
}
void Window::rearrange ()
{
    if ( !canvas || !top || !sheet )
        return;
    const int w = sheet->width (), h = sheet->height ();
    if ( w < 2 || h < 2 )
        return;
    const int  topInset    = prefs.lockTop && !isFullScreen () ? top->height () : 0;
    const int  bottomInset = prefs.lockBottom && !isFullScreen () ? bottom->height () : 0;
    const bool hasFile     = current >= 0;
    const int  stripH      = hasFile && prefs.strip && !isFullScreen () ? strip->height () : 0;
    const int  aside       = panel->isHidden () || w < 535 ? 0 : panel->width ();
    const int  edge        = prefs.showBorder ? 1 : 0;
    canvas->setGeometry (
        edge,
        topInset + edge,
        qMax ( 1, w - aside - 2 * edge ),
        qMax ( 1, h - topInset - bottomInset - stripH - 2 * edge )
    );
    strip->setVisible ( stripH > 0 );
    if ( stripH )
        strip->setGeometry ( 0, h - stripH, w - aside, stripH );
    const int panelTop = topVisible ? top->height () : topInset;
    const int usable = w - aside;
    // Keep the inspector's header and close control reachable while either
    // floating bar is visible. Narrow windows use the full-width bottom bar.
    const int railWidth = usable >= 390 ? usable : w;
    const int panelBottom = !panel->isHidden () && railWidth == w && bottomVisible ? bottom->height () + 12 : bottomInset;
    panel->setGeometry ( w - panel->width (), panelTop, panel->width (), h - panelBottom - panelTop );
    if ( !hasFile )
    {
        const int room = h - top->height () - bottom->height ();
        startPanel->findChild<QWidget*> ( "emptyArt" )->setVisible ( room >= 215 );
        startPanel->findChild<QLabel*> ( "emptyHeading" )->setVisible ( room >= 115 );
        const int height = startPanel->sizeHint ().height ();
        startPanel->setGeometry ( 0, qMax ( top->height (), ( h - height ) / 2 - h / 30 ), w, height );
    }
    startPanel->setVisible ( !hasFile && !busy );
    top->setGeometry ( 0, 0, w, top->height () );
    const int gap = bottomInset ? 0 : 12;
    const int rail = qMin ( entries.size () > 1 ? 710 : 622, railWidth - 20 );
    bottom->setGeometry ( ( railWidth - rail ) / 2, h - bottom->height () - stripH - gap, rail, bottom->height () );
    commands->findChild<QToolButton*> ( "exifButton" )->setVisible ( hasFile && w >= 565 );
    for (
        const auto& pair :
        QList<QPair<const char*, int>>{
            { "groupButton", 970 }, { "bookmarkButton", 905 }, { "hdrButton", 1045 },
            { "slideButton", 1120 }, { "copyButton", 1200 }, { "zoomButton", 635 },
            { "pictureButton", 495 }
        }
    )
    {
        auto widget = commands->findChild<QToolButton*> ( pair.first );
        if ( widget )
            widget->setVisible ( hasFile && w >= pair.second );
    }
    pinTop->setVisible ( w >= 495 );
    commands->layout ()->activate ();
    caption->layout ()->activate ();
    for (
        const auto& pair : QList<QPair<const char*, int>>{
            { "cropButton", 701 },
            { "rotateLeftButton", 657 },
            { "rotateRightButton", 618 },
            { "infoButton", 580 },
            { "fitButton", 545 },
            { "selectButton", 505 },
            { "openButton", 478 }
        }
    )
    {
        auto widget = bottom->findChild<QToolButton*> ( pair.first );
        if ( widget )
            widget->setVisible ( railWidth >= pair.second );
    }
    pageSlider->setVisible ( railWidth >= 465 && entries.size () > 1 );
    indexControl->setVisible ( railWidth >= 435 );
    bottom->findChild<QWidget*> ( "pagesEnd" )->setVisible ( railWidth >= 435 );
    tinyTitle->move ( 8, 7 );
    tinyTitle->setVisible ( prefs.miniTitle && !topVisible && !topInset && hasFile );
    const bool showFrames = prefs.animationInfo && ( movie || ( loaded () && !photo.animated && photo.frames > 1 ) );
    canvas->setOverlayInset ( ( bottomVisible && !bottomInset ? bottom->height () + gap : 0 ) + ( showFrames ? 48 : 0 ) );
    animBar->setVisible ( showFrames );
    if ( showFrames )
    {
        int barW = qMin ( 360, w - aside - 24 );
        animBar->setGeometry (
            qMax ( 4, ( w - aside - barW ) / 2 ),
            h - qMax ( bottomInset, bottomVisible ? bottom->height () + gap : 0 ) - stripH - 48,
            barW,
            36
        );
        animBar->raise ();
    }
    if ( !exif->isHidden () )
    {
        exif->move ( 14, top->height () + 12 );
        exif->raise ();
    }
    if ( !panel->isHidden () )
        panel->raise ();
    if ( prefs.lockTop && !isFullScreen () && !topVisible )
    {
        topVisible = true;
        fade ( top, true, false );
    }
    if ( prefs.lockBottom && !isFullScreen () && !bottomVisible )
    {
        bottomVisible = true;
        fade ( bottom, true, false );
    }
    top->raise ();
    bottom->raise ();
    updateTitle ();
}
void Window::popBar ( bool upper, bool lower )
{
    upper        = upper || ( ( prefs.lockTop || current < 0 ) && !isFullScreen () );
    lower        = lower || ( prefs.lockBottom && !isFullScreen () );
    bool changed = false;
    if ( upper != topVisible )
    {
        topVisible = upper;
        fade ( top, upper, prefs.canvas.animation );
        changed = true;
    }
    if ( lower != bottomVisible )
    {
        bottomVisible = lower;
        fade ( bottom, lower, prefs.canvas.animation );
        changed = true;
    }
    if ( changed )
        rearrange ();
    const bool transient =
        ( upper && ( current >= 0 || isFullScreen () ) && ( !prefs.lockTop || isFullScreen () ) ) || ( lower && ( !prefs.lockBottom || isFullScreen () ) );
    if ( transient )
        chromeTimer.start ( 1450 );
    else
        chromeTimer.stop ();
}
void Window::hideTransient ()
{
    if ( qApp->activePopupWidget () || qApp->activeModalWidget () || pageSlider->isSliderDown () )
    {
        chromeTimer.start ( 480 );
        return;
    }
    const auto pos    = sheet->mapFromGlobal ( QCursor::pos () );
    const bool inside = sheet->rect ().contains ( pos );
    popBar (
        ( current < 0 && !isFullScreen () ) || ( inside && pos.y () <= top->height () && topVisible ),
        inside && bottom->geometry ().contains ( pos ) && bottomVisible
    );
}
void Window::motion ( const QPoint& pos )
{
    if ( !sheet->rect ().contains ( pos ) || pageSlider->isSliderDown () )
        return;
    auto y    = pos.y ();
    int  edge = topVisible ? top->height () + 2 : 36;
    if ( y < edge )
        popBar ( true, false );
    else if ( current >= 0 && y >= bottom->y () + ( bottomVisible ? -4 : 10 ) && y < ( strip->isVisible () ? strip->y () : sheet->height () ) )
        popBar ( false, true );
    else if (
        ( topVisible && current >= 0 && ( !prefs.lockTop || isFullScreen () ) )
        || ( bottomVisible && ( !prefs.lockBottom || isFullScreen () ) )
    )
        chromeTimer.start ( 480 );
}
void Window::fullscreen ()
{
    if ( isFullScreen () )
    {
        wasMax ? showMaximized () : showNormal ();
        popBar ( prefs.lockTop, prefs.lockBottom );
    }
    else
    {
        wasMax = isMaximized ();
        showFullScreen ();
        popBar ( false, false );
    }
    rearrange ();
    canvas->setFocus ();
}
void Window::setPinned ( bool enabled )
{
    auto original = windowState ();
    prefs.pinned  = enabled;
    setWindowFlag ( Qt::WindowStaysOnTopHint, enabled );
    setWindowState ( original );
    show ();
    refreshActions ();
}
void Window::popup ( const QPoint& point )
{
    navMenu->menuAction ()->setVisible ( prefs.menuNav );
    editMenu->menuAction ()->setVisible ( prefs.menuEdit );
    bookmarkMenu->menuAction ()->setVisible ( prefs.menuBookmark );
    groupMenu->menuAction ()->setVisible ( prefs.menuGroup );
    slideMenu->menuAction ()->setVisible ( prefs.menuSlideshow );
    contextMenu->popup ( point );
}
void Window::resizeEvent ( QResizeEvent* event )
{
    QMainWindow::resizeEvent ( event );
    rearrange ();
}
void Window::changeEvent ( QEvent* event )
{
    QMainWindow::changeEvent ( event );
    if ( event->type () == QEvent::WindowStateChange && top )
    {
        refreshBars ();
        rearrange ();
    }
}
bool Window::eventFilter ( QObject* object, QEvent* event )
{
    auto widget = qobject_cast<QWidget*> ( object );
    if ( !widget || widget->window () != this )
        return QMainWindow::eventFilter ( object, event );
    if ( widget == this && event->type () == QEvent::Show )
        applyBorder ();
    if ( event->type () == QEvent::MouseMove )
    {
        auto mouse = static_cast<QMouseEvent*> ( event );
        if ( !mouse->buttons () )
            motion ( sheet->mapFromGlobal ( mouse->globalPosition ().toPoint () ) );
    }
    if ( event->type () == QEvent::MouseButtonPress || event->type () == QEvent::MouseButtonDblClick )
    {
        auto mouse = static_cast<QMouseEvent*> ( event );
        if ( mouse->button () == Qt::LeftButton && !isFullScreen () && !isMaximized () && windowHandle () )
        {
            const auto pos = mapFromGlobal ( mouse->globalPosition ().toPoint () );
            Qt::Edges  edges;
            if ( pos.x () < 4 )
                edges |= Qt::LeftEdge;
            if ( pos.x () >= width () - 4 )
                edges |= Qt::RightEdge;
            if ( pos.y () < 4 )
                edges |= Qt::TopEdge;
            if ( pos.y () >= height () - 4 )
                edges |= Qt::BottomEdge;
            if ( edges && windowHandle ()->startSystemResize ( edges ) )
                return true;
        }
        if ( widget == caption || widget == commands || widget == bottom )
        {
            if ( mouse->button () == Qt::RightButton )
            {
                popup ( mouse->globalPosition ().toPoint () );
                return true;
            }
            if ( mouse->button () == Qt::LeftButton && event->type () == QEvent::MouseButtonDblClick )
            {
                maximizeButton->click ();
                return true;
            }
            if ( mouse->button () == Qt::LeftButton && windowHandle () && !isFullScreen () )
            {
                windowHandle ()->startSystemMove ();
                return true;
            }
        }
        if ( widget == canvas && !isFullScreen () && mouse->button () == Qt::LeftButton && !canvas->cropping ()
             && current < 0 && event->type () == QEvent::MouseButtonDblClick )
        {
            chooseFile ();
            return true;
        }
    }
    if ( event->type () == QEvent::ToolTip && !prefs.hints )
        return true;
    return QMainWindow::eventFilter ( object, event );
}
#ifdef Q_OS_WIN
bool Window::nativeEvent ( const QByteArray& type, void* message, qintptr* result )
{
    auto m = static_cast<MSG*> ( message );
    if ( monitor && ( m->message == WM_DISPLAYCHANGE || m->message == WM_SETTINGCHANGE ) )
        monitor->configurationChanged ();
    if ( m->message == WM_NCHITTEST && !isMaximized () && !isFullScreen () )
    {
        RECT area{};
        if ( GetWindowRect ( m->hwnd, &area ) )
        {
            const int  x = GET_X_LPARAM ( m->lParam ), y = GET_Y_LPARAM ( m->lParam );
            const int  gap = qMax ( 3, qRound ( 4 * devicePixelRatioF () ) );
            const bool l = x - area.left < gap, r = area.right - x <= gap, t = y - area.top < gap,
                       b = area.bottom - y <= gap;
            if ( l || r || t || b )
            {
                *result = t ? ( l ? HTTOPLEFT
                                  : r ? HTTOPRIGHT
                                      : HTTOP )
                        : b ? ( l ? HTBOTTOMLEFT
                                  : r ? HTBOTTOMRIGHT
                                      : HTBOTTOM )
                        : l ? HTLEFT
                            : HTRIGHT;
                return true;
            }
        }
    }
    if ( m->message == WM_MOVING && prefs.snap )
    {
        auto        rect    = reinterpret_cast<RECT*> ( m->lParam );
        auto        monitor = MonitorFromRect ( rect, MONITOR_DEFAULTTONEAREST );
        MONITORINFO info{};
        info.cbSize = sizeof ( info );
        if ( GetMonitorInfoW ( monitor, &info ) )
        {
            auto area = info.rcWork;
            int  snap = qRound ( 9 * devicePixelRatioF () );
            int  dx   = std::abs ( rect->left - area.left ) < snap   ? area.left - rect->left
                      : std::abs ( rect->right - area.right ) < snap ? area.right - rect->right
                                                                     : 0;
            int  dy   = std::abs ( rect->top - area.top ) < snap       ? area.top - rect->top
                      : std::abs ( rect->bottom - area.bottom ) < snap ? area.bottom - rect->bottom
                                                                       : 0;
            OffsetRect ( rect, dx, dy );
            *result = TRUE;
            return true;
        }
    }
    return QMainWindow::nativeEvent ( type, message, result );
}
#endif
} // namespace view
