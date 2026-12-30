#include "window.h"
#ifdef Q_OS_WIN
#include "monitor.h"
#endif
#include "design.h"
#include "filmstrip.h"
#include "panels.h"
#ifdef ASTRA_VIEW_GAINMAP
#include "hdrdialog.h"
#include "hdrdisplay.h"
#endif
#ifdef ASTRA_HAS_SHELL
#include "astra_shell.h"
#endif
#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWindow>
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <dxgi1_6.h>
// clang-format on
#endif

namespace view
{
namespace
{
struct MouseChoice
{
    MouseInput  input;
    const char* key;
    const char* label;
    const char* fallback;
};
constexpr MouseChoice mouseChoices[]{
    { MouseInput::Left, "left", "单击左键", "跟随上方设置" },
    { MouseInput::DoubleLeft, "doubleLeft", "双击左键", "全屏" },
    { MouseInput::Middle, "middle", "中键", "原始大小 / 适合窗口" },
    { MouseInput::Right, "right", "右键", "右键菜单" },
    { MouseInput::Back, "back", "后退侧键", "上一张图片" },
    { MouseInput::Forward, "forward", "前进侧键", "下一张图片" },
    { MouseInput::WheelUp, "wheelUp", "滚轮向上", "跟随滚轮设置" },
    { MouseInput::WheelDown, "wheelDown", "滚轮向下", "跟随滚轮设置" },
};
// Only allow direct viewing commands. A stray button or wheel tick must never delete or move a file.
const QStringList mouseCommands{
    "none",
    "contextPopup",
    "toggleControls",
    "window",
    "maximize",
    "toggleSize",
    "next",
    "previous",
    "first",
    "last",
    "next10",
    "previous10",
    "select",
    "strip",
    "zoomIn",
    "zoomOut",
    "mode0",
    "mode1",
    "mode2",
    "mode3",
    "zoomDialog",
    "rotateL",
    "rotateR",
    "rotateReset",
    "framePlay",
    "framePrev",
    "frameNext",
    "showAnimation",
    "exif",
    "hdr",
    "imagePopup",
    "bookmarkPopup",
    "slidePopup",
    "zoomPopup",
    "sortPopup",
    "settings"
};
template <typename F>
void booleanPreferences ( Preferences& p, F field )
{
    field ( "remember", p.remember );
    field ( "archivePosition", p.archivePosition );
    field ( "keepAdjustments", p.keepAdjustments );
    field ( "preload", p.preload );
    field ( "recurse", p.recurse );
    field ( "color", p.color );
#ifdef Q_OS_WIN
    field ( "followMonitor", p.followMonitor );
#endif
    field ( "autoRotate", p.autoRotate );
    field ( "rememberWindow", p.rememberWindow );
    field ( "checkUpdates", p.checkUpdates );
    field ( "previewUpdates", p.previewUpdates );
    field ( "cover", p.cover );
    field ( "escapeQuit", p.escapeQuit );
    field ( "descending", p.descending );
    field ( "lockTop", p.lockTop );
    field ( "showBorder", p.showBorder );
    field ( "lockBottom", p.lockBottom );
    field ( "filmstrip", p.strip );
    field ( "animationInfo", p.animationInfo );
    field ( "hints", p.hints );
    field ( "miniTitle", p.miniTitle );
    field ( "slideRandom", p.slideRandom );
    field ( "loopSlide", p.loopSlide );
    field ( "stretch", p.canvas.stretch );
    field ( "wheelTurn", p.canvas.wheelTurn );
    field ( "clickControls", p.canvas.clickControls );
    field ( "clickSides", p.canvas.clickSides );
    field ( "map", p.canvas.map );
    field ( "arrows", p.canvas.arrows );
    field ( "smoothZoom", p.canvas.animation );
    field ( "lockZoom", p.canvas.lockZoom );
    field ( "confirmDelete", p.confirmDelete );
    field ( "snap", p.snap );
    field ( "singleInstance", p.singleInstance );
    field ( "topMost", p.pinned );
    field ( "menuEdit", p.menuEdit );
    field ( "menuBookmark", p.menuBookmark );
    field ( "menuNav", p.menuNav );
    field ( "menuGroup", p.menuGroup );
    field ( "menuSlide", p.menuSlideshow );
}
template <typename F>
void integerPreferences ( Preferences& p, F field )
{
    field ( "mode", p.mode, 0, 6 );
    field ( "sort", p.sort, 0, 4 );
    field ( "group", p.group, 0, 2 );
    field ( "artGroup", p.artGroup, 0, 2 );
    field ( "background", p.canvas.background, 0, 4 );
    field ( "theme", p.theme, 0, 1 );
    field ( "transparency", p.canvas.alpha, 0, 3 );
    field ( "sampling", p.canvas.sampling, 0, 3 );
    field ( "filter", p.canvas.filter, 0, 2 );
    field ( "comicWidth", p.canvas.comicWidth, 0, 16384 );
    field ( "sharpness", p.canvas.sharpness, 0, 100 );
    field ( "comicGap", p.canvas.comicGap, 0, 256 );
    field ( "slideSeconds", p.slideSeconds, 1, 3600 );
    field ( "lastAction", p.lastAction, 0, 3 );
    field ( "lastArchive", p.lastArchive, 0, 3 );
    field ( "fontSize", p.uiFont, 12, 19 );
}
class SettingsDialog final : public QDialog
{
public:
    explicit SettingsDialog ( QWidget* owner )
        : QDialog ( owner, Qt::Dialog | Qt::FramelessWindowHint )
    {
        setAttribute ( Qt::WA_TranslucentBackground );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( colors ().outline );
        p.setBrush ( colors ().window );
        p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 11, 11 );
    }
};
class DragTitle final : public QWidget
{
public:
    explicit DragTitle ( const QString& text, QDialog* dialog )
        : QWidget ( dialog )
    {
        setFixedHeight ( 40 );
        auto row = new QHBoxLayout ( this );
        row->setContentsMargins ( 15, 0, 8, 0 );
        row->setSpacing ( 9 );
        auto mark = label ( "" );
        mark->setPixmap ( qApp->windowIcon ().pixmap ( QSize ( 20, 20 ), devicePixelRatioF () ) );
        row->addWidget ( mark );
        row->addWidget ( label ( text, "font-size:14px;font-weight:600;" ) );
        row->addStretch ();
        auto close = tool ( Glyph::Close, "dialogClose", "关闭", 30 );
        close->setIconSize ( QSize ( 16, 16 ) );
        close->setStyleSheet (
            "QToolButton{background:transparent;border:none;border-radius:6px;}QToolButton:hover{background:#c42b1c;}"
        );
        connect ( close, &QToolButton::clicked, dialog, &QDialog::reject );
        row->addWidget ( close );
    }
    void mousePressEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton && window ()->windowHandle () )
            window ()->windowHandle ()->startSystemMove ();
    }
};
QPushButton* compactButton ( const QString& text )
{
    auto b = new QPushButton ( text );
    b->setCursor ( Qt::PointingHandCursor );
    b->setAutoDefault ( false );
    return b;
}
class SettingLabel final : public QLabel
{
public:
    SettingLabel ( const QString& text, QWidget* field )
        : QLabel ( text )
    {
        setBuddy ( field );
        setWordWrap ( true );
        setTextFormat ( Qt::PlainText );
        setStyleSheet ( "font-size:14px;" );
        if ( qobject_cast<QCheckBox*> ( field ) )
            setCursor ( Qt::PointingHandCursor );
    }
    void mousePressEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton && qobject_cast<QCheckBox*> ( buddy () ) )
            e->accept ();
        else
            QLabel::mousePressEvent ( e );
    }
    void mouseReleaseEvent ( QMouseEvent* e ) override
    {
        auto toggle = qobject_cast<QCheckBox*> ( buddy () );
        if ( toggle && e->button () == Qt::LeftButton && rect ().contains ( e->position ().toPoint () ) )
        {
            toggle->click ();
            e->accept ();
            return;
        }
        QLabel::mouseReleaseEvent ( e );
    }
};
struct OptionPage
{
    QWidget*     content = new QWidget;
    QVBoxLayout* body    = new QVBoxLayout ( content );
    QVBoxLayout* rows    = nullptr;
    OptionPage ( QStackedWidget* stack )
    {
        body->setContentsMargins ( 18, 4, 20, 18 );
        body->setSpacing ( 8 );
        body->setAlignment ( Qt::AlignTop );
        content->setStyleSheet ( "QWidget#page{background:palette(window);}" );
        content->setObjectName ( "page" );
        auto area = new QScrollArea;
        area->setWidgetResizable ( true );
        area->setWidget ( content );
        area->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
        stack->addWidget ( area );
    }
    void group ( const QString& name )
    {
        if ( rows )
            body->addSpacing ( 12 );
        auto title = label ( name, "font-weight:600;font-size:16px;padding-left:3px;" );
        title->setFixedHeight ( 24 );
        body->addWidget ( title );
        auto box = new QFrame;
        box->setObjectName ( "groupBox" );
        box->setStyleSheet ( "#groupBox{background:palette(base);border-radius:11px;}" );
        rows = new QVBoxLayout ( box );
        rows->setContentsMargins ( 0, 0, 0, 0 );
        rows->setSpacing ( 0 );
        body->addWidget ( box );
    }
    void row ( const QString& name, QWidget* field )
    {
        if ( rows->count () )
        {
            auto line = new QWidget;
            line->setStyleSheet ( "background:palette(window);margin:0 14px;" );
            line->setFixedHeight ( 1 );
            rows->addWidget ( line );
        }
        auto w = new QWidget;
        auto l = new QHBoxLayout ( w );
        l->setContentsMargins ( 14, 3, 14, 3 );
        l->setSpacing ( 10 );
        w->setMinimumHeight ( 43 );
        auto text = new SettingLabel ( name, field );
        l->addWidget ( text, 1 );
        l->addWidget ( field );
        if ( field->accessibleName ().isEmpty () )
            field->setAccessibleName ( name );
        rows->addWidget ( w );
    }
    Switch* toggle ( const QString& name, bool& value )
    {
        auto sw = new Switch ( value );
        QObject::connect (
            sw,
            &QCheckBox::toggled,
            sw,
            [ &value ] ( bool checked )
            {
                value = checked;
            }
        );
        row ( name, sw );
        return sw;
    }
    template <typename T>
    Combo* choice ( const QString& name, T& value, const QStringList& names )
    {
        auto box = new Combo;
        box->addItems ( names );
        box->setCurrentIndex ( int ( value ) );
        box->setProperty ( "inlineChoice", true );
        box->setMinimumWidth ( 134 );
        box->setMaximumWidth ( 255 );
        box->setCursor ( Qt::PointingHandCursor );
        QObject::connect (
            box,
            &QComboBox::currentIndexChanged,
            box,
            [ &value ] ( int n )
            {
                value = T ( n );
            }
        );
        row ( name, box );
        return box;
    }
    void number ( const QString& name, int& value, int min, int max, QString units )
    {
        auto n = new Stepper;
        n->setRange ( min, max );
        n->setValue ( value );
        n->setSuffix ( units );
        QObject::connect (
            n,
            &QSpinBox::valueChanged,
            n,
            [ &value ] ( int v )
            {
                value = v;
            }
        );
        row ( name, n );
    }
    void paragraph ( const QString& text )
    {
        auto l = label ( text, "font-size:13px; color:palette(shadow); padding:10px 12px;" );
        l->setWordWrap ( true );
        l->setTextInteractionFlags ( Qt::TextSelectableByMouse );
        rows->addWidget ( l );
    }
};
void setupTable ( QTableWidget* table, QStringList headings )
{
    table->setColumnCount ( int ( headings.size () ) );
    table->setHorizontalHeaderLabels ( headings );
    table->horizontalHeader ()->setSectionResizeMode ( 0, QHeaderView::Stretch );
    table->horizontalHeader ()->setStretchLastSection ( false );
    if ( headings.size () > 1 )
        table->setColumnWidth ( 1, 190 );
    table->verticalHeader ()->hide ();
    table->verticalHeader ()->setDefaultSectionSize ( 28 );
    table->setEditTriggers ( QAbstractItemView::NoEditTriggers );
    table->setSelectionBehavior ( QAbstractItemView::SelectRows );
    table->setSelectionMode ( QAbstractItemView::SingleSelection );
    table->setShowGrid ( false );
    table->setStyleSheet (
        "QTableWidget{background:palette(base);border:0;selection-background-color:palette(light);selection-color:palette(link);}"
        "QHeaderView::section{background:palette(window);color:palette(shadow);font-weight:600;border:0;padding:6px;}"
    );
}
void applyShortcuts ( QAction* action, const QString& value )
{
    // listFromString("") can produce one empty shortcut in the F1 guide.
    action->setShortcuts (
        value.isEmpty () ? QList<QKeySequence>{} : QKeySequence::listFromString ( value, QKeySequence::PortableText )
    );
}
QStringList formatsText ()
{
    auto formats = imageExtensions ();
    for ( auto& f : formats )
        f = f.toUpper ();
    return formats;
}
} // namespace
void Window::loadSettings ()
{
    booleanPreferences (
        prefs,
        [ this ] ( const char* key, bool& v )
        {
            v = settings.value ( key, v ).toBool ();
        }
    );
    integerPreferences (
        prefs,
        [ this ] ( const char* key, auto& v, int lo, int hi )
        {
            using T = std::remove_reference_t<decltype ( v )>;
            v       = T ( qBound ( lo, settings.value ( key, int ( v ) ).toInt (), hi ) );
        }
    );
    if ( prefs.remember )
    {
        recent    = settings.value ( "recent" ).toStringList ();
        browseDir = settings.value ( "lastDir" ).toString ();
    }
    if ( prefs.archivePosition )
        archiveKeys = settings.value ( "archivePages" ).toStringList ();
    for ( const auto& entry : mouseChoices )
    {
        const auto id = settings.value ( QString ( "mouse/" ) + entry.key ).toString ();
        if ( mouseCommands.contains ( id ) )
            prefs.canvas.mouseBindings.insert ( entry.input, id );
    }
    favorites          = settings.value ( "bookmarks" ).toStringList ();
    prefs.photoFolders = settings.value ( "photoFolders" ).toStringList ().mid ( 0, 20 );
    applyTheme ( prefs.theme );
    if ( prefs.uiFont != qApp->font ().pixelSize () )
    {
        auto font = qApp->font ();
        font.setPixelSize ( prefs.uiFont );
        qApp->setFont ( font );
    }
}
void Window::saveSettings ()
{
    booleanPreferences (
        prefs,
        [ this ] ( const char* key, bool& v )
        {
            settings.setValue ( key, v );
        }
    );
    integerPreferences (
        prefs,
        [ this ] ( const char* key, auto& v, int, int )
        {
            settings.setValue ( key, int ( v ) );
        }
    );
    if ( prefs.remember )
    {
        settings.setValue ( "recent", recent );
        settings.setValue ( "lastDir", browseDir );
    }
    else
    {
        settings.remove ( "recent" );
        settings.remove ( "lastDir" );
    }
    if ( prefs.archivePosition )
        settings.setValue ( "archivePages", archiveKeys );
    else
        settings.remove ( "archivePages" );
    settings.setValue ( "bookmarks", favorites );
    for ( const auto& entry : mouseChoices )
    {
        const auto key = QString ( "mouse/" ) + entry.key;
        if ( prefs.canvas.mouseBindings.contains ( entry.input ) )
            settings.setValue ( key, prefs.canvas.mouseBindings.value ( entry.input ) );
        else
            settings.remove ( key );
    }
    settings.setValue ( "photoFolders", prefs.photoFolders );
    if ( !prefs.rememberWindow )
        settings.remove ( "geometry" );
    else if ( !isFullScreen () )
        settings.setValue ( "geometry", saveGeometry () );
    settings.sync ();
}
void Window::loadShortcuts ()
{
    for ( auto it = actions.cbegin (); it != actions.cend (); ++it )
    {
        auto a = it.value ();
        a->setProperty ( "initialKeys", QKeySequence::listToString ( a->shortcuts (), QKeySequence::PortableText ) );
        auto key = "keys/" + it.key ();
        if ( settings.contains ( key ) )
            applyShortcuts ( a, settings.value ( key ).toString () );
    }
    navMenu->menuAction ()->setVisible ( prefs.menuNav );
    editMenu->menuAction ()->setVisible ( prefs.menuEdit );
}
void Window::options ()
{
    Preferences    draft = prefs;
    SettingsDialog d ( this );
    d.setObjectName ( "viewSettings" );
    d.setWindowTitle ( "设置" );
    d.resize ( QSize ( 900, 650 ).boundedTo ( screen ()->availableGeometry ().size () - QSize ( 20, 20 ) ) );
    d.setStyleSheet ( R"(
        #viewSettings { background:transparent; }
        QScrollArea { background:palette(window); }
        QComboBox, QSpinBox { border-radius:6px; min-height:19px; padding:3px 7px; font-size:13px; }
        QComboBox[inlineChoice="true"] { min-height:23px; }
        QPushButton { min-height:18px; padding:5px 12px; font-size:13px; }
        QPushButton#settingsApply { background:#0967be; color:white; border:none; font-weight:600; }
        QPushButton#settingsApply:hover { background:#0758aa; }
        QPushButton#settingsReset { background:transparent; border-color:transparent; }
        QPushButton#settingsReset:hover { background:palette(midlight); }
        QToolButton[nav="true"] { color:palette(text); background:transparent; border:1px solid transparent;
            border-radius:8px; padding-left:9px; text-align:left; font-size:14px; }
        QToolButton[nav="true"]:hover { background:palette(midlight); }
        QToolButton[nav="true"]:checked { background:palette(light); color:palette(link); font-weight:600; }
        QToolButton[nav="true"]:focus, QPushButton:focus { border:1px solid palette(link); }
    )" );
    auto main = new QVBoxLayout ( &d );
    main->setContentsMargins ( 0, 0, 0, 0 );
    main->setSpacing ( 0 );
    main->addWidget ( new DragTitle ( "设置", &d ) );
    auto middle = new QHBoxLayout;
    middle->setContentsMargins ( 10, 8, 4, 0 );
    middle->setSpacing ( 4 );
    auto nav = new QVBoxLayout;
    nav->setSpacing ( 2 );
    auto pages = new QStackedWidget;
    pages->setObjectName ( "settingsPages" );
    auto buttons = new QButtonGroup ( &d );
    buttons->setExclusive ( true );
    const QStringList tabs{
        "常规",
        "浏览",
        "图像处理",
        "格式关联",
        "键盘",
        "鼠标",
        "书签",
        "快捷菜单",
        "图片文件夹",
        "杂项",
        "语言"
    };
    const QList<Glyph> glyphs{
        Glyph::Settings,
        Glyph::Palette,
        Glyph::View,
        Glyph::Text,
        Glyph::Keyboard,
        Glyph::Mouse,
        Glyph::Bookmark,
        Glyph::Copy,
        Glyph::Folder,
        Glyph::Sliders,
        Glyph::Globe
    };
    for ( int i = 0; i < tabs.size (); ++i )
    {
        auto b = new QToolButton;
        b->setProperty ( "nav", true );
        b->setObjectName ( "settingsTab" + QString::number ( i ) );
        b->setText ( " " + tabs[ i ] );
        b->setIcon ( icon ( glyphs[ i ] ) );
        b->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
        b->setMinimumHeight ( 25 );
        b->setMaximumSize ( 146, 40 );
        b->setToolButtonStyle ( Qt::ToolButtonTextBesideIcon );
        b->setIconSize ( QSize ( 20, 20 ) );
        b->setCheckable ( true );
        b->setCursor ( Qt::PointingHandCursor );
        nav->addWidget ( b, 1 );
        buttons->addButton ( b, i );
        if ( i == 0 )
            b->setChecked ( true );
    }
    auto navPane = new QWidget;
    navPane->setLayout ( nav );
    nav->setContentsMargins ( 0, 1, 0, 0 );
    navPane->setMaximumHeight ( 1 + int ( tabs.size () ) * ( 40 + nav->spacing () ) - nav->spacing () );
    auto navArea = new QScrollArea;
    navArea->setFixedWidth ( 150 );
    navArea->setWidgetResizable ( true );
    navArea->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    navArea->setWidget ( navPane );
    navPane->setAutoFillBackground ( false );
    middle->addWidget ( navArea );
    middle->addWidget ( pages, 1 );
    main->addLayout ( middle, 1 );
    connect ( buttons, &QButtonGroup::idClicked, pages, &QStackedWidget::setCurrentIndex );

    OptionPage general ( pages );
    general.group ( "常规" );
    general.toggle ( "按 ESC 退出", draft.escapeQuit );
    general.toggle ( "不允许运行多个 AstraView 实例", draft.singleInstance )->setToolTip ( "重启应用后生效" );
    general.toggle ( "删除文件时确认", draft.confirmDelete );
    general.toggle ( "始终位于顶部 (Ctrl+A)", draft.pinned );
#ifdef Q_OS_WIN
    general.toggle ( "吸附窗口", draft.snap );
#endif
    const QStringList ends{ "无操作", "询问", "转到首个文件", "转到下一个文件夹" };
    general.choice ( "图片翻到首尾时", draft.lastAction, ends );
    general.choice ( "压缩包内翻到首尾时", draft.lastArchive, ends );
    general.group ( "更新" );
    auto checkUpdates = general.toggle ( "发现最新版本时通知我", draft.checkUpdates );
    checkUpdates->setObjectName ( "checkUpdates" );
    checkUpdates->setToolTip (
        "启动时每天最多检查一次，仅查询 AstraView 在 GitHub 上公开的版本信息，不会自动下载安装包。"
    );
    auto previewUpdates = general.toggle ( "包含测试版本", draft.previewUpdates );
    previewUpdates->setObjectName ( "previewUpdates" );
    previewUpdates->setToolTip ( "手动检查和启动时检查都包含测试版本。" );

    OptionPage appearance ( pages );
    appearance.group ( "外观" );
    appearance.choice ( "界面主题", draft.theme, { "深色", "浅色" } )->setObjectName ( "viewTheme" );
    appearance.choice ( "图片背景", draft.canvas.background, { "深灰色", "黑色", "白色", "模糊背景", "跟随界面" } );
    appearance.group ( "浏览" );
    appearance.toggle ( "锁定顶部菜单栏", draft.lockTop );
    appearance.toggle ( "显示主窗口边框", draft.showBorder );
    appearance.toggle ( "锁定底部控制栏", draft.lockBottom );
    appearance.toggle ( "隐藏顶部菜单时在图像上显示文件名 (Shift+Tab)", draft.miniTitle );
    appearance.toggle ( "显示动画信息控制栏 (Alt+A)", draft.animationInfo );
    appearance.toggle ( "显示缩略图栏 (T)", draft.strip );
    appearance.toggle ( "显示左、右箭头", draft.canvas.arrows );
    appearance.toggle ( "放大图片时在右下角显示导航图", draft.canvas.map );
    appearance.toggle ( "显示鼠标悬浮工具提示", draft.hints );
    appearance.group ( "漫画模式" );
    appearance.number ( "漫画宽度，0 表示适合窗口", draft.canvas.comicWidth, 0, 16384, " px" );
    appearance.number ( "相邻图片的间距", draft.canvas.comicGap, 0, 256, " px" );
    appearance.toggle ( "智能双页使用单独的封面 (Shift+S)", draft.cover );

    OptionPage image ( pages );
    image.group ( "图像处理" );
    image.toggle ( "根据 EXIF 信息自动旋转图片", draft.autoRotate );
    image.toggle ( "缓存下一张图片", draft.preload );
    image.toggle ( "将带 ICC 配置文件的图像转换为 sRGB", draft.color );
#ifdef Q_OS_WIN
    auto follow = image.toggle ( "画布跟随当前显示器的 ICC 配置", draft.followMonitor );
    follow->setObjectName ( "followMonitor" );
    follow->setToolTip (
        "仅调整画布显示，不改变另存的图片。无可用配置时按 sRGB 显示。"
        "\n关闭上方 sRGB 转换可直接从原图色彩空间转换到显示器。"
    );
#endif
    image.toggle ( "切换图片时保留图像效果", draft.keepAdjustments );
    image.toggle ( "拉伸小图 (Z)", draft.canvas.stretch );
    image.toggle ( "固定缩放比例 (Ctrl+K)", draft.canvas.lockZoom );
    image.choice ( "透明背景 (Alt+T)", draft.canvas.alpha, { "网格背景", "白色背景", "黑色背景", "使用背景颜色" } );
    image.choice ( "插值算法", draft.canvas.sampling, { "双线性插值", "双三次插值", "Lanczos 插值", "最近邻插值" } );
    image.choice ( "基础滤镜", draft.canvas.filter, { "不使用滤镜", "减淡", "减淡 + 锐化" } );
    image.number ( "锐化强度", draft.canvas.sharpness, 0, 100, " %" );
    image.group ( "幻灯片放映" );
    image.number ( "图片停留时间", draft.slideSeconds, 1, 3600, " 秒" );
    image.toggle ( "循环", draft.loopSlide );
    image.toggle ( "随机", draft.slideRandom );

    OptionPage types ( pages );
#ifdef ASTRA_HAS_SHELL
    const bool shellBefore = AstraShell::enabled ();
    bool       shellAfter  = shellBefore;
    types.group ( "资源管理器" );
    auto shellSwitch = types.toggle ( "添加到资源管理器右键菜单和打开方式", shellAfter );
    shellSwitch->setObjectName ( "explorerIntegration" );
#endif
    types.group ( "可读取的图片格式" );
    types.paragraph ( formatsText ().join ( "   " ) );
    types.group ( "压缩包与漫画" );
    types.paragraph ( codecPath ().isEmpty () ? "未找到 7-Zip。" : archiveExtensions ().join ( "   " ).toUpper () );
    types.group ( "转换输出格式" );
    types.paragraph ( writeFormats ().join ( "   " ).toUpper () );
#ifdef Q_OS_WIN
    auto defaults = compactButton ( "打开系统设置" );
    types.row ( "文件关联由 Windows 的默认应用管理。", defaults );
    connect (
        defaults,
        &QPushButton::clicked,
        &d,
        []
        {
            QDesktopServices::openUrl ( QUrl ( "ms-settings:defaultapps" ) );
        }
    );
#endif

    OptionPage keys ( pages );
    keys.group ( "键盘快捷键" );
    QMap<QString, QString> shortcuts;
    for ( auto it = actions.cbegin (); it != actions.cend (); ++it )
        shortcuts.insert (
            it.key (),
            QKeySequence::listToString ( it.value ()->shortcuts (), QKeySequence::PortableText )
        );
    auto table = new QTableWidget;
    setupTable ( table, { "操作", "快捷键" } );
    table->setMinimumHeight ( 145 );
    table->setRowCount ( int ( shortcuts.size () ) );
    keys.body->setAlignment ( {} );
    keys.body->setStretch ( 1, 1 );
    keys.rows->parentWidget ()->setMaximumHeight ( 320 );
    auto keyInput = new QKeySequenceEdit;
    keyInput->setMinimumWidth ( 120 );
    auto selectRow = [ & ] ( int n )
    {
        if ( n < 0 || n >= table->rowCount () )
            return;
        auto id  = table->item ( n, 0 )->data ( Qt::UserRole ).toString ();
        auto seq = QKeySequence::listFromString ( shortcuts.value ( id ), QKeySequence::PortableText );
        keyInput->setKeySequence ( seq.value ( 0 ) );
    };
    int n = 0;
    for ( auto i = shortcuts.cbegin (); i != shortcuts.cend (); ++i, ++n )
    {
        auto name = new QTableWidgetItem ( actions[ i.key () ]->text () );
        name->setData ( Qt::UserRole, i.key () );
        table->setItem ( n, 0, name );
        table->setItem ( n, 1, new QTableWidgetItem ( i.value () ) );
    }
    table->sortItems ( 0 );
    keys.rows->addWidget ( table );
    auto controls = new QHBoxLayout;
    auto change   = compactButton ( "修改" );
    auto remove   = compactButton ( "删除" );
    auto restore  = compactButton ( "还原默认" );
    change->setObjectName ( "shortcutChange" );
    remove->setObjectName ( "shortcutRemove" );
    controls->addWidget ( keyInput );
    controls->addWidget ( change );
    controls->addWidget ( remove );
    controls->addWidget ( restore );
    keys.body->addLayout ( controls );
    keys.body->addStretch ( 0 );
    connect (
        table,
        &QTableWidget::currentCellChanged,
        &d,
        [ & ] ( int row )
        {
            selectRow ( row );
        }
    );
    auto updateShortcut = [ & ] ( int method )
    {
        int row = table->currentRow ();
        if ( row < 0 )
            return;
        auto id    = table->item ( row, 0 )->data ( Qt::UserRole ).toString ();
        auto value = method == 0 ? keyInput->keySequence ().toString ( QKeySequence::PortableText )
                   : method == 1 ? QString ()
                                 : actions[ id ]->property ( "initialKeys" ).toString ();
        if ( method == 0 && value.isEmpty () )
            return;
        for ( const auto& key : QKeySequence::listFromString ( value, QKeySequence::PortableText ) )
        {
            if ( key.isEmpty () )
                continue;
            for ( auto it = shortcuts.cbegin (); it != shortcuts.cend (); ++it )
            {
                if ( it.key () == id )
                    continue;
                if ( QKeySequence::listFromString ( it.value (), QKeySequence::PortableText ).contains ( key ) )
                {
                    QMessageBox::information (
                        &d,
                        "快捷键冲突",
                        "快捷键已用于“" + actions[ it.key () ]->text () + "”。"
                    );
                    return;
                }
            }
        }
        shortcuts[ id ] = value;
        table->item ( row, 1 )->setText ( value );
        selectRow ( row );
    };
    connect (
        change,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            updateShortcut ( 0 );
        }
    );
    connect (
        remove,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            updateShortcut ( 1 );
        }
    );
    connect (
        restore,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            updateShortcut ( 2 );
        }
    );

    OptionPage mouse ( pages );
    mouse.group ( "鼠标设置" );
    mouse.toggle ( "滚轮用于切换图片，Ctrl + 滚轮缩放", draft.canvas.wheelTurn );
    mouse.toggle ( "平滑缩放", draft.canvas.animation );
    auto showControls = mouse.toggle ( "单击画布时显示或隐藏标题栏和控制栏", draft.canvas.clickControls );
    showControls->setObjectName ( "clickControls" );
    mouse.toggle ( "单击画布左右两侧翻页", draft.canvas.clickSides )->setObjectName ( "clickSides" );
    mouse.group ( "自定义鼠标操作" );
    for ( const auto& entry : mouseChoices )
    {
        auto box = new Combo;
        box->setObjectName ( QString ( "mouse_" ) + entry.key );
        box->setProperty ( "inlineChoice", true );
        box->setFixedWidth ( 228 );
        box->setMaxVisibleItems ( 11 );
        box->setCursor ( Qt::PointingHandCursor );
        box->addItem ( QString ( "默认 · " ) + entry.fallback, QString () );
        for ( const auto& id : mouseCommands )
            box->addItem ( id == "none" ? QString ( "无操作" ) : actions.value ( id )->text (), id );
        if ( draft.canvas.mouseBindings.contains ( entry.input ) )
            box->setCurrentIndex ( box->findData ( draft.canvas.mouseBindings.value ( entry.input ) ) );
        if ( entry.input == MouseInput::Left )
        {
            showControls->setEnabled ( !box->currentIndex () );
            connect (
                box,
                &QComboBox::currentIndexChanged,
                showControls,
                [ showControls ] ( int index )
                {
                    showControls->setEnabled ( index == 0 );
                }
            );
        }
        connect (
            box,
            &QComboBox::currentIndexChanged,
            box,
            [ &draft, input = entry.input, box ] ( int index )
            {
                if ( index > 0 )
                    draft.canvas.mouseBindings.insert ( input, box->currentData ().toString () );
                else
                    draft.canvas.mouseBindings.remove ( input );
            }
        );
        mouse.row ( entry.label, box );
    }
    mouse.paragraph (
        "自定义单击不会影响拖动画面或裁剪。两侧翻页优先于单击操作。按住 Ctrl 滚动始终缩放图片。"
        "默认滚轮在漫画和适合宽度模式下纵向滚动。"
    );

    OptionPage bookmarks ( pages );
    bookmarks.group ( "书签设置" );
    bookmarks.toggle ( "记住压缩包中的阅读位置", draft.archivePosition );
    auto manage = compactButton ( "管理书签…" );
    bookmarks.row ( QString ( "已保存 %1 个书签" ).arg ( favorites.size () ), manage );
    connect (
        manage,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            showBookmarks ();
        }
    );
    bookmarks.paragraph (
        "按 B 添加或移除当前图片书签，Shift+B 切换文件夹书签。加密压缩包只记录压缩包路径，跳过包内文件名和阅读进度。"
    );

    OptionPage quick ( pages );
    quick.group ( "右键菜单项" );
    quick.toggle ( "浏览导航", draft.menuNav );
    quick.toggle ( "编辑", draft.menuEdit );
    quick.toggle ( "书签", draft.menuBookmark );
    quick.toggle ( "分组", draft.menuGroup );
    quick.toggle ( "幻灯片放映", draft.menuSlideshow );
    OptionPage folders ( pages );
    folders.group ( "图片文件夹" );
    auto places = new QListWidget;
    places->addItems ( draft.photoFolders );
    places->setMinimumHeight ( 245 );
    folders.rows->addWidget ( places );
    auto paths = new QHBoxLayout;
    auto add   = compactButton ( "添加…" );
    auto edit  = compactButton ( "修改…" );
    auto del   = compactButton ( "移除" );
    paths->addWidget ( add );
    paths->addWidget ( edit );
    paths->addWidget ( del );
    paths->addStretch ();
    folders.body->addLayout ( paths );
    auto choose = [ & ] ( int idx )
    {
        if ( idx < 0 || idx >= 20 )
            return;
        auto path = QFileDialog::getExistingDirectory ( &d, "图片文件夹", draft.photoFolders.value ( idx, browseDir ) );
        if ( path.isEmpty () )
            return;
        if ( idx == draft.photoFolders.size () )
        {
            draft.photoFolders.append ( path );
            places->addItem ( path );
        }
        else
        {
            draft.photoFolders[ idx ] = path;
            places->item ( idx )->setText ( path );
        }
    };
    connect (
        add,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            choose ( int ( draft.photoFolders.size () ) );
        }
    );
    connect (
        edit,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            choose ( places->currentRow () );
        }
    );
    connect (
        del,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            auto row = places->currentRow ();
            if ( row < 0 )
                return;
            draft.photoFolders.removeAt ( row );
            delete places->takeItem ( row );
        }
    );
    folders.group ( "快速归档" );
    folders.paragraph ( "Insert 复制到第一个图片文件夹，Ctrl+Insert 移动。最多可设置 20 个文件夹。" );

    OptionPage other ( pages );
    other.group ( "窗口设置" );
    other.toggle ( "记住上次窗口大小和位置", draft.rememberWindow );
    other.toggle ( "保存最近打开的文件和文件夹路径", draft.remember );
    other.group ( "文件列表" );
    other.toggle ( "打开文件夹时同时浏览子文件夹", draft.recurse );
    other.choice ( "排序方式", draft.sort, { "文件名", "修改日期", "大小", "类型", "创建日期" } );
    other.toggle ( "降序", draft.descending );
    other.choice ( "RAW 与 JPG / HIF", draft.group, { "不分组", "RAW 优先", "JPG / HIF 优先" } );
    other.choice ( "PSD / CLIP 与 JPG / HIF", draft.artGroup, { "不分组", "PSD / CLIP 优先", "JPG / HIF 优先" } );
    other.group ( "历史记录" );
    auto clear = compactButton ( "清空" );
    other.row ( "清空最近记录和阅读位置", clear );
    bool eraseHistory = false;
    connect (
        clear,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            eraseHistory = true;
            clear->setText ( "确定后清空" );
            clear->setEnabled ( false );
        }
    );
    OptionPage language ( pages );
    language.group ( "语言" );
    language.paragraph ( "中文（简体）" );
    language.number ( "界面字号", draft.uiFont, 12, 19, " px" );
    auto footer = new QHBoxLayout;
    footer->setContentsMargins ( 12, 9, 20, 12 );
    footer->setSpacing ( 8 );
    auto reset = compactButton ( "重置" );
    reset->setObjectName ( "settingsReset" );
    auto apply = compactButton ( "确定" );
    apply->setDefault ( true );
    apply->setFixedSize ( 100, 32 );
    apply->setObjectName ( "settingsApply" );
    footer->addWidget ( reset );
    footer->addStretch ();
    auto cancel = compactButton ( "取消" );
    cancel->setObjectName ( "settingsCancel" );
    cancel->setFixedSize ( 88, 32 );
    connect ( cancel, &QPushButton::clicked, &d, &QDialog::reject );
    footer->addWidget ( cancel );
    footer->addWidget ( apply );
    main->addLayout ( footer );
    connect ( apply, &QPushButton::clicked, &d, &QDialog::accept );
    connect (
        reset,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            if ( QMessageBox::question (
                     &d,
                     "重置设置",
                     "还原默认选项和快捷键？已保存的书签和图片文件夹会保留。",
                     QMessageBox::Yes | QMessageBox::No,
                     QMessageBox::No
                 )
                 != QMessageBox::Yes )
                return;
            draft              = Preferences{};
            draft.photoFolders = prefs.photoFolders;
            for ( auto it = shortcuts.begin (); it != shortcuts.end (); ++it )
                it.value () = actions[ it.key () ]->property ( "initialKeys" ).toString ();
            d.accept ();
        }
    );
    if ( d.exec () != QDialog::Accepted )
        return;
#ifdef ASTRA_HAS_SHELL
    if ( shellAfter != shellBefore )
    {
        QString reason;
        if ( !AstraShell::setEnabled ( shellAfter, &reason ) )
        {
            QMessageBox::warning (
                this,
                "无法更新资源管理器菜单",
                reason.isEmpty () ? QString ( "无法写入当前用户的文件关联。" ) : reason
            );
        }
    }
#endif
    for ( auto it = shortcuts.cbegin (); it != shortcuts.cend (); ++it )
    {
        auto a = actions.value ( it.key () );
        if ( a->property ( "initialKeys" ).toString () == it.value () )
            settings.remove ( "keys/" + it.key () );
        else
            settings.setValue ( "keys/" + it.key (), it.value () );
        applyShortcuts ( a, it.value () );
    }
    auto old = prefs;
    prefs    = draft;
    if ( old.theme != prefs.theme )
    {
        applyTheme ( prefs.theme );
        for ( auto* widget : qApp->topLevelWidgets () )
            if ( auto* window = qobject_cast<Window*> ( widget ) )
            {
                window->prefs.theme = prefs.theme;
                window->commands->findChild<QToolButton*> ( "pictureButton" )->setProperty ( "viewMode", -1 );
                window->refreshBars ();
                window->applyBorder ();
            }
    }
    if ( old.pinned != prefs.pinned )
        setPinned ( prefs.pinned );
    if ( old.uiFont != prefs.uiFont )
    {
        auto f = qApp->font ();
        f.setPixelSize ( prefs.uiFont );
        qApp->setFont ( f );
    }
    if ( !prefs.remember || eraseHistory )
    {
        recent.clear ();
        browseDir.clear ();
    }
    if ( !prefs.archivePosition || eraseHistory )
        archiveKeys.clear ();
    if ( slideTimer.isActive () )
        slideTimer.setInterval ( 1000 * prefs.slideSeconds );
    canvas->setPrefs ( prefs.canvas );
    if ( old.showBorder != prefs.showBorder )
        applyBorder ();
#ifdef Q_OS_WIN
    monitor->setEnabled ( prefs.followMonitor );
#endif
    if ( prefs.color != old.color || prefs.autoRotate != old.autoRotate )
        thumbs->reset ( prefs.color, prefs.autoRotate );
    if ( current >= 0 && old.recurse != prefs.recurse && !openedPaths.isEmpty () )
        open ( openedPaths );
    else if (
        current >= 0
        && ( old.sort != prefs.sort || old.descending != prefs.descending || old.group != prefs.group
             || old.artGroup != prefs.artGroup || old.color != prefs.color || old.autoRotate != prefs.autoRotate
             || old.cover != prefs.cover )
    )
        sort ( prefs.sort, prefs.descending );
    actions[ "descending" ]->setChecked ( prefs.descending );
    actions[ "sort" + QString::number ( int ( prefs.sort ) ) ]->setChecked ( true );
    actions[ "sample" + QString::number ( int ( prefs.canvas.sampling ) ) ]->setChecked ( true );
    actions[ "group" + QString::number ( prefs.group ) ]->setChecked ( true );
    actions[ "artGroup" + QString::number ( prefs.artGroup ) ]->setChecked ( true );
    popBar ( true, prefs.lockBottom );
    refreshBars ();
    rearrange ();
    saveSettings ();
    canvas->setFocus ();
}
void Window::shortcutGuide ()
{
    QDialog dialog ( this );
    dialog.setObjectName ( "aboutView" );
    dialog.setWindowTitle ( "关于" );
    darkTitleBar ( &dialog );
    dialog.resize ( 620, 540 );
    auto l = new QVBoxLayout ( &dialog );
    l->setContentsMargins ( 16, 16, 16, 16 );
    l->setSpacing ( 12 );
    auto banner = new QHBoxLayout;
    auto logo   = new QLabel;
    logo->setPixmap ( qApp->windowIcon ().pixmap ( QSize ( 42, 42 ), devicePixelRatioF () ) );
    banner->addWidget ( logo );
    banner->addSpacing ( 5 );
    banner->addWidget ( label ( "AstraView", "font-weight:600;font-size:21px;" ) );
    banner->addWidget ( label ( QCoreApplication::applicationVersion (), "color:palette(shadow);" ) );
    banner->addStretch ();
    banner->addWidget ( label ( "键盘快捷键", "font-weight:600;" ) );
    l->addLayout ( banner );
    auto filter = new QLineEdit;
    filter->setPlaceholderText ( "查找操作或快捷键" );
    auto list = new QTableWidget;
    setupTable ( list, { "操作", "快捷键" } );
    for ( auto a : std::as_const ( actions ) )
    {
        if ( a->shortcuts ().isEmpty () )
            continue;
        int row = list->rowCount ();
        list->insertRow ( row );
        list->setItem ( row, 0, new QTableWidgetItem ( a->text () ) );
        list->setItem (
            row,
            1,
            new QTableWidgetItem ( QKeySequence::listToString ( a->shortcuts (), QKeySequence::NativeText ) )
        );
    }
    list->sortItems ( 0 );
    l->addWidget ( filter );
    l->addWidget ( list, 1 );
    connect (
        filter,
        &QLineEdit::textChanged,
        &dialog,
        [ list ] ( const QString& text )
        {
            for ( int i = 0; i < list->rowCount (); ++i )
                list->setRowHidden (
                    i,
                    !( list->item ( i, 0 )->text () + " " + list->item ( i, 1 )->text () )
                        .contains ( text, Qt::CaseInsensitive )
                );
        }
    );
    l->addWidget ( label ( "F5 → 键盘  可编辑快捷键", "color:palette(shadow)" ) );
    dialog.exec ();
}
void Window::showBookmarks ()
{
    QDialog d ( this );
    d.setWindowTitle ( "书签管理器" );
    d.resize ( 680, 400 );
    darkTitleBar ( &d );
    auto l    = new QVBoxLayout ( &d );
    auto list = new QListWidget;
    l->addWidget ( list, 1 );
    for ( const auto& value : std::as_const ( favorites ) )
    {
        auto pair = QJsonDocument::fromJson ( value.toUtf8 () ).array ();
        if ( pair.size () != 2 )
            continue;
        auto path = QDir::toNativeSeparators ( pair[ 0 ].toString () );
        if ( !pair[ 1 ].toString ().isEmpty () )
            path += "  ›  " + pair[ 1 ].toString ();
        auto item = new QListWidgetItem ( path, list );
        item->setData ( Qt::UserRole, value );
        item->setToolTip ( path );
    }
    auto row    = new QHBoxLayout;
    auto remove = compactButton ( "移除" );
    auto clear  = compactButton ( "清空书签" );
    auto open   = compactButton ( "打开" );
    auto done   = compactButton ( "关闭" );
    open->setProperty ( "primary", true );
    row->addWidget ( remove );
    row->addWidget ( clear );
    row->addStretch ();
    row->addWidget ( done );
    row->addWidget ( open );
    l->addLayout ( row );
    connect (
        remove,
        &QPushButton::clicked,
        &d,
        [ list, this ]
        {
            if ( !list->currentItem () )
                return;
            favorites.removeAll ( list->currentItem ()->data ( Qt::UserRole ).toString () );
            delete list->takeItem ( list->currentRow () );
        }
    );
    connect (
        clear,
        &QPushButton::clicked,
        &d,
        [ & ]
        {
            if ( QMessageBox::question (
                     &d,
                     "清空书签",
                     "确认移除所有已保存的书签？",
                     QMessageBox::Yes | QMessageBox::No,
                     QMessageBox::No
                 )
                 == QMessageBox::Yes )
            {
                favorites.clear ();
                list->clear ();
            }
        }
    );
    connect ( list, &QListWidget::itemActivated, &d, &QDialog::accept );
    connect ( open, &QPushButton::clicked, &d, &QDialog::accept );
    connect ( done, &QPushButton::clicked, &d, &QDialog::reject );
    if ( d.exec () == QDialog::Accepted && list->currentItem () )
        openSaved ( list->currentItem ()->data ( Qt::UserRole ).toString () );
    settings.setValue ( "bookmarks", favorites );
}
void Window::hdrInfo ()
{
#ifdef ASTRA_VIEW_GAINMAP
    if ( loaded () && ( photo.gain.valid () || !photo.hdrSource.isNull () ) && !originals.isEmpty () )
    {
        auto source = [ & ]
        {
            return photo.gain.valid () ? photo.gain.base : photo.hdrSource;
        };
        const auto key    = source ().cacheKey ();
        const bool resume = slideTimer.isActive ();
        slideTimer.stop ();
        auto settings = photo.mapping;
        auto mapped   = hdr::edit ( this, source (), photo.image, settings, photo.gain );
        if ( loaded () && source ().cacheKey () == key && !originals.isEmpty () )
        {
            if ( !mapped.isNull () && mapped.cacheKey () != photo.image.cacheKey () )
            {
                photo.mapping  = settings;
                originals[ 0 ] = photo.image = std::move ( mapped );
                changeEffects ( effects );
            }
            if ( resume )
                slideTimer.start ();
        }
        return;
    }
#endif
    QDialog dialog ( this );
    darkTitleBar ( &dialog );
    dialog.setWindowTitle ( "HDR 设置" );
    auto l = new QVBoxLayout ( &dialog );
    l->setContentsMargins ( 18, 18, 18, 18 );
    l->setSpacing ( 12 );
    auto heading = [ & ] ( QString text )
    {
        l->addWidget ( label ( text, "font-weight:600; font-size:16px;" ) );
    };
    heading ( "显示信息" );
    l->addWidget ( label ( QString ( "%1    %2 × %3" )
            .arg ( screen ()->name () )
            .arg ( qRound ( screen ()->size ().width () * screen ()->devicePixelRatio () ) )
            .arg ( qRound ( screen ()->size ().height () * screen ()->devicePixelRatio () ) ) ) );
#if defined( ASTRA_VIEW_GAINMAP ) && defined( Q_OS_WIN )
    auto info = hdr::displayFor ( winId () );
    if ( info.known )
    {
        l->addWidget ( label (
            QString ( "Windows HDR    %1    %2 位 / 通道" ).arg ( info.active ? "开启" : "关闭" ).arg ( info.bits )
        ) );
        if ( info.peak > 0 )
            l->addWidget ( label ( QString ( "最大亮度    %1 nits" ).arg ( info.peak, 0, 'f', 0 ) ) );
        if ( info.fullFrame > 0 )
            l->addWidget ( label ( QString ( "全屏最大亮度    %1 nits" ).arg ( info.fullFrame, 0, 'f', 0 ) ) );
    }
#elif defined( Q_OS_WIN )
    auto           monitor = MonitorFromWindow ( reinterpret_cast<HWND> ( winId () ), MONITOR_DEFAULTTONEAREST );
    IDXGIFactory1* factory = nullptr;
    if ( SUCCEEDED ( CreateDXGIFactory1 ( IID_PPV_ARGS ( &factory ) ) ) )
    {
        IDXGIAdapter1* adapter = nullptr;
        for ( UINT i = 0; factory->EnumAdapters1 ( i, &adapter ) == S_OK; ++i )
        {
            IDXGIOutput* output = nullptr;
            for ( UINT j = 0; adapter->EnumOutputs ( j, &output ) == S_OK; ++j )
            {
                IDXGIOutput6* out = nullptr;
                if ( SUCCEEDED ( output->QueryInterface ( IID_PPV_ARGS ( &out ) ) ) )
                {
                    DXGI_OUTPUT_DESC1 desc{};
                    if ( SUCCEEDED ( out->GetDesc1 ( &desc ) ) && desc.Monitor == monitor )
                    {
                        l->addWidget ( label ( QString ( "Windows HDR    %1    %2 位 / 通道" )
                                .arg ( desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? "开启" : "关闭" )
                                .arg ( desc.BitsPerColor ) ) );
                        if ( desc.MaxLuminance > 0 )
                            l->addWidget (
                                label ( QString ( "最大亮度    %1 nits" ).arg ( desc.MaxLuminance, 0, 'f', 0 ) )
                            );
                        if ( desc.MaxFullFrameLuminance > 0 )
                            l->addWidget ( label (
                                QString ( "全屏最大亮度    %1 nits" ).arg ( desc.MaxFullFrameLuminance, 0, 'f', 0 )
                            ) );
                    }
                    out->Release ();
                }
                output->Release ();
            }
            adapter->Release ();
        }
        factory->Release ();
    }
#endif
    heading ( "图像信息" );
    l->addWidget ( label (
        loaded () ? photo.format + "  ·  " + ( photo.profile.isEmpty () ? "未标记色彩空间" : photo.profile )
                  : QString ( "无信息" )
    ) );
    heading ( "HDR 输出" );
#ifdef ASTRA_VIEW_GAINMAP
    QString formats = "Ultra HDR JPEG、Apple HDR JPEG";
#ifdef ASTRA_VIEW_HEIF_GAIN
    formats += " / HEIC";
#endif
#ifdef ASTRA_VIEW_HDR
    formats += " 或标有 PQ、HLG 的 AVIF";
#endif
    auto text = QString ( "打开 %1，可在这里调节 SDR 预览。" ).arg ( formats );
#ifdef Q_OS_WIN
    text += "\n开启 Windows HDR 后，也可查看原生 HDR。";
#endif
    auto hint = label ( text, "color:palette(shadow);" );
    hint->setWordWrap ( true );
    hint->setMinimumWidth ( 350 );
    l->addWidget ( hint );
#else
    l->addWidget ( label ( "当前绘图后端以 SDR 显示，暂不支持原生 HDR 输出。", "color:palette(shadow);" ) );
#endif
#ifdef Q_OS_WIN
    auto display = compactButton ( "打开 Windows 显示设置" );
    connect (
        display,
        &QPushButton::clicked,
        &dialog,
        []
        {
            QDesktopServices::openUrl ( QUrl ( "ms-settings:display" ) );
        }
    );
    l->addWidget ( display );
#endif
    auto close = compactButton ( "关闭" );
    connect ( close, &QPushButton::clicked, &dialog, &QDialog::accept );
    l->addWidget ( close );
    dialog.exec ();
}
} // namespace view
