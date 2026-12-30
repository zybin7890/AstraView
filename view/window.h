#pragma once
#include "canvas.h"
#include "operations.h"

#include <functional>
#include <QCache>
#include <QHash>
#include <QMainWindow>
#include <QMutex>
#include <QSettings>
#include <QThreadPool>

class QAction;
class QBuffer;
class QLabel;
class QMenu;
class QMovie;
class QPushButton;
class QSlider;
class QToolButton;

namespace view
{
class MonitorProfile;
class Thumbnails;
class Filmstrip;
class Panel;
class InfoOverlay;

struct Storage
{
    explicit Storage ( const QString& applicationDir );
    QString config, localData, instance;
    bool    portable = false;
    bool    prepare () const;
};
const Storage& appStorage ();

struct Preferences
{
    ViewPrefs   canvas;
    Sort        sort       = Sort::Name;
    Mode        mode       = Mode::Fit;
    bool        descending = false, cover = true, recurse = false, color = true, preload = true;
    bool        followMonitor   = false;
    bool        archivePosition = true, keepAdjustments = false, remember = true, escapeQuit = true;
    bool        confirmDelete = true, snap = true, singleInstance = false, pinned = false;
    bool        checkUpdates = false, previewUpdates = false;
    bool        menuEdit = true, menuGroup = true, menuBookmark = true, menuNav = true, menuSlideshow = true;
    bool        lockTop = false, lockBottom = false, strip = false, miniTitle = false;
    bool        animationInfo = true, hints = true, autoRotate = true, rememberWindow = true;
    int         slideSeconds = 3, lastAction = 2, lastArchive = 1;
    bool        slideRandom = false, loopSlide = true, showBorder = true;
    int         group = 0, artGroup = 0, uiFont = 14, theme = 0;
    QStringList photoFolders;
};

class Window final : public QMainWindow
{
    Q_OBJECT
public:
    explicit Window ( const QString& config = {}, QWidget* parent = nullptr );
    ~Window () override;
    void open ( const QStringList& paths, const QString& member = {} );
    void openMemory ( const QImage& );
    bool loaded () const
    {
        return !busy && current >= 0 && !photo.image.isNull ();
    }
    int pageIndex () const
    {
        return current;
    }
    int pageCount () const
    {
        return int ( entries.size () );
    }
    QString fileLabel () const;
    void    navigate ( int index );
    void    mode ( Mode );
    void    slide ( int seconds );
    void    rearrange ();
    Canvas* surface () const
    {
        return canvas;
    }
signals:
    void displayed ( int index );
    void startFailed ( QString error );

protected:
    void closeEvent ( QCloseEvent* ) override;
    void dragEnterEvent ( QDragEnterEvent* ) override;
    void dropEvent ( QDropEvent* ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void changeEvent ( QEvent* ) override;
    bool eventFilter ( QObject*, QEvent* ) override;
#ifdef Q_OS_WIN
    bool nativeEvent ( const QByteArray& type, void* message, qintptr* result ) override;
#endif
private:
    friend class WorkflowTest;
    QSettings              settings;
    Preferences            prefs;
    QThreadPool            readers;
    QMutex                 cacheGuard;
    QCache<QString, Photo> cache{ 192 * 1024 };
    Cancel                 catalogToken, decodeToken, effectToken, preloadToken;
    QList<Entry>           entries, ungrouped;
    int                    current = -1;
    Photo                  photo;
    QList<QImage>          originals;
    Effects                effects;
    bool                   busy = false, rendering = false, switching = false, wasMax = false;
    bool                   pausedForEditing = false;
    int                    shownCount       = 1;
    QStringList            recent, favorites, archiveKeys;
    QStringList            openedPaths;
    QString                browseDir;
    QList<int>             randomTrail;
    QTimer                 slideTimer, chromeTimer, editTimer, busyTimer;
    QMovie*                movie       = nullptr;
    QBuffer*               movieBuffer = nullptr;
    Thumbnails*            thumbs      = nullptr;
    Canvas*                canvas      = nullptr;
#ifdef Q_OS_WIN
    MonitorProfile* monitor = nullptr;
#endif
    Filmstrip*   strip = nullptr;
    Panel*       panel = nullptr;
    InfoOverlay* exif  = nullptr;
    QWidget *    sheet = nullptr, *top = nullptr, *bottom = nullptr, *caption = nullptr, *commands = nullptr,
            *animBar       = nullptr;
    QWidget*     startPanel = nullptr;
    QLabel*      sizeText = nullptr;
    QLabel *     fileTitle = nullptr, *tinyTitle = nullptr, *ratioText = nullptr, *frameText = nullptr;
    QPushButton *zoomControl = nullptr, *indexControl = nullptr;
    QSlider *    pageSlider = nullptr, *frameSlider = nullptr;
    QToolButton *playFrame = nullptr, *pinTop = nullptr, *pinBottom = nullptr, *full = nullptr,
                *maximizeButton = nullptr;
    QToolButton *turnLeft = nullptr, *turnRight = nullptr;
    QMenu *      fileMenu = nullptr, *contextMenu = nullptr, *zoomMenu = nullptr, *pictureMenu = nullptr,
          *groupMenu = nullptr, *bookmarkMenu = nullptr, *copyMenu = nullptr, *slideMenu = nullptr, *sortMenu = nullptr,
          *navMenu = nullptr, *recentMenu = nullptr, *effectsMenu = nullptr, *editMenu = nullptr, *helpMenu = nullptr;
    QHash<QString, QAction*> actions;
    bool                     topVisible = true, bottomVisible = false;
    bool                     showControls = true, showCaption = true;
    void                     prepareChrome ();
    void                     prepareActions ();
    void                     prepareExtraActions ();
    void                     refreshBars ();
    void                     refreshActions ();
    void                     popBar ( bool upper, bool lower );
    void                     hideTransient ();
    void                     fullscreen ();
    void                     setPinned ( bool );
    void                     toggleStrip ();
    void                     togglePanel ( int page );
    void                     motion ( const QPoint& pos );
    void                     popup ( const QPoint& );
    void                     loadSettings ();
    void                     saveSettings ();
    void                     loadShortcuts ();
    void                     options ();
    void                     displayPopup ();
    void                     filePopup ();
    static QIcon             modeIcon ( Mode mode, bool chosen );
    void                     openEditor ();
    void                     wallpaper ();
    void                     shortcutGuide ();
    void                     hdrInfo ();
    void                     showBookmarks ();
    void                     refreshBookmarks ();
    void                     refreshPhotoFolders ();
    void                     refreshRecent ();
    void                     addBookmark ( bool folder );
    void                     rememberPosition ();
    void                     addRecent ( const Entry& );
    void                     openSaved ( const QString& );
    void                     chooseFile ();
    void                     chooseFolder ();
    void                     paste ();
    void                     selectPage ();
    void                     copyImage ( bool scaled = false );
    QImage                   scaledImage ( const QImage& image );
    void                     openMap ();
    void                     applyBorder ();
    void                     cloneWindow ();
    void                     copyInfo ();
    void                     showPrompts ();
    void                     sendTo ( int index, bool move );
    void                     chooseLibrary ( int );
    void                     saveAs ( bool scaled = false );
    void                     batch ();
    void                     print ();
    void                     rename ();
    void                     trash ();
    void                     deletePermanent ();
    void                     removeCurrent ();
    void                     reveal ();
    void                     closeFile ();
    void                     showZoom ();
    void                     startCrop ();
    void                     notice ( const QString& msg );
    void                     setBusy ( bool );
    void                     cancelLoading ();
    void                     beginCollection ( Collection set, QString member );
    void                     scanPaths ( const QStringList& paths, const QString& member, Passwords passwords );
    int                      applyGrouping ( const QString& selectedKey = {} );
    void                     sort ( Sort, bool );
    void                     request ( int index, bool retain, std::optional<double> offset = {}, int page = -1 );
    void                     turn ( int step, bool singlePage = false );
    void                     random ( int delta );
    void                     adjacent ( int delta );
    void                     install ( const QList<Photo>& pages, std::optional<double> offset );
    void                     warmNext ();
    Photo                    decode ( const Entry&, bool color, const Cancel& token, bool autoRotate );
    void                     changeEffects ( const Effects&, bool debounce = false );
    void                     render ();
    void                     updateDetails ();
    void                     rotate ( int turns );
    void                     startMovie ();
    void                     stopMovie ();
    void                     toggleMovie ();
    void                     seekFrame ( int );
    void                     updateMovieState ();
    void                     keyEscape ();
    QAction* act ( const QString& id, const QString& text, const QStringList& keys, const std::function<void ()>& fn );
    void     updateTitle ();
    void     pickZoom ( int );
    void     toggleInfo ();
};
} // namespace view
