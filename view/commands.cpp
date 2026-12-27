#include "../updates.h"
#include "design.h"
#include "filmstrip.h"
#include "panels.h"
#include "window.h"

#include <optional>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QImageWriter>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMovie>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QStorageInfo>
#include <sys/stat.h>
#endif

namespace view
{
QAction* Window::act (
    const QString&                id,
    const QString&                name,
    const QStringList&            keys,
    const std::function<void ()>& fn
)
{
    auto a = new QAction ( name, this );
    a->setObjectName ( id );
    QList<QKeySequence> shortcut;
    for ( auto key : keys )
        shortcut.append ( QKeySequence::fromString ( key, QKeySequence::PortableText ) );
    a->setShortcuts ( shortcut );
    a->setShortcutContext ( Qt::WindowShortcut );
    connect (
        a,
        &QAction::triggered,
        this,
        [ fn ]
        {
            fn ();
        }
    );
    addAction ( a );
    actions.insert ( id, a );
    return a;
}
void Window::prepareActions ()
{
    auto menu = [ this ] ( const QString& name, const QString& id )
    {
        auto m = new QMenu ( name, this );
        m->setObjectName ( id );
        return m;
    };
    contextMenu  = menu ( "右键菜单", "contextMenu" );
    zoomMenu     = menu ( "缩放", "zoomMenu" );
    pictureMenu  = menu ( "图像", "pictureMenu" );
    groupMenu    = menu ( "分组", "groupMenu" );
    bookmarkMenu = menu ( "书签", "bookmarkMenu" );
    copyMenu     = menu ( "复制到", "copyMenu" );
    slideMenu    = menu ( "幻灯片放映", "slideshowMenu" );
    sortMenu     = menu ( "排序方式", "sortMenu" );
    navMenu      = menu ( "浏览导航", "navigation" );
    recentMenu   = menu ( "最近的文件", "recentMenu" );
    effectsMenu  = menu ( "图片效果", "effectsMenu" );
    editMenu     = menu ( "编辑", "editMenu" );
    helpMenu     = menu ( "帮助", "helpMenu" );
    auto action  = [ this ] (
                       QMenu*                        m,
                       const QString&                id,
                       const QString&                name,
                       const QStringList&            keys,
                       const std::function<void ()>& fn
                   )
    {
        auto a = act ( id, name, keys, fn );
        if ( m )
            m->addAction ( a );
        return a;
    };
    auto set = [ this ] (
                   QMenu*                        m,
                   const QString&                id,
                   const QString&                text,
                   const QStringList&            keys,
                   bool&                         target,
                   const std::function<void ()>& after = {}
               )
    {
        auto a = act (
            id,
            text,
            keys,
            [ &target, after ]
            {
                target = !target;
                if ( after )
                    after ();
            }
        );
        a->setCheckable ( true );
        a->setChecked ( target );
        if ( m )
            m->addAction ( a );
        return a;
    };
    auto add = [ this ] ( QMenu* menu, QStringList ids )
    {
        for ( const auto& id : ids )
            if ( id.isEmpty () )
                menu->addSeparator ();
            else
                menu->addAction ( actions.value ( id ) );
    };
    auto popupAt = [ this ] ( QMenu* m )
    {
        m->popup ( mapToGlobal ( rect ().center () ) );
    };
    act (
        "escape",
        "返回",
        { "Esc" },
        [ this ]
        {
            keyEscape ();
        }
    );
    act (
        "window",
        "全屏",
        { "Alt+Return", "Alt+Enter", "F11" },
        [ this ]
        {
            fullscreen ();
        }
    );
    act (
        "contextPopup",
        "右键菜单",
        {},
        [ this ]
        {
            popup ( canvas->mapToGlobal ( canvas->rect ().center () ) );
        }
    );
    act (
        "toggleControls",
        "显示或隐藏标题栏和控制栏",
        {},
        [ this ]
        {
            const bool reveal = !topVisible || !bottomVisible;
            popBar ( reveal, reveal );
        }
    );
    act (
        "toggleSize",
        "原始大小 / 适合窗口",
        {},
        [ this ]
        {
            mode ( qAbs ( canvas->zoom () - 1 ) < .001 ? Mode::Fit : Mode::Actual );
        }
    );
    act (
        "maximize",
        "最大化 / 还原",
        {},
        [ this ]
        {
            maximizeButton->click ();
        }
    );
    act (
        "open",
        "打开…",
        { "Ctrl+O" },
        [ this ]
        {
            chooseFile ();
        }
    )->setIcon ( icon ( Glyph::Open ) );
    act (
        "folder",
        "打开文件夹…",
        { "F", "Ctrl+Shift+O" },
        [ this ]
        {
            chooseFolder ();
        }
    );
    act (
        "closeFile",
        "关闭",
        { "F4", "Ctrl+W" },
        [ this ]
        {
            closeFile ();
        }
    );
    act (
        "settings",
        "设置…",
        { "F5" },
        [ this ]
        {
            options ();
        }
    );
    act (
        "rename",
        "重命名…",
        { "F2" },
        [ this ]
        {
            rename ();
        }
    );
    act (
        "select",
        "选择图片…",
        { "Return", "Enter" },
        [ this ]
        {
            if ( canvas->cropping () )
                saveAs ();
            else
                selectPage ();
        }
    );
    act (
        "print",
        "打印…",
        { "Ctrl+P" },
        [ this ]
        {
            print ();
        }
    );
    act (
        "delete",
        "删除",
        { "Del" },
        [ this ]
        {
            trash ();
        }
    );
    act (
        "reveal",
        "在文件管理器中显示",
        { "Ctrl+Enter", "Ctrl+Return" },
        [ this ]
        {
            reveal ();
        }
    );
    act (
        "copy",
        "复制到剪贴板",
        { "Ctrl+C" },
        [ this ]
        {
            copyImage ();
        }
    );
    act (
        "paste",
        "从剪贴板粘贴",
        { "Ctrl+V" },
        [ this ]
        {
            paste ();
        }
    );
    act (
        "copyInfo",
        "复制图片 / EXIF 信息",
        { "Ctrl+Shift+C" },
        [ this ]
        {
            copyInfo ();
        }
    );
    act (
        "copyPath",
        "复制文件路径",
        { "Ctrl+Shift+P" },
        [ this ]
        {
            if ( current >= 0 )
            {
                qApp->clipboard ()->setText ( entries[ current ].location () );
                notice ( "已复制文件路径" );
            }
        }
    );
    act (
        "saveAs",
        "另存为…",
        { "Ctrl+S" },
        [ this ]
        {
            saveAs ();
        }
    );
    act (
        "convert",
        "转换图片（旋转 / 裁剪）…",
        { "Ctrl+T" },
        [ this ]
        {
            batch ();
        }
    );
    act (
        "crop",
        "框选并另存…",
        { "C" },
        [ this ]
        {
            startCrop ();
        }
    );
    act (
        "exif",
        "EXIF 信息",
        { "Tab" },
        [ this ]
        {
            toggleInfo ();
        }
    )->setCheckable ( true );
    act (
        "prompts",
        "查看生成提示词…",
        { "Alt+P" },
        [ this ]
        {
            showPrompts ();
        }
    );
    act (
        "strip",
        "缩略图栏",
        { "T" },
        [ this ]
        {
            toggleStrip ();
        }
    )->setCheckable ( true );
    act (
        "alwaysTop",
        "始终位于顶部",
        { "Ctrl+A" },
        [ this ]
        {
            setPinned ( !windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) );
        }
    )->setCheckable ( true );
    act (
        "hdr",
        "HDR",
        { "Alt+H" },
        [ this ]
        {
            hdrInfo ();
        }
    );
    act (
        "editor",
        "用图像编辑器打开",
        { "Ctrl+E" },
        [ this ]
        {
            openEditor ();
        }
    );
    act (
        "wallpaper",
        "设为桌面壁纸…",
        {},
        [ this ]
        {
            wallpaper ();
        }
    );
    action (
        helpMenu,
        "checkForUpdates",
        "检查更新…",
        {},
        [ this ]
        {
            AstraUpdates::check ( this, prefs.previewUpdates );
        }
    );
    action (
        helpMenu,
        "guide",
        "关于",
        { "F1" },
        [ this ]
        {
            shortcutGuide ();
        }
    );
    act (
        "quit",
        "退出",
        { "X" },
        [ this ]
        {
            close ();
        }
    );
    act (
        "pinTop",
        "锁定菜单栏",
        { "\x60" },
        [ this ]
        {
            prefs.lockTop = !prefs.lockTop;
            popBar ( true, bottomVisible );
            rearrange ();
            refreshBars ();
        }
    );
    act (
        "pinBottom",
        "锁定控制栏",
        { "Shift+\x60", "~" },
        [ this ]
        {
            prefs.lockBottom = !prefs.lockBottom;
            popBar ( topVisible, true );
            rearrange ();
            refreshBars ();
        }
    );
    act (
        "miniTitle",
        "隐藏顶部菜单时显示文件名",
        { "Shift+Tab" },
        [ this ]
        {
            prefs.miniTitle = !prefs.miniTitle;
            rearrange ();
        }
    );
    act (
        "showAnimation",
        "显示动画信息控制栏",
        { "Alt+A" },
        [ this ]
        {
            prefs.animationInfo = !prefs.animationInfo;
            rearrange ();
        }
    );
    act (
        "framePlay",
        "播放 / 暂停动画",
        { "P" },
        [ this ]
        {
            toggleMovie ();
        }
    );
    act (
        "frameNext",
        "下一帧 / 文档下一页",
        { "." },
        [ this ]
        {
            seekFrame ( ( movie ? movie->currentFrameNumber () : photo.page ) + 1 );
        }
    );
    act (
        "framePrev",
        "上一帧 / 文档上一页",
        { "," },
        [ this ]
        {
            seekFrame ( ( movie ? movie->currentFrameNumber () : photo.page ) - 1 );
        }
    );
    act (
        "zoomPopup",
        "缩放…",
        { "Alt+Z" },
        [ this, popupAt ]
        {
            popupAt ( zoomMenu );
        }
    );
    act (
        "imagePopup",
        "图像…",
        { "Alt+I" },
        [ this ]
        {
            displayPopup ();
        }
    );
    act (
        "slidePopup",
        "幻灯片放映…",
        { "Alt+W" },
        [ this, popupAt ]
        {
            popupAt ( slideMenu );
        }
    );
    act (
        "bookmarkPopup",
        "书签…",
        { "Alt+B" },
        [ this, popupAt ]
        {
            popupAt ( bookmarkMenu );
        }
    );
    act (
        "sortPopup",
        "按名称排序",
        { "Alt+S" },
        [ this, popupAt ]
        {
            popupAt ( sortMenu );
        }
    );
    act (
        "zoomDialog",
        "缩放比例…",
        { "/" },
        [ this ]
        {
            showZoom ();
        }
    );
    act (
        "bookmark",
        "添加 / 移除图片书签",
        { "B" },
        [ this ]
        {
            addBookmark ( false );
        }
    );
    act (
        "bookmarkFolder",
        "添加 / 移除文件夹书签",
        { "Shift+B" },
        [ this ]
        {
            addBookmark ( true );
        }
    );
    act (
        "bookmarkManager",
        "书签管理器…",
        { "F3" },
        [ this ]
        {
            showBookmarks ();
        }
    );
    connect ( bookmarkMenu, &QMenu::aboutToShow, this, &Window::refreshBookmarks );
    connect ( copyMenu, &QMenu::aboutToShow, this, &Window::refreshPhotoFolders );
    connect ( recentMenu, &QMenu::aboutToShow, this, &Window::refreshRecent );
    action (
        navMenu,
        "next",
        "下一张图片",
        { "Right" },
        [ this ]
        {
            canvas->panOrNext ( 1, 0 );
        }
    );
    action (
        navMenu,
        "previous",
        "上一张图片",
        { "Left" },
        [ this ]
        {
            canvas->panOrNext ( -1, 0 );
        }
    );
    action (
        navMenu,
        "first",
        "首张图片",
        { "Home" },
        [ this ]
        {
            navigate ( 0 );
        }
    );
    action (
        navMenu,
        "last",
        "末尾图片",
        { "End" },
        [ this ]
        {
            navigate ( int ( entries.size () - 1 ) );
        }
    );
    action (
        navMenu,
        "next10",
        "向后 10 张图片",
        { "Ctrl+PgDown" },
        [ this ]
        {
            turn ( 10 );
        }
    );
    action (
        navMenu,
        "previous10",
        "向前 10 张图片",
        { "Ctrl+PgUp" },
        [ this ]
        {
            turn ( -10 );
        }
    );
    action (
        navMenu,
        "randomNext",
        "下一张随机图片",
        { "Ctrl+Alt+PgDown" },
        [ this ]
        {
            random ( 1 );
        }
    );
    action (
        navMenu,
        "randomPrev",
        "上一张随机图片",
        { "Ctrl+Alt+PgUp" },
        [ this ]
        {
            random ( -1 );
        }
    );
    action (
        navMenu,
        "nextFolder",
        "下一个文件夹 / 压缩包",
        { "]" },
        [ this ]
        {
            adjacent ( 1 );
        }
    );
    action (
        navMenu,
        "prevFolder",
        "上一个文件夹 / 压缩包",
        { "[" },
        [ this ]
        {
            adjacent ( -1 );
        }
    );
    act (
        "up",
        "向上滚动 / 上一张",
        { "Up" },
        [ this ]
        {
            canvas->panOrNext ( 0, -1 );
        }
    );
    act (
        "down",
        "向下滚动 / 下一张",
        { "Down" },
        [ this ]
        {
            canvas->panOrNext ( 0, 1 );
        }
    );
    act (
        "pageDown",
        "下一页",
        { "PgDown", "Space" },
        [ this ]
        {
            canvas->panOrNext ( 0, 1, true );
        }
    );
    act (
        "pageUp",
        "上一页",
        { "PgUp", "Shift+Space" },
        [ this ]
        {
            canvas->panOrNext ( 0, -1, true );
        }
    );
    auto        sortGroup = new QActionGroup ( this );
    QStringList sortNames{ "文件名", "修改日期", "大小", "类型", "创建日期" };
    for ( int i = 0; i < sortNames.size (); ++i )
    {
        auto a = action (
            sortMenu,
            "sort" + QString::number ( i ),
            sortNames[ i ],
            {},
            [ this, i ]
            {
                sort ( Sort ( i ), prefs.descending );
            }
        );
        a->setCheckable ( true );
        a->setChecked ( prefs.sort == Sort ( i ) );
        sortGroup->addAction ( a );
    }
    sortMenu->addSeparator ();
    set (
        sortMenu,
        "descending",
        "降序",
        {},
        prefs.descending,
        [ this ]
        {
            sort ( prefs.sort, prefs.descending );
        }
    );
    auto groupOptions = [ & ] ( const QString& name, const QString& id, int& preference )
    {
        auto group = new QActionGroup ( this );
        groupMenu->addSection ( name + " 与 JPG / HIF 分组" );
        QStringList options{ "不分组", "查看 " + name, "查看 JPG / HIF" };
        for ( int i = 0; i < options.size (); ++i )
        {
            auto a = action (
                groupMenu,
                id + QString::number ( i ),
                options[ i ],
                {},
                [ this, i, &preference ]
                {
                    preference = i;
                    sort ( prefs.sort, prefs.descending );
                }
            );
            a->setCheckable ( true );
            a->setChecked ( i == preference );
            group->addAction ( a );
        }
    };
    groupOptions ( "RAW", "group", prefs.group );
    groupOptions ( "PSD / CLIP", "artGroup", prefs.artGroup );
    action (
        zoomMenu,
        "zoomIn",
        "放大",
        { "+", "=" },
        [ this ]
        {
            canvas->zoomAt ( 1.2 );
        }
    );
    action (
        zoomMenu,
        "zoomOut",
        "缩小",
        { "-" },
        [ this ]
        {
            canvas->zoomAt ( 1. / 1.2 );
        }
    );
    zoomMenu->addAction ( actions[ "zoomDialog" ] );
    zoomMenu->addSeparator ();
    for ( int percent : { 25, 50, 75, 100, 125, 150, 200, 300, 400, 800 } )
        action (
            zoomMenu,
            QString ( "zoom%1" ).arg ( percent ),
            QString::number ( percent ) + "%",
            {},
            [ this, percent ]
            {
                pickZoom ( percent );
            }
        );
    zoomMenu->addSeparator ();
    set (
        zoomMenu,
        "lockZoom",
        "固定缩放比例",
        { "Ctrl+K" },
        prefs.canvas.lockZoom,
        [ this ]
        {
            canvas->setPrefs ( prefs.canvas );
        }
    );
    auto chooseMode = [ & ] ( Mode modeId, const QString& name, const QStringList& keys )
    {
        auto a = action (
            pictureMenu,
            "mode" + QString::number ( int ( modeId ) ),
            name,
            keys,
            [ this, modeId ]
            {
                mode ( modeId );
            }
        );
        a->setCheckable ( true );
    };
    chooseMode ( Mode::Actual, "原始大小 (100%)", { "0" } );
    chooseMode ( Mode::Fit, "适合窗口", { "9" } );
    chooseMode ( Mode::Width, "适合宽度", { "8" } );
    chooseMode ( Mode::Height, "适合高度", {} );
    chooseMode ( Mode::Pair, "智能双页阅览（左 → 右）", { "7" } );
    chooseMode ( Mode::PairRtl, "智能双页阅览（左 ← 右）", { "6" } );
    chooseMode ( Mode::Scroll, "漫画模式", { "5" } );
    pictureMenu->addSeparator ();
    set (
        pictureMenu,
        "stretch",
        "拉伸小图",
        { "Z" },
        prefs.canvas.stretch,
        [ this ]
        {
            canvas->setPrefs ( prefs.canvas );
        }
    );
    set (
        pictureMenu,
        "cover",
        "第一张以封面处理",
        { "Shift+S" },
        prefs.cover,
        [ this ]
        {
            if ( current >= 0 )
                request ( current, true );
        }
    );
    pictureMenu->addSeparator ();
    auto rotateMenu = pictureMenu->addMenu ( "旋转图像" );
    action (
        rotateMenu,
        "rotateReset",
        "不旋转",
        { "Alt+Up" },
        [ this ]
        {
            rotate ( -effects.turns );
        }
    );
    action (
        rotateMenu,
        "rotateL",
        "逆时针旋转 90°",
        { "Alt+Left", "Shift+R" },
        [ this ]
        {
            rotate ( -1 );
        }
    );
    action (
        rotateMenu,
        "rotateR",
        "顺时针旋转 90°",
        { "Alt+Right", "R" },
        [ this ]
        {
            rotate ( 1 );
        }
    );
    action (
        rotateMenu,
        "rotate180",
        "旋转 180°",
        { "Alt+Down" },
        [ this ]
        {
            rotate ( 2 );
        }
    );
    auto sampling     = pictureMenu->addMenu ( "插值算法" );
    auto samplerGroup = new QActionGroup ( this );
    QStringList
        sampleNames{ "Bilinear 插值（快）", "Bicubic 插值（高品质）", "Lanczos 插值（高品质）", "最近邻（像素画）" };
    for ( int i = 0; i < sampleNames.size (); ++i )
    {
        auto a = action (
            sampling,
            "sample" + QString::number ( i ),
            sampleNames[ i ],
            {},
            [ this, i ]
            {
                prefs.canvas.sampling = Sampling ( i );
                canvas->setPrefs ( prefs.canvas );
            }
        );
        a->setCheckable ( true );
        a->setChecked ( int ( prefs.canvas.sampling ) == i );
        samplerGroup->addAction ( a );
    }
    pictureMenu->addMenu ( effectsMenu );
    auto change = [ & ] ( const QString& id, const QString& text, const QStringList& keys, auto fn )
    {
        auto a = action (
            effectsMenu,
            id,
            text,
            keys,
            [ this, fn ]
            {
                auto e = effects;
                fn ( e );
                changeEffects ( e );
            }
        );
        a->setCheckable ( true );
    };
    action (
        effectsMenu,
        "adjust",
        "亮度 / 对比度 / 饱和度 / 伽玛…",
        { "Ctrl+G" },
        [ this ]
        {
            togglePanel ( 1 );
        }
    );
    change (
        "negative",
        "负片",
        { "Ctrl+I" },
        [] ( Effects& e )
        {
            e.tone.negative = !e.tone.negative;
        }
    );
    change (
        "flip",
        "垂直翻转",
        { "Ctrl+F" },
        [] ( Effects& e )
        {
            e.flip = !e.flip;
        }
    );
    change (
        "mirror",
        "水平翻转",
        { "Ctrl+M" },
        [] ( Effects& e )
        {
            e.mirror = !e.mirror;
        }
    );
    change (
        "gray",
        "灰度",
        { "Ctrl+Y" },
        [] ( Effects& e )
        {
            e.tone.grayscale = !e.tone.grayscale;
        }
    );
    change (
        "sepia",
        "棕褐色",
        { "Ctrl+Shift+S" },
        [] ( Effects& e )
        {
            e.tone.sepia = !e.tone.sepia;
        }
    );
    auto        channels = effectsMenu->addMenu ( "选择 RGB 通道" );
    QStringList channelNames{ "全部通道", "红色 R", "绿色 G", "蓝色 B", "透明度 A" };
    for ( int i = 0; i < 5; ++i )
    {
        auto a = action (
            channels,
            "channel" + QString::number ( i ),
            channelNames[ i ],
            {},
            [ this, i ]
            {
                auto e         = effects;
                e.tone.channel = i;
                changeEffects ( e );
            }
        );
        a->setCheckable ( true );
    }
    effectsMenu->addSeparator ();
    set ( effectsMenu, "rememberEffects", "保留设置", {}, prefs.keepAdjustments );
    action (
        effectsMenu,
        "reset",
        "重置图像效果",
        { "Ctrl+R" },
        [ this ]
        {
            changeEffects ( {} );
        }
    );
    auto filterGroup = new QActionGroup ( this );
    for ( int i = 0; i < 3; ++i )
    {
        auto a = act (
            "filter" + QString::number ( i ),
            QStringList{ "不使用滤镜", "减淡", "减淡 + 锐化" }[ i ],
            { QStringList{ "U", "I", "S" }[ i ] },
            [ this, i ]
            {
                prefs.canvas.filter = i;
                canvas->setPrefs ( prefs.canvas );
                if ( !qApp->activePopupWidget () )
                    notice ( actions[ "filter" + QString::number ( i ) ]->text () );
            }
        );
        a->setCheckable ( true );
        filterGroup->addAction ( a );
    }
    action (
        pictureMenu,
        "transparency",
        "切换透明背景",
        { "Alt+T" },
        [ this ]
        {
            prefs.canvas.alpha = Alpha ( ( int ( prefs.canvas.alpha ) + 1 ) % 4 );
            canvas->setPrefs ( prefs.canvas );
            notice (
                QStringList{ "网格背景", "白色背景", "黑色背景", "使用背景颜色" }.at ( int ( prefs.canvas.alpha ) )
            );
        }
    );
    pictureMenu->addSeparator ();
    add ( pictureMenu, { "exif", "prompts", "strip", "hdr" } );
    action (
        slideMenu,
        "stop",
        "停止放映",
        { "Ctrl+0" },
        [ this ]
        {
            slide ( 0 );
        }
    );
    slideMenu->addSeparator ();
    for ( int i = 1; i <= 9; ++i )
    {
        auto a = action (
            slideMenu,
            QString ( "slide%1" ).arg ( i ),
            QString ( "%1 秒" ).arg ( i ),
            { QString ( "Ctrl+%1" ).arg ( i ) },
            [ this, i ]
            {
                slide ( i );
            }
        );
        a->setCheckable ( true );
    }
    action (
        slideMenu,
        "timer",
        "自定义间隔…",
        {},
        [ this ]
        {
            QInputDialog prompt ( this );
            prompt.setWindowTitle ( "幻灯片放映" );
            prompt.setInputMode ( QInputDialog::IntInput );
            prompt.setLabelText ( "每张图片显示的秒数" );
            prompt.setIntRange ( 1, 3600 );
            prompt.setIntValue ( prefs.slideSeconds );
            if ( runInput ( prompt ) )
                slide ( prompt.intValue () );
        }
    );
    slideMenu->addSeparator ();
    set ( slideMenu, "loop", "循环", {}, prefs.loopSlide );
    set ( slideMenu, "shuffle", "随机", {}, prefs.slideRandom );
    act (
        "slideshow",
        "开始 / 停止幻灯片",
        { "F6" },
        [ this ]
        {
            slide ( slideTimer.isActive () ? 0 : prefs.slideSeconds );
        }
    );
    act (
        "libraryCopy",
        "复制到图片文件夹 1",
        { "Ins" },
        [ this ]
        {
            sendTo ( 0, false );
        }
    );
    act (
        "libraryMove",
        "移动到图片文件夹 1",
        { "Ctrl+Ins" },
        [ this ]
        {
            sendTo ( 0, true );
        }
    );
    set (
        nullptr,
        "frameToggle",
        "显示主窗口边框",
        {},
        prefs.showBorder,
        [ this ]
        {
            applyBorder ();
        }
    );
    prepareExtraActions ();
    add (
        editMenu,
        { "copy",
            "paste",
            "copyInfo",
            "copyPath",
            "",
            "convert",
            "saveAs",
            "saveScaled",
            "crop",
            "adjust",
            "rename",
            "delete" }
    );
    filePopup ();
    add ( contextMenu, { "open", "folder", "select" } );
    contextMenu->addMenu ( recentMenu );
    contextMenu->addMenu ( navMenu );
    contextMenu->addMenu ( sortMenu );
    contextMenu->addSeparator ();
    contextMenu->addMenu ( pictureMenu );
    contextMenu->addMenu ( zoomMenu );
    contextMenu->addMenu ( slideMenu );
    contextMenu->addMenu ( bookmarkMenu );
    contextMenu->addMenu ( copyMenu );
    contextMenu->addMenu ( groupMenu );
    contextMenu->addMenu ( editMenu );
    add ( contextMenu, { "exif", "prompts", "window", "alwaysTop", "", "copy", "paste", "convert", "settings" } );
    contextMenu->addMenu ( helpMenu );
    add ( contextMenu, { "closeFile", "quit" } );
    for ( auto m : { fileMenu, contextMenu, pictureMenu, slideMenu, effectsMenu, zoomMenu, editMenu } )
        connect ( m, &QMenu::aboutToShow, this, &Window::refreshActions );
}
void Window::prepareExtraActions ()
{
    // These commands are opt-in. The shortcut editor and imported profiles
    // use the same QAction list; no key is intercepted outside that list.
    auto bind = [ this ] ( QString id, QString label, const std::function<void ()>& run )
    {
        act ( id, label, {}, run );
    };
    bind (
        "gps",
        "在地图上查看拍摄位置…",
        [ this ]
        {
            openMap ();
        }
    );
    bind (
        "deletePermanent",
        "永久删除文件…",
        [ this ]
        {
            deletePermanent ();
        }
    );
    bind (
        "saveScaled",
        "按当前缩放比例另存为…",
        [ this ]
        {
            saveAs ( true );
        }
    );
    for ( auto id : { "frameToggle", "gps", "deletePermanent", "saveScaled" } )
        actions[ id ]->setAutoRepeat ( false );
    pictureMenu->addAction ( actions[ "gps" ] );
    bind (
        "clone",
        "在新窗口中打开当前图集",
        [ this ]
        {
            cloneWindow ();
        }
    );
    bind (
        "frameFirst",
        "第一帧 / 文档首页",
        [ this ]
        {
            seekFrame ( 0 );
        }
    );
    bind (
        "frameLast",
        "最后一帧 / 文档末页",
        [ this ]
        {
            seekFrame ( photo.frames - 1 );
        }
    );
    bind (
        "singlePrev",
        "向前翻一张",
        [ this ]
        {
            turn ( -1, true );
        }
    );
    bind (
        "singleNext",
        "向后翻一张",
        [ this ]
        {
            turn ( 1, true );
        }
    );
    bind (
        "swapPair",
        "切换双页阅读方向",
        [ this ]
        {
            if ( prefs.mode == Mode::Pair || prefs.mode == Mode::PairRtl )
                mode ( prefs.mode == Mode::Pair ? Mode::PairRtl : Mode::Pair );
        }
    );
    auto orient = [ this, bind ] ( const QString& id, const QString& name, int turns )
    {
        bind (
            id,
            name,
            [ this, turns ]
            {
                if ( effects.turns != turns )
                    rotate ( turns - effects.turns );
            }
        );
    };
    orient ( "orientLeft", "设为逆时针 90°", 3 );
    orient ( "orientRight", "设为顺时针 90°", 1 );
    orient ( "orientDown", "设为倒置", 2 );
    bind (
        "zoomStepIn",
        "放大一个百分点",
        [ this ]
        {
            canvas->zoomStep ( 1 );
        }
    );
    bind (
        "zoomStepOut",
        "缩小一个百分点",
        [ this ]
        {
            canvas->zoomStep ( -1 );
        }
    );
    bind (
        "zoomReset",
        "恢复当前查看模式的缩放",
        [ this ]
        {
            canvas->setMode ( prefs.mode );
        }
    );
    bind (
        "fitWindow",
        "按图片尺寸调整窗口",
        [ this ]
        {
            if ( !loaded () || isFullScreen () || !screen () )
                return;
            if ( isMaximized () )
                showNormal ();
            const auto area  = screen ()->availableGeometry ();
            const auto image = canvas->displayed ().size () / canvas->devicePixelRatioF ();
            const auto outer =
                ( image + ( size () - canvas->size () ) ).boundedTo ( area.size () ).expandedTo ( minimumSize () );
            QRect box ( {}, outer );
            box.moveCenter ( geometry ().center () );
            box.moveLeft (
                qBound ( area.left (), box.left (), qMax ( area.left (), area.right () - outer.width () + 1 ) )
            );
            box.moveTop (
                qBound ( area.top (), box.top (), qMax ( area.top (), area.bottom () - outer.height () + 1 ) )
            );
            setGeometry ( box );
        }
    );
    bind (
        "panCenter",
        "移动到画面中心",
        [ this ]
        {
            canvas->panTo ( Qt::AlignCenter );
        }
    );
    bind (
        "panTopLeft",
        "移动到左上角",
        [ this ]
        {
            canvas->panTo ( Qt::AlignLeft | Qt::AlignTop );
        }
    );
    bind (
        "panTopRight",
        "移动到右上角",
        [ this ]
        {
            canvas->panTo ( Qt::AlignRight | Qt::AlignTop );
        }
    );
    bind (
        "panBottomLeft",
        "移动到左下角",
        [ this ]
        {
            canvas->panTo ( Qt::AlignLeft | Qt::AlignBottom );
        }
    );
    bind (
        "panBottomRight",
        "移动到右下角",
        [ this ]
        {
            canvas->panTo ( Qt::AlignRight | Qt::AlignBottom );
        }
    );
    bind (
        "copyScaled",
        "按当前缩放比例复制图片",
        [ this ]
        {
            copyImage ( true );
        }
    );
    bind (
        "copyFile",
        "复制图片文件",
        [ this ]
        {
            if ( !loaded () )
                return;
            const auto& entry = entries.at ( current );
            if ( entry.clipboard () || entry.inArchive () || !QFileInfo ( entry.path ).isFile () )
            {
                notice ( "仅支持复制磁盘上的图片文件" );
                return;
            }
            auto data = new QMimeData;
            data->setUrls ( { QUrl::fromLocalFile ( entry.path ) } );
            qApp->clipboard ()->setMimeData ( data );
            notice ( "已复制图片文件" );
        }
    );
    bind (
        "lastBookmark",
        "打开最新书签",
        [ this ]
        {
            if ( favorites.isEmpty () )
                notice ( "还没有书签" );
            else
                openSaved ( favorites.first () );
        }
    );
    bind (
        "filePopup",
        "文件菜单",
        [ this ]
        {
            fileMenu->popup ( mapToGlobal ( rect ().center () ) );
        }
    );
    bind (
        "groupPopup",
        "分组菜单",
        [ this ]
        {
            groupMenu->popup ( mapToGlobal ( rect ().center () ) );
        }
    );
    bind (
        "libraryPopup",
        "图片文件夹菜单",
        [ this ]
        {
            copyMenu->popup ( mapToGlobal ( rect ().center () ) );
        }
    );
    for ( int slot = 2; slot <= 4; ++slot )
        bind (
            QString ( "libraryCopy%1" ).arg ( slot ),
            QString ( "复制到图片文件夹 %1" ).arg ( slot ),
            [ this, slot ]
            {
                if ( slot > prefs.photoFolders.size () )
                    notice ( QString ( "请先在设置中添加图片文件夹 %1" ).arg ( slot ) );
                else
                    sendTo ( slot - 1, false );
            }
        );
}
void Window::refreshActions ()
{
    if ( actions.isEmpty () )
        return;
    bool has = current >= 0 && current < entries.size (), valid = loaded ();
    bool disk    = has && !entries.at ( current ).clipboard ();
    bool regular = disk && !entries.at ( current ).inArchive ();
    for ( auto id : { "rename", "delete", "editor" } )
        actions[ id ]->setEnabled ( regular && !busy );
    for ( auto id : { "gps", "deletePermanent" } )
        actions[ id ]->setEnabled ( regular && valid );
    actions[ "wallpaper" ]->setEnabled ( valid );
    actions[ "prompts" ]->setEnabled ( valid );
    for ( int i = 0; i < 3; ++i )
        actions[ "filter" + QString::number ( i ) ]->setChecked ( prefs.canvas.filter == i );
    for ( auto id : { "reveal", "bookmark", "bookmarkFolder", "copyPath" } )
        actions[ id ]->setEnabled ( disk );
    for (
        auto id :
        { "print",
            "saveAs",
            "saveScaled",
            "convert",
            "copy",
            "copyInfo",
            "crop",
            "adjust",
            "exif",
            "gray",
            "sepia",
            "negative",
            "mirror",
            "flip",
            "rotateL",
            "rotateR",
            "rotateReset",
            "rotate180" }
    )
        actions[ id ]->setEnabled ( valid );
    for ( auto id : { "closeFile", "strip", "timer", "slideshow" } )
        actions[ id ]->setEnabled ( has );
    for ( int i = 1; i <= 9; ++i )
    {
        auto item = actions[ QString ( "slide%1" ).arg ( i ) ];
        item->setEnabled ( has );
        item->setChecked ( slideTimer.isActive () && prefs.slideSeconds == i );
    }
    for ( int i = 0; i <= int ( Mode::Scroll ); ++i )
        actions[ QString ( "mode%1" ).arg ( i ) ]->setChecked ( int ( prefs.mode ) == i );
    for ( int i = 0; i < 5; ++i )
        actions[ QString ( "channel%1" ).arg ( i ) ]->setChecked ( effects.tone.channel == i );
    actions[ "stop" ]->setEnabled ( slideTimer.isActive () );
    actions[ "strip" ]->setChecked ( prefs.strip );
    actions[ "frameToggle" ]->setChecked ( prefs.showBorder );
    actions[ "exif" ]->setChecked ( exif->isVisible () );
    actions[ "alwaysTop" ]->setChecked ( windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) );
    actions[ "negative" ]->setChecked ( effects.tone.negative );
    actions[ "gray" ]->setChecked ( effects.tone.grayscale );
    actions[ "sepia" ]->setChecked ( effects.tone.sepia );
    actions[ "flip" ]->setChecked ( effects.flip );
    actions[ "mirror" ]->setChecked ( effects.mirror );
    actions[ "cover" ]->setChecked ( prefs.cover );
    actions[ "stretch" ]->setChecked ( prefs.canvas.stretch );
    actions[ "lockZoom" ]->setChecked ( prefs.canvas.lockZoom );
    actions[ "rememberEffects" ]->setChecked ( prefs.keepAdjustments );
    actions[ "loop" ]->setChecked ( prefs.loopSlide );
    actions[ "shuffle" ]->setChecked ( prefs.slideRandom );
}
void Window::keyEscape ()
{
    if ( canvas->cropping () )
        canvas->setCropping ( false );
    else if ( panel->isVisible () )
    {
        panel->hide ();
        rearrange ();
        canvas->setFocus ();
    }
    else if ( exif->isVisible () )
        toggleInfo ();
    else if ( slideTimer.isActive () )
        slide ( 0 );
    else if ( isFullScreen () )
        fullscreen ();
    else if ( prefs.escapeQuit )
        close ();
    else
        closeFile ();
}
void Window::showZoom ()
{
    if ( !loaded () )
        return;
    QInputDialog prompt ( this );
    prompt.setWindowTitle ( "缩放" );
    prompt.setInputMode ( QInputDialog::DoubleInput );
    prompt.setLabelText ( "缩放比例 (%)" );
    prompt.setDoubleDecimals ( 2 );
    prompt.setDoubleRange ( .01, 6400 );
    prompt.setDoubleValue ( canvas->zoom () * 100 );
    if ( runInput ( prompt ) )
        canvas->actual ( prompt.doubleValue () * .01 );
}
void Window::pickZoom ( int value )
{
    if ( loaded () )
        canvas->actual ( value * .01 );
}
void Window::toggleStrip ()
{
    prefs.strip = !prefs.strip;
    rearrange ();
    refreshActions ();
}
void Window::togglePanel ( int page )
{
    if ( !loaded () )
        return;
    if ( panel->isVisible () && panel->page () == page )
        panel->hide ();
    else
    {
        panel->select ( page );
        panel->show ();
        panel->setEffects ( effects );
        updateDetails ();
    }
    rearrange ();
    refreshActions ();
    canvas->setFocus ();
}
void Window::startCrop ()
{
    if ( !loaded () || rendering )
        return;
    if ( originals.size () > 1 )
    {
        notice ( "请先切换到单页模式" );
        return;
    }
    if ( movie && movie->state () == QMovie::Running )
        toggleMovie ();
    canvas->setCropping ( !canvas->cropping () );
}
QImage Window::scaledImage ( const QImage& image )
{
    const auto size = ( image.size () * canvas->zoom () ).expandedTo ( { 1, 1 } );
    if ( size == image.size () )
        return image;
    const auto pixels = qint64 ( size.width () ) * size.height ();
    if ( pixels > 256LL * 1024 * 1024 / qMax ( 4, image.depth () / 8 ) )
    {
        notice ( "缩放后的图片过大，请先缩小" );
        return {};
    }
    const auto& p = prefs.canvas;
    QImage      result;
    if ( pixels <= 12LL * 1024 * 1024 && p.filter )
        result = resamplePhoto ( image, size, int ( p.sampling ), p.filter == 2 ? p.sharpness : 0 );
    else
        result = image.scaled (
            size,
            Qt::IgnoreAspectRatio,
            p.filter && p.sampling != Sampling::Pixel ? Qt::SmoothTransformation : Qt::FastTransformation
        );
    if ( result.isNull () )
        notice ( "可用内存不足，无法缩放图片" );
    return result;
}
void Window::copyImage ( bool scaled )
{
    if ( !loaded () || rendering )
        return;
    auto image = canvas->displayed ();
    if ( canvas->cropping () && !canvas->selection ().isEmpty () )
        image = image.copy ( canvas->selection () );
    if ( scaled )
    {
        image = scaledImage ( image );
        if ( image.isNull () )
            return;
    }
    if ( image.isNull () )
    {
        notice ( "可用内存不足，未复制图片" );
        return;
    }
    qApp->clipboard ()->setImage ( image );
    notice ( "已复制到剪贴板" );
}
void Window::copyInfo ()
{
    if ( !loaded () )
        return;
    panel->setInfo ( entries.at ( current ), photo, canvas->displayed () );
    qApp->clipboard ()->setText ( panel->information () );
    notice ( "已复制图片信息" );
}
void Window::saveAs ( bool scaled )
{
    if ( !loaded () )
        return;
    if ( rendering )
    {
        notice ( "图像正在处理，请稍后再试" );
        return;
    }
    auto image = canvas->displayed ();
    if ( canvas->cropping () )
    {
        if ( canvas->selection ().isEmpty () )
        {
            notice ( "请先框选要保存的区域" );
            return;
        }
        image = image.copy ( canvas->selection () );
    }
    if ( scaled )
    {
        image = scaledImage ( image );
        if ( image.isNull () )
            return;
    }
    QStringList filters;
    for ( auto fmt : writeFormats () )
        filters << QString ( "%1 (*.%2)" ).arg ( fmt.toUpper (), fmt );
    const auto original = photo.format + " 原值 · 32 位浮点 TIFF（不应用编辑） (*.tif *.tiff)";
    if ( photo.floatChannels && !scaled && !canvas->cropping () )
        filters << original;
    QString selected = filters.value ( 0 );
    auto    dest =
        browseDir.isEmpty () ? QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation ) : browseDir;
    auto stem = validatedStem ( QFileInfo ( fileLabel () ).completeBaseName () )
              + ( scaled                ? "-缩放"
                  : canvas->cropping () ? "-裁剪"
                                        : "-副本" );
    auto path = QFileDialog::getSaveFileName (
        this,
        scaled ? QString ( "按当前缩放比例另存为 · %1 × %2" ).arg ( image.width () ).arg ( image.height () )
               : QString ( "另存为" ),
        QDir ( dest ).absoluteFilePath ( stem ),
        filters.join ( ";;" ),
        &selected,
        QFileDialog::DontConfirmOverwrite
    );
    if ( path.isEmpty () )
        return;
    QString fmt = QFileInfo ( path ).suffix ().toLower ();
    if ( fmt == "jpeg" )
        fmt = "jpg";
    const bool raw = selected == original;
    if ( raw )
    {
        if ( fmt != "tif" && fmt != "tiff" )
            path += ".tif";
    }
    else if ( !writeFormats ().contains ( fmt ) )
    {
        fmt = selected.section ( ' ', 0, 0 ).toLower ();
        path += "." + fmt;
    }
    if ( QFileInfo::exists ( path )
         && QMessageBox::question (
                this,
                "另存为",
                "目标文件已存在，确认替换？",
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No
            ) != QMessageBox::Yes )
        return;
    auto error = raw ? saveFloatTiff ( entries[ current ], path ) : saveImage ( image, path, fmt.toLatin1 (), 94 );
    if ( error.isEmpty () )
    {
        canvas->setCropping ( false );
        notice ( "已保存  " + QFileInfo ( path ).fileName () );
    }
    else
        QMessageBox::warning ( this, "无法保存", error );
}
void Window::print ()
{
    if ( !loaded () || rendering )
        return;
    auto image = canvas->displayed ();
    if ( canvas->cropping () && !canvas->selection ().isEmpty () )
        image = image.copy ( canvas->selection () );
    QPrinter printer ( QPrinter::HighResolution );
    printer.setDocName ( fileLabel () );
    printer.setPageOrientation ( image.width () > image.height () ? QPageLayout::Landscape : QPageLayout::Portrait );
    QPrintDialog dialog ( &printer, this );
    if ( dialog.exec () != QDialog::Accepted )
        return;
    QPainter painter ( &printer );
    if ( !painter.isActive () )
    {
        notice ( "无法打开打印机" );
        return;
    }
    auto  page = painter.viewport ();
    auto  size = image.size ().scaled ( page.size (), Qt::KeepAspectRatio );
    QRect box ( QPoint (), size );
    box.moveCenter ( page.center () );
    painter.setRenderHint ( QPainter::SmoothPixmapTransform );
    painter.drawImage ( box, image );
}
void Window::reveal ()
{
    if ( current < 0 || entries[ current ].clipboard () )
        return;
    auto path = entries[ current ].path;
#ifdef Q_OS_WIN
    const auto explorer = qEnvironmentVariable ( "WINDIR" ) + "/explorer.exe";
    if ( QProcess::startDetached ( explorer, { "/select,", QDir::toNativeSeparators ( path ) } ) )
        return;
#endif
    QDesktopServices::openUrl ( QUrl::fromLocalFile ( QFileInfo ( path ).absolutePath () ) );
}
void Window::rename ()
{
    if ( current < 0 || entries[ current ].clipboard () || entries[ current ].inArchive () )
        return;
    auto         before = entries[ current ];
    QInputDialog prompt ( this );
    prompt.setWindowTitle ( "重命名" );
    prompt.setLabelText ( "文件名" );
    prompt.setTextValue ( before.label () );
    if ( !runInput ( prompt ) )
        return;
    const auto name = prompt.textValue ().trimmed ();
    if ( name == before.label () )
        return;
    if ( name.isEmpty () || validatedStem ( name ) != name || !supported ( name ) )
    {
        notice ( "请输入有效的图片文件名及扩展名" );
        return;
    }
    auto path = QFileInfo ( before.path ).dir ().absoluteFilePath ( name );
    stopMovie ();
    if ( !QFile::rename ( before.path, path ) )
    {
        notice ( "重命名失败，请检查文件名、目录权限或文件占用" );
        startMovie ();
        return;
    }
    QFileInfo info ( path );
    Entry     next{ info.absoluteFilePath (), {}, info.size (), info.lastModified (), {} };
    for ( auto& e : ungrouped )
        if ( e.key () == before.key () )
            e = next;
    entries[ current ] = next;
    sort ( prefs.sort, prefs.descending );
}
namespace
{
struct LocalPhoto
{
    quint64 volume, file;
    bool    operator== ( const LocalPhoto& ) const = default;
};

// Never use the archive's path, a link, or a network path for either command.
// Reopen and compare the file identity after the modal confirmation.
std::optional<LocalPhoto> localPhoto ( const Entry& entry, const LocalPhoto* remove = nullptr )
{
    const auto path = QDir::fromNativeSeparators ( entry.path );
    if ( entry.clipboard () || entry.inArchive () || !QDir::isAbsolutePath ( path ) || path.startsWith ( "//" )
         || !supported ( path ) || archiveFile ( path ) )
        return {};
#ifdef Q_OS_WIN
    if ( path.size () < 4 || path.mid ( 1, 2 ) != ":/" || path.indexOf ( ':', 2 ) >= 0 )
        return {};
    const auto root  = QDir::toNativeSeparators ( path.left ( 3 ) ).toStdWString ();
    const auto drive = GetDriveTypeW ( root.c_str () );
    if ( drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK )
        return {};
#else
    const auto device = QStorageInfo ( path ).device ();
    if ( !device.startsWith ( "/dev/" ) && device != "tmpfs" && device != "overlay" )
        return {};
#endif
    const QFileInfo info ( path );
    if ( !info.isFile () || info.isSymLink () || info.size () != entry.bytes || info.lastModified () != entry.modified )
        return {};
#ifdef Q_OS_WIN
    const auto   native = QDir::toNativeSeparators ( path ).toStdWString ();
    const HANDLE h      = CreateFileW (
        native.c_str (),
        FILE_READ_ATTRIBUTES | ( remove ? DELETE : 0 ),
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr
    );
    if ( h == INVALID_HANDLE_VALUE )
        return {};
    const auto close = qScopeGuard (
        [ h ]
        {
            CloseHandle ( h );
        }
    );
    BY_HANDLE_FILE_INFORMATION file{};
    if ( GetFileType ( h ) != FILE_TYPE_DISK || !GetFileInformationByHandle ( h, &file )
         || ( file.dwFileAttributes
              & ( FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM ) ) )
        return {};
    const LocalPhoto id{ file.dwVolumeSerialNumber, quint64 ( file.nFileIndexHigh ) << 32 | file.nFileIndexLow };
    if ( remove )
    {
        FILE_DISPOSITION_INFO disposition{ TRUE };
        if ( *remove != id
             || !SetFileInformationByHandle ( h, FileDispositionInfo, &disposition, sizeof ( disposition ) ) )
            return {};
    }
#else
    struct stat file{};
    if ( lstat ( QFile::encodeName ( path ).constData (), &file ) != 0 || !S_ISREG ( file.st_mode ) )
        return {};
    const LocalPhoto id{ quint64 ( file.st_dev ), quint64 ( file.st_ino ) };
    if ( remove && ( *remove != id || !QFile::remove ( path ) ) )
        return {};
#endif
    return id;
}

bool confirmPhotoAction ( QWidget* parent, bool deleting, const QString& detail )
{
    QMessageBox box (
        deleting ? QMessageBox::Warning : QMessageBox::Question,
        deleting ? "永久删除文件" : "查看拍摄位置",
        deleting ? "要永久删除这张图片吗？文件将跳过回收站，无法撤销。"
                 : "要在浏览器中打开 Google 地图吗？仅向地图发送以下坐标，不上传照片。",
        QMessageBox::Cancel,
        parent
    );
    box.setObjectName ( deleting ? "confirmPermanentDelete" : "confirmMap" );
    box.setTextFormat ( Qt::PlainText );
    box.setInformativeText ( detail );
    auto accept = box.addButton (
        deleting ? "永久删除" : "打开地图",
        deleting ? QMessageBox::DestructiveRole : QMessageBox::AcceptRole
    );
    accept->setAutoDefault ( false );
    box.setDefaultButton ( QMessageBox::Cancel );
    box.setEscapeButton ( QMessageBox::Cancel );
    box.exec ();
    return box.clickedButton () == accept;
}
} // namespace
void Window::openMap ()
{
    if ( !loaded () )
        return;
    const auto entry = entries.at ( current );
    const auto file  = localPhoto ( entry );
    if ( !file )
        return notice ( "仅支持未更改的本地图片" );
    auto coordinates = exifCoordinates ( photo.exif );
    if ( photo.exif.isEmpty () )
    {
        // TIFF / RAW may carry the directory in the source itself.
        QFile source ( entry.path );
        if ( source.open ( QIODevice::ReadOnly ) )
            coordinates = exifCoordinates ( source.read ( 512 * 1024 ) );
    }
    if ( coordinates.isEmpty () )
        return notice ( "这张图片没有有效的 EXIF 拍摄位置" );
    if ( !confirmPhotoAction ( this, false, coordinates ) )
        return;
    if ( !loaded () || entries.at ( current ).key () != entry.key () || localPhoto ( entry ) != file )
        return notice ( "图片已更改，未打开地图" );
    const auto url = QUrl::fromEncoded (
        "https://www.google.com/maps/search/?api=1&query=" + QUrl::toPercentEncoding ( coordinates )
    );
    if ( !QDesktopServices::openUrl ( url ) )
        notice ( "无法打开浏览器" );
}
void Window::deletePermanent ()
{
    if ( !loaded () )
        return;
    const auto entry = entries.at ( current );
    const auto file  = localPhoto ( entry );
    if ( !file )
        return notice ( "仅可永久删除未更改的本地图片" );
    if ( !confirmPhotoAction ( this, true, QDir::toNativeSeparators ( entry.path ) ) )
        return;
    if ( !loaded () || entries.at ( current ).key () != entry.key () )
        return notice ( "当前图片已更改，未删除文件" );
    stopMovie ();
    if ( !localPhoto ( entry, &*file ) )
    {
        notice ( "文件已更改或无法删除，原文件已保留" );
        startMovie ();
        return;
    }
    removeCurrent ();
}
void Window::trash ()
{
    if ( current < 0 || entries[ current ].clipboard () || entries[ current ].inArchive () )
        return;
    auto entry = entries[ current ];
    if ( prefs.confirmDelete
         && QMessageBox::question (
                this,
                "删除图片",
                QString ( "将“%1”移至回收站？" ).arg ( entry.label () ),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No
            ) != QMessageBox::Yes )
        return;
    stopMovie ();
    if ( !QFile::moveToTrash ( entry.path ) )
    {
        notice ( "无法移至回收站，原文件已保留" );
        startMovie ();
        return;
    }
    removeCurrent ();
}
void Window::removeCurrent ()
{
    auto key = entries[ current ].key ();
    ungrouped.removeIf (
        [ & ] ( const Entry& e )
        {
            return e.key () == key;
        }
    );
    applyGrouping ();
    strip->populate ( entries );
    if ( entries.isEmpty () )
        closeFile ();
    else
        navigate ( qMin ( current, int ( entries.size () - 1 ) ) );
}
void Window::refreshPhotoFolders ()
{
    copyMenu->clear ();
    copyMenu->addAction ( actions[ "libraryCopy" ] );
    copyMenu->addAction ( actions[ "libraryMove" ] );
    copyMenu->addSeparator ();
    for ( int i = 0; i < prefs.photoFolders.size (); ++i )
    {
        auto path = prefs.photoFolders[ i ];
        auto m    = copyMenu->addMenu ( QString ( "%1    %2" )
                .arg ( i + 1 )
                .arg ( fontMetrics ().elidedText ( QDir::toNativeSeparators ( path ), Qt::ElideMiddle, 290 ) ) );
        connect (
            m->addAction ( "复制到此文件夹" ),
            &QAction::triggered,
            this,
            [ this, i ]
            {
                sendTo ( i, false );
            }
        );
        connect (
            m->addAction ( "移动到此文件夹" ),
            &QAction::triggered,
            this,
            [ this, i ]
            {
                sendTo ( i, true );
            }
        );
        connect (
            m->addAction ( "打开文件夹" ),
            &QAction::triggered,
            this,
            [ path ]
            {
                QDesktopServices::openUrl ( QUrl::fromLocalFile ( path ) );
            }
        );
        connect (
            m->addAction ( "更改路径…" ),
            &QAction::triggered,
            this,
            [ this, i ]
            {
                chooseLibrary ( i );
            }
        );
        connect (
            m->addAction ( "移除此条目" ),
            &QAction::triggered,
            this,
            [ this, i ]
            {
                prefs.photoFolders.removeAt ( i );
            }
        );
    }
    if ( prefs.photoFolders.size () < 20 )
        connect (
            copyMenu->addAction ( "添加图片文件夹…" ),
            &QAction::triggered,
            this,
            [ this ]
            {
                chooseLibrary ( int ( prefs.photoFolders.size () ) );
            }
        );
}
void Window::chooseLibrary ( int index )
{
    auto dir =
        QFileDialog::getExistingDirectory ( this, "选择图片文件夹", prefs.photoFolders.value ( index, browseDir ) );
    if ( dir.isEmpty () )
        return;
    if ( index < prefs.photoFolders.size () )
        prefs.photoFolders[ index ] = dir;
    else if ( prefs.photoFolders.size () < 20 )
        prefs.photoFolders.append ( dir );
}
void Window::sendTo ( int index, bool move )
{
    if ( !loaded () || index < 0 )
        return;
    auto entry = entries[ current ];
    if ( move && ( entry.inArchive () || entry.clipboard () ) )
    {
        notice ( "仅支持移动普通图片文件" );
        return;
    }
    if ( index >= prefs.photoFolders.size () )
        chooseLibrary ( index );
    if ( index >= prefs.photoFolders.size () )
        return;
    auto folder = QDir ( prefs.photoFolders[ index ] );
    auto target = folder.absoluteFilePath ( entry.label () );
    if ( entry.inArchive () || entry.clipboard () )
    {
        Conversion o;
        o.destination = folder.absolutePath ();
        o.format      = "png";
        auto result   = convertOne ( entry, o );
        notice ( result.error.isEmpty () ? "已另存为 PNG" : result.error );
        return;
    }
    if ( QFileInfo::exists ( target ) )
    {
        notice ( "目标中已有同名文件" );
        return;
    }
    if ( move
         && QMessageBox::question (
                this,
                "移动图片",
                QString ( "移动至 %1 ？" ).arg ( QDir::toNativeSeparators ( target ) ),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No
            ) != QMessageBox::Yes )
        return;
    if ( move )
        stopMovie ();
    bool ok = move ? QFile::rename ( entry.path, target ) : QFile::copy ( entry.path, target );
    if ( ok && move )
        removeCurrent ();
    else if ( !ok && move )
        startMovie ();
    notice ( ok ? ( move ? "已移动图片" : "已复制图片" ) : "操作失败，原文件已保留" );
}
} // namespace view
