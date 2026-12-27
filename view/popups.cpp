#include "design.h"
#include "window.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QStandardPaths>
#include <QStyleOptionMenuItem>
#include <QVBoxLayout>
#include <QWidgetAction>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace view
{
namespace
{
class FileMenu final : public QMenu
{
public:
    explicit FileMenu ( QWidget* parent )
        : QMenu ( "文件", parent )
    {
    }

protected:
    void initStyleOption ( QStyleOptionMenuItem* option, const QAction* action ) const override
    {
        QMenu::initStyleOption ( option, action );
        const auto separator = option->text.indexOf ( '\t' );
        if ( separator >= 0 )
        {
            const auto shortcut           = option->text.mid ( separator + 1 );
            option->reservedShortcutWidth = option->fontMetrics.horizontalAdvance ( shortcut ) + 7;
        }
    }
};

class FileTools final : public QWidget
{
public:
    QSize sizeHint () const override
    {
        // QMenu adds the shortcut column to all items. The tool strip uses
        // the full width of the menu and has no shortcut column of its own.
        return { 1, 44 };
    }
    QSize minimumSizeHint () const override
    {
        return sizeHint ();
    }
};

class PicturePopup final : public QWidget
{
    QImage background;

public:
    PicturePopup ( QWidget* owner, const QRect& panel )
        : QWidget ( owner, Qt::Popup | Qt::FramelessWindowHint )
    {
        setObjectName ( "picturePopup" );
        setAttribute ( Qt::WA_TranslucentBackground );
        setAttribute ( Qt::WA_DeleteOnClose );
        setGeometry ( QRect ( owner->mapToGlobal ( panel.topLeft () ), panel.size () ) );
        auto area = owner->grab ( panel ).toImage ();
        area.setDevicePixelRatio ( 1. );
        background = area.scaled ( panel.size () / 13, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    }
    void bind ( const QAction* action, QAbstractButton* button )
    {
        if ( action->shortcuts ().isEmpty () )
            return;
        auto shortcut = new QShortcut ( this );
        shortcut->setKeys ( action->shortcuts () );
        connect ( shortcut, &QShortcut::activated, button, &QAbstractButton::click );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
        QPainterPath path;
        path.addRoundedRect ( QRectF ( rect () ).adjusted ( 1, 1, -1, -1 ), 16, 16 );
        p.setClipPath ( path );
        p.drawImage ( rect (), background );
        p.fillPath ( path, QColor ( 30, 30, 31, 181 ) );
        p.setClipping ( false );
        p.setPen ( QPen ( QColor ( 136, 136, 136, 191 ), 1. ) );
        p.setBrush ( Qt::NoBrush );
        p.drawPath ( path );
    }
    void keyPressEvent ( QKeyEvent* event ) override
    {
        if ( event->key () == Qt::Key_Escape )
            close ();
        else
            QWidget::keyPressEvent ( event );
    }
    void mousePressEvent ( QMouseEvent* event ) override
    {
        if ( !rect ().contains ( event->position ().toPoint () ) )
            close ();
        else
            QWidget::mousePressEvent ( event );
    }
};
} // namespace

QIcon Window::modeIcon ( Mode mode, bool chosen )
{
    QPixmap image ( 84, 54 );
    image.fill ( Qt::transparent );
    QPainter p ( &image );
    p.setRenderHint ( QPainter::Antialiasing );
    p.scale ( 3, 3 );
    QColor color = chosen ? QColor ( "#0078d7" ) : QColor ( "#eeeeee" );
    p.setPen ( QPen ( color, 1., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    if ( chosen )
    {
        p.setBrush ( Qt::white );
        p.setPen ( Qt::NoPen );
        p.drawRoundedRect ( QRectF ( 0, 0, 28, 18 ), 4, 4 );
        p.setPen ( QPen ( color, 1. ) );
    }
    p.setBrush ( Qt::NoBrush );
    if ( mode == Mode::Pair || mode == Mode::PairRtl )
    {
        p.drawRoundedRect ( QRectF ( 2, 2, 10, 14 ), 1.6, 1.6 );
        p.drawRoundedRect ( QRectF ( 16, 2, 10, 14 ), 1.6, 1.6 );
        p.setCompositionMode ( QPainter::CompositionMode_Source );
        p.fillRect ( QRectF ( 9, 6, 10, 6 ), chosen ? Qt::white : Qt::transparent );
        p.setCompositionMode ( QPainter::CompositionMode_SourceOver );
        p.setPen ( QPen ( color, 1.2 ) );
        if ( mode == Mode::PairRtl )
        {
            p.translate ( 28, 0 );
            p.scale ( -1, 1 );
        }
        p.drawLine ( 8, 9, 20, 9 );
        p.drawLine ( 17, 6, 20, 9 );
        p.drawLine ( 17, 12, 20, 9 );
    }
    else if ( mode == Mode::Scroll )
    {
        p.drawRoundedRect ( QRectF ( 2, 2, 24, 4 ), 1.6, 1.6 );
        p.drawRoundedRect ( QRectF ( 2, 8, 24, 8 ), 1.6, 1.6 );
        p.drawLine ( 14, 8, 14, 14 );
        p.drawLine ( 11, 11, 14, 14 );
        p.drawLine ( 17, 11, 14, 14 );
    }
    else
    {
        p.drawRoundedRect ( QRectF ( 2, 2, 24, 14 ), 2, 2 );
        if ( mode == Mode::Actual )
        {
            auto f = p.font ();
            f.setPixelSize ( 8 );
            p.setFont ( f );
            p.drawText ( QRect ( 2, 1, 24, 15 ), Qt::AlignCenter, "100%" );
        }
        else if ( mode == Mode::Fit )
        {
            p.drawLine ( 6, 5, 10, 9 );
            p.drawLine ( 6, 5, 9, 5 );
            p.drawLine ( 6, 5, 6, 8 );
            p.drawLine ( 22, 13, 18, 9 );
            p.drawLine ( 22, 13, 19, 13 );
            p.drawLine ( 22, 13, 22, 10 );
        }
        else
        {
            p.translate ( 14, 9 );
            if ( mode == Mode::Height )
            {
                p.rotate ( 90 );
                p.scale ( .55, .75 );
            }
            p.drawLine ( -9, 0, 9, 0 );
            for ( auto i : { -1, 1 } )
            {
                p.drawLine ( i * 9, 0, i * 6, 3 );
                p.drawLine ( i * 9, 0, i * 6, -3 );
            }
        }
    }
    p.end ();
    image.setDevicePixelRatio ( 3. );
    return QIcon ( image );
}
void Window::filePopup ()
{
    fileMenu = new FileMenu ( this );
    fileMenu->setObjectName ( "filePopup" );
    fileMenu->setMinimumWidth ( 312 );
    fileMenu->setAttribute ( Qt::WA_TranslucentBackground, true );
    fileMenu->setStyleSheet ( R"(
        QMenu#filePopup { background:#303030; border:1px solid #484848; border-radius:10px; padding:4px 0; font-size:12px; }
        QMenu#filePopup::item { padding:5px 1px 5px 0; border-radius:5px; min-height:18px; }
        QMenu#filePopup::item:selected { background:#484848; }
        QMenu#filePopup::separator { margin:3px 5px 4px; background:#454545; height:1px; }
        QMenu#filePopup QToolButton:hover {background:#494949;}
    )" );
    auto row = new FileTools;
    auto l   = new QHBoxLayout ( row );
    l->setSpacing ( 6 );
    l->setSizeConstraint ( QLayout::SetNoConstraint );
    l->setContentsMargins ( 4, 1, 0, 11 );
    for (
        const auto& [ id, glyph ] : QList<QPair<QString, Glyph>>{
            { "open", Glyph::View },
            { "folder", Glyph::Folder },
            { "delete", Glyph::Trash },
            { "rename", Glyph::Rename },
            { "select", Glyph::List },
            { "print", Glyph::Print },
            { "settings", Glyph::Settings }
        }
    )
    {
        auto a = actions[ id ];
        auto b = tool ( glyph, "quick_" + id, a->text (), 32 );
        b->setIconSize ( QSize ( 21, 21 ) );
        connect (
            b,
            &QToolButton::clicked,
            this,
            [ this, a ]
            {
                fileMenu->close ();
                a->trigger ();
            }
        );
        connect (
            fileMenu,
            &QMenu::aboutToShow,
            b,
            [ b, a ]
            {
                b->setEnabled ( a->isEnabled () );
                b->setToolTip ( a->text () + "   " + a->shortcut ().toString () );
            }
        );
        l->addWidget ( b );
    }
    l->addStretch ();
    auto toolbar = new QWidgetAction ( fileMenu );
    toolbar->setDefaultWidget ( row );
    fileMenu->addAction ( toolbar );
    fileMenu->addAction ( actions[ "sortPopup" ] );
    auto rotation = pictureMenu->findChild<QMenu*> ();
    if ( rotation )
        fileMenu->addMenu ( rotation );
    for ( auto id : { "imagePopup", "hdr", "zoomPopup", "slidePopup", "bookmarkPopup", "exif" } )
        fileMenu->addAction ( actions[ id ] );
    auto promptAnchor = fileMenu->addSeparator ();
    for ( auto id : { "copy", "paste", "reveal", "editor", "convert", "libraryCopy", "wallpaper" } )
        fileMenu->addAction ( actions[ id ] );
    fileMenu->addSeparator ();
    fileMenu->addMenu ( helpMenu );
    fileMenu->addAction ( actions[ "quit" ] );
    const auto refreshPrompts = [ this, promptAnchor ]
    {
        auto       prompts   = actions[ "prompts" ];
        const bool available = loaded () && !photo.prompts.empty ();
        if ( fileMenu->actions ().contains ( prompts ) == available )
            return;
        if ( available )
            fileMenu->insertAction ( promptAnchor, prompts );
        else
            fileMenu->removeAction ( prompts );
    };
    connect ( this, &Window::displayed, fileMenu, refreshPrompts );
    connect (
        fileMenu,
        &QMenu::aboutToShow,
        this,
        [ this, refreshPrompts ]
        {
            refreshPrompts ();
            auto sortName = QStringList{ "名称", "修改日期", "大小", "类型", "创建日期" }[ int ( prefs.sort ) ];
            actions[ "sortPopup" ]->setText ( "按" + sortName + "排序" );
        }
    );
}
void Window::displayPopup ()
{
    refreshActions ();
    popBar ( true, false );
    const int  w = qMin ( 400, width () - 12 ), h = qMin ( 500, height () - 70 );
    auto       trigger    = commands->findChild<QToolButton*> ( "pictureButton" );
    const auto iconCenter = trigger->geometry ().center ().x () - trigger->iconSize ().width () / 2 - 1;
    int        x          = qBound ( 6, iconCenter - w / 2, width () - w - 6 );
    auto       popup      = new PicturePopup ( sheet, QRect ( x, 63, w, h ) );
    trigger->setDown ( true );
    connect (
        popup,
        &QObject::destroyed,
        trigger,
        [ trigger ]
        {
            trigger->setDown ( false );
        }
    );
    popup->setStyleSheet ( R"(
        QWidget#picturePopup { color:white; font-size:12px; }
        QScrollArea,QWidget#inner {background:transparent;border:none;}
        QFrame#choices { background:rgba(255,255,255,15); border-radius:9px; border:0; }
        QToolButton[mode="true"], QPushButton#stretchLabel { border:0; background:transparent; text-align:left; padding:0 0 0 9px; color:#fff; font-size:13px; border-radius:7px; }
        QToolButton[mode="true"]:hover, QPushButton#stretchLabel:hover { background:rgba(255,255,255,21); }
        QToolButton[mode="true"]:checked { background:rgba(255,255,255,38); }
        QToolButton[mode="true"]:focus { border:1px solid rgba(200,230,255,125); }
        QRadioButton { color:#fff; padding-left:8px; spacing:8px; font-size:13px; }
        QRadioButton::indicator { width:13px; height:13px; }
        QComboBox#comicWidth { background:rgba(255,255,255,19); border:0; padding:2px 3px; color:white; font-size:11px; }
        QComboBox#comicWidth:disabled { color:rgba(255,255,255,133); background:transparent; }
        QComboBox#comicWidth:hover { background:rgba(255,255,255,35); }
        QSlider::groove:horizontal { height:6px; border-radius:3px; background:rgba(255,255,255,25); }
        QSlider::sub-page:horizontal:disabled { background:rgba(255,255,255,16); border-radius:3px; }
        QSlider::handle:horizontal:disabled { background:transparent; }
        QScrollBar:vertical { width:8px; background:transparent; }
        QScrollBar::handle:vertical { background:#c5c5c5; border-radius:3px; min-height:35px; margin:0 1px; }
    )" );
    auto l = new QVBoxLayout ( popup );
    l->setContentsMargins ( 11, 6, 12, 12 );
    l->setSpacing ( 5 );
    auto header = new QHBoxLayout;
    header->addSpacing ( 5 );
    header->addWidget ( label ( "图像", "color:white;font-weight:600;font-size:16px;" ) );
    header->addStretch ();
    auto close = tool ( Glyph::Close, "closePicture", "关闭", 34 );
    connect ( close, &QToolButton::clicked, popup, &QWidget::close );
    header->addWidget ( close );
    l->addLayout ( header );
    auto area = new QScrollArea;
    area->setWidgetResizable ( true );
    area->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    area->setVerticalScrollBarPolicy ( Qt::ScrollBarAlwaysOn );
    auto inner = new QWidget;
    inner->setObjectName ( "inner" );
    auto list = new QVBoxLayout ( inner );
    list->setContentsMargins ( 0, 0, 5, 0 );
    list->setSpacing ( 4 );
    area->setWidget ( inner );
    inner->setAutoFillBackground ( false );
    l->addWidget ( area, 1 );
    auto block = [ list ] ( const QString& name )
    {
        if ( list->count () )
            list->addSpacing ( 8 );
        auto title = label ( name, "font-size:12px;font-weight:600;color:#efefef;padding-left:5px;" );
        title->setFixedHeight ( 20 );
        list->addWidget ( title );
        auto box = new QFrame;
        box->setObjectName ( "choices" );
        auto rows = new QVBoxLayout ( box );
        rows->setContentsMargins ( 2, 2, 2, 2 );
        rows->setSpacing ( 0 );
        list->addWidget ( box );
        return rows;
    };
    auto modes = block ( "浏览方式" );
    for ( auto m : { Mode::Actual, Mode::Fit, Mode::Width, Mode::Height, Mode::Pair, Mode::PairRtl, Mode::Scroll } )
    {
        auto button = new QToolButton;
        auto action = actions[ QString ( "mode%1" ).arg ( int ( m ) ) ];
        button->setProperty ( "mode", true );
        button->setObjectName ( "selectMode" + QString::number ( int ( m ) ) );
        button->setText (
            " " + action->text ()
            + ( action->shortcut ().isEmpty () ? QString () : " (" + action->shortcut ().toString () + ")" )
        );
        button->setIcon ( modeIcon ( m, prefs.mode == m ) );
        button->setIconSize ( QSize ( 28, 18 ) );
        button->setFixedHeight ( 32 );
        button->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
        button->setToolButtonStyle ( Qt::ToolButtonTextBesideIcon );
        button->setCursor ( Qt::PointingHandCursor );
        button->setCheckable ( true );
        button->setChecked ( prefs.mode == m );
        popup->bind ( action, button );
        connect (
            button,
            &QToolButton::clicked,
            popup,
            [ popup, action ]
            {
                popup->close ();
                action->trigger ();
            }
        );
        if ( m == Mode::Scroll )
        {
            auto row = new QHBoxLayout;
            row->setContentsMargins ( 0, 0, 5, 0 );
            row->addWidget ( button, 1 );
            auto width = new Combo;
            width->setObjectName ( "comicWidth" );
            width->setAccessibleName ( "漫画宽度" );
            width->setFixedSize ( 84, 24 );
            width->setEnabled ( prefs.mode == m );
            width->addItem ( "W: 100%", 0 );
            for ( int px : { 480, 640, 800, 960, 1024, 1280, 1440, 1920 } )
                width->addItem ( QString ( "W: %1" ).arg ( px ), px );
            auto px = prefs.canvas.comicWidth;
            if ( width->findData ( px ) < 0 )
                width->addItem ( QString ( "W: %1" ).arg ( px ), px );
            width->setCurrentIndex ( width->findData ( px ) );
            connect (
                width,
                &QComboBox::currentIndexChanged,
                popup,
                [ this, width ]
                {
                    prefs.canvas.comicWidth = width->currentData ().toInt ();
                    canvas->setPrefs ( prefs.canvas );
                }
            );
            row->addWidget ( width );
            modes->addLayout ( row );
        }
        else
            modes->addWidget ( button );
    }
    auto stretch = new QHBoxLayout;
    stretch->setContentsMargins ( 0, 7, 5, 0 );
    auto stretchLabel = new QPushButton;
    stretchLabel->setObjectName ( "stretchLabel" );
    stretchLabel->setText ( "拉伸小图" );
    stretchLabel->setFocusPolicy ( Qt::NoFocus );
    stretchLabel->setCursor ( Qt::PointingHandCursor );
    stretchLabel->setFixedHeight ( 30 );
    stretchLabel->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
    const auto shortcut = actions[ "stretch" ]->shortcut ();
    if ( !shortcut.isEmpty () )
        stretchLabel->setText ( "拉伸小图 (" + shortcut.toString () + ")" );
    stretch->addWidget ( stretchLabel, 1 );
    auto control = new Switch ( prefs.canvas.stretch );
    control->setObjectName ( "stretchSmall" );
    control->setAccessibleName ( "拉伸小图" );
    control->setFixedSize ( 36, 20 );
    control->setCursor ( Qt::PointingHandCursor );
    popup->bind ( actions[ "stretch" ], control );
    connect ( stretchLabel, &QPushButton::clicked, control, &QAbstractButton::click );
    connect ( control, &QCheckBox::clicked, actions[ "stretch" ], &QAction::trigger );
    stretch->addWidget ( control );
    modes->addLayout ( stretch );
    auto radios = [ & ] ( QString title, QString id, int count )
    {
        auto box   = block ( title );
        auto group = new QButtonGroup ( popup );
        for ( int i = 0; i < count; ++i )
        {
            auto command = actions[ id + QString::number ( i ) ];
            auto b       = new QRadioButton (
                command->text ()
                + ( command->shortcut ().isEmpty () ? QString () : " (" + command->shortcut ().toString () + ")" )
            );
            b->setObjectName ( command->objectName () );
            b->setChecked ( command->isChecked () );
            b->setFixedHeight ( 30 );
            b->setCursor ( Qt::PointingHandCursor );
            popup->bind ( command, b );
            connect ( b, &QRadioButton::clicked, command, &QAction::trigger );
            group->addButton ( b );
            box->addWidget ( b );
        }
        return box;
    };
    auto filters  = radios ( "基础滤镜", "filter", 3 );
    auto strength = new QSlider ( Qt::Horizontal );
    strength->setObjectName ( "sharpness" );
    strength->setAccessibleName ( "锐化强度" );
    strength->setRange ( 0, 100 );
    strength->setValue ( prefs.canvas.sharpness );
    strength->setEnabled ( prefs.canvas.filter == 2 );
    strength->setToolTip ( QString ( "锐化强度 %1%" ).arg ( strength->value () ) );
    connect ( actions[ "filter2" ], &QAction::toggled, strength, &QSlider::setEnabled );
    connect (
        strength,
        &QSlider::valueChanged,
        popup,
        [ this, strength ] ( int v )
        {
            prefs.canvas.sharpness = v;
            canvas->setPrefs ( prefs.canvas );
            strength->setToolTip ( QString ( "锐化强度 %1%" ).arg ( v ) );
        }
    );
    auto row = new QHBoxLayout;
    row->setContentsMargins ( 29, 0, 12, 5 );
    row->addWidget ( strength );
    filters->addLayout ( row );
    radios ( "插值算法", "sample", 4 );
    auto fx = block ( "图片效果" );
    for ( auto id : { "adjust", "negative", "flip", "mirror", "gray", "sepia", "reset" } )
    {
        auto b = new QToolButton;
        b->setProperty ( "mode", true );
        auto a = actions[ id ];
        b->setText ( a->text () + "   " + a->shortcut ().toString () );
        b->setFixedHeight ( 32 );
        b->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
        b->setEnabled ( a->isEnabled () );
        b->setCursor ( Qt::PointingHandCursor );
        b->setCheckable ( a->isCheckable () );
        b->setChecked ( a->isChecked () );
        popup->bind ( a, b );
        connect (
            b,
            &QToolButton::clicked,
            popup,
            [ a, popup ]
            {
                popup->close ();
                a->trigger ();
            }
        );
        fx->addWidget ( b );
    }
    connect (
        popup,
        &QObject::destroyed,
        // The popup may be deleted by the sheet after Window's members.
        &chromeTimer,
        [ this ]
        {
            chromeTimer.start ( 480 );
            canvas->setFocus ();
        }
    );
    popup->show ();
    popup->raise ();
}
void Window::openEditor ()
{
    if ( current < 0 || entries[ current ].inArchive () || entries[ current ].clipboard () )
        return;
    QString exe = settings.value ( "editor" ).toString ();
#ifdef Q_OS_WIN
    if ( exe.isEmpty () )
        exe = qEnvironmentVariable ( "WINDIR" ) + "/system32/mspaint.exe";
#endif
    if ( !QFileInfo ( exe ).isExecutable () )
    {
        exe = QFileDialog::getOpenFileName ( this, "选择图像编辑器" );
        if ( exe.isEmpty () || !QFileInfo ( exe ).isExecutable () )
            return;
        settings.setValue ( "editor", exe );
    }
    if ( !QProcess::startDetached ( exe, { entries[ current ].path } ) )
        notice ( "无法启动图像编辑器" );
}
void Window::wallpaper ()
{
    if ( !loaded () )
        return;
#ifdef Q_OS_WIN
    if ( QMessageBox::question (
             this,
             "设为桌面壁纸",
             "将当前图像设置为 Windows 桌面壁纸？",
             QMessageBox::Yes | QMessageBox::No,
             QMessageBox::No
         )
         != QMessageBox::Yes )
        return;
    auto base = QStandardPaths::writableLocation ( QStandardPaths::AppLocalDataLocation );
    if ( !QDir ().mkpath ( base ) )
    {
        notice ( "无法创建壁纸目录" );
        return;
    }
    auto path  = QDir::toNativeSeparators ( base + "/wallpaper.bmp" );
    auto error = saveImage ( canvas->displayed (), path, "bmp", 100 );
    if ( !error.isEmpty () )
    {
        notice ( error );
        return;
    }
    auto wide = path.toStdWString ();
    if ( SystemParametersInfoW ( SPI_SETDESKWALLPAPER, 0, wide.data (), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE ) )
        notice ( "已设为桌面壁纸" );
    else
        notice ( "系统未能设置桌面壁纸" );
#else
    reveal ();
    notice ( "可在文件管理器中选择设为壁纸" );
#endif
}
} // namespace view
