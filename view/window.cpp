#include "window.h"
#ifdef Q_OS_WIN
#include "monitor.h"
#endif
#include "converter.h"
#include "design.h"
#include "filmstrip.h"
#include "panels.h"
#include "rasters.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QColorSpace>
#include <QDialog>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMovie>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <QTemporaryFile>

namespace view
{
namespace
{
void stop ( Cancel& token )
{
    if ( token )
        token->store ( true );
    token.reset ();
}
Cancel fresh ( Cancel& token )
{
    stop ( token );
    token = std::make_shared<std::atomic_bool> ( false );
    return token;
}
QStringList localPaths ( const QMimeData* data )
{
    QStringList paths;
    for ( auto url : data->urls () )
        if ( url.isLocalFile () )
            paths.append ( url.toLocalFile () );
    return paths;
}
QString encode ( const Entry& entry )
{
    // Never expose encrypted member names in recent files, bookmarks or resume data.
    return QString::fromUtf8 ( QJsonDocument ( QJsonArray{ entry.path, entry.password ? QString () : entry.member } )
            .toJson ( QJsonDocument::Compact ) );
}
QStringList splitLocation ( const QString& s )
{
    auto record = QJsonDocument::fromJson ( s.toUtf8 () ).array ();
    if ( record.size () != 2 )
        return { {}, {} };
    return { record.at ( 0 ).toString (), record.at ( 1 ).toString () };
}
bool pairMode ( Mode mode )
{
    return mode == Mode::Pair || mode == Mode::PairRtl;
}
bool managedMovie ( const QString& format )
{
#ifdef Q_OS_LINUX
    if ( format == "BPG" )
        return true;
#endif
    return format == "AVIF" || format == "APNG" || format == "JXL";
}
} // namespace

Storage::Storage ( const QString& applicationDir )
{
#ifdef Q_OS_WIN
    const QFileInfo marker ( QDir ( applicationDir ), "portable.flag" );
    portable = marker.isFile () && marker.size () == 0;
    if ( portable )
    {
        localData = marker.absoluteDir ().filePath ( "Data" );
        config    = localData + "/view.ini";
        instance  = "AstraView-portable-" + QString::number ( qHash ( config.toCaseFolded (), 0 ), 16 );
        return;
    }
#else
    Q_UNUSED ( applicationDir )
#endif
    config    = QStandardPaths::writableLocation ( QStandardPaths::AppConfigLocation ) + "/view.ini";
    localData = QStandardPaths::writableLocation ( QStandardPaths::AppLocalDataLocation );
    instance  = "AstraView-" + QString::number ( qHash ( config, 0 ), 16 );
}
bool Storage::prepare () const
{
    if ( !portable )
        return true;
    // Atomic INI updates need a writable sibling, even if view.ini already exists.
    QTemporaryFile probe ( localData + "/.view-XXXXXX" );
    return QDir ().mkpath ( localData ) && probe.open () && QSettings ( config, QSettings::IniFormat ).isWritable ();
}
const Storage& appStorage ()
{
    // Keep one identity for the process, including later wallpaper exports.
    static const Storage paths ( QCoreApplication::applicationDirPath () );
    return paths;
}

Window::Window ( const QString& config, QWidget* parent )
    : QMainWindow ( parent )
    , settings ( config.isEmpty () ? appStorage ().config : config, QSettings::IniFormat )
{
    setObjectName ( "AstraView" );
    setWindowTitle ( "AstraView" );
    setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint );
    setMinimumSize ( 390, 238 );
    setAcceptDrops ( true );
    readers.setMaxThreadCount ( 3 );
    readers.setExpiryTimeout ( 8000 );
    loadSettings ();
    thumbs = new Thumbnails ( this );
    thumbs->reset ( prefs.color, prefs.autoRotate );
    sheet = new QWidget ( this );
    sheet->setObjectName ( "sheet" );
    setCentralWidget ( sheet );
    canvas = new Canvas ( sheet );
    canvas->setPrefs ( prefs.canvas );
#ifdef Q_OS_WIN
    monitor = new MonitorProfile ( this );
    connect ( monitor, &MonitorProfile::targetChanged, canvas, &Canvas::setMonitorSpace );
    monitor->setEnabled ( prefs.followMonitor );
#endif
    panel = new Panel ( sheet );
    panel->hide ();
    exif = new InfoOverlay ( sheet );
    exif->hide ();
    connect ( exif, &InfoOverlay::dismiss, this, &Window::toggleInfo );
    connect ( exif, &InfoOverlay::copy, this, &Window::copyInfo );
    connect (
        exif,
        &InfoOverlay::details,
        this,
        [ this ]
        {
            togglePanel ( 0 );
        }
    );
    connect ( exif, &InfoOverlay::prompts, this, &Window::showPrompts );
    connect ( panel, &Panel::prompts, this, &Window::showPrompts );
    strip = new Filmstrip ( thumbs, sheet );
    strip->hide ();
    prepareActions ();
    loadShortcuts ();
    prepareChrome ();
    connect (
        canvas,
        &Canvas::step,
        this,
        [ this ] ( int step )
        {
            turn ( step );
        }
    );
    connect (
        canvas,
        &Canvas::continued,
        this,
        [ this ] ( int delta, double offset )
        {
            if ( !busy && !rendering && current + delta >= 0 && current + delta < entries.size () )
                request ( current + delta, false, offset );
        }
    );
    connect (
        canvas,
        &Canvas::mouseCommand,
        this,
        [ this ] ( const QString& id, QPointF pos )
        {
            // Keyboard arrows pan a zoomed image. A navigation button always turns a page.
            if ( id == "next" || id == "previous" )
                turn ( id == "next" ? 1 : -1 );
            else if ( id == "contextPopup" )
                popup ( canvas->mapToGlobal ( pos.toPoint () ) );
            else if ( id == "zoomIn" || id == "zoomOut" )
                canvas->zoomAt ( id == "zoomIn" ? 1.2 : 1. / 1.2, pos );
            else if ( auto action = actions.value ( id ); action && action->isEnabled () )
                action->trigger ();
        }
    );
    connect ( canvas, &Canvas::scaleChanged, this, &Window::updateTitle );
    connect ( strip, &Filmstrip::jump, this, &Window::navigate );
    connect ( strip, &Filmstrip::grid, this, &Window::selectPage );
    connect (
        panel,
        &Panel::dismiss,
        this,
        [ this ]
        {
            panel->hide ();
            rearrange ();
            canvas->setFocus ();
        }
    );
    connect (
        panel,
        &Panel::modify,
        this,
        [ this ] ( const Effects& e )
        {
            changeEffects ( e, true );
        }
    );
    connect (
        panel,
        &Panel::save,
        this,
        [ this ]
        {
            saveAs ();
        }
    );
    connect ( panel, &Panel::copy, this, &Window::copyInfo );
    connect ( panel, &Panel::crop, this, &Window::startCrop );
    connect (
        panel,
        &Panel::reset,
        this,
        [ this ]
        {
            changeEffects ( {} );
        }
    );
    editTimer.setSingleShot ( true );
    editTimer.setInterval ( 50 );
    connect ( &editTimer, &QTimer::timeout, this, &Window::render );
    busyTimer.setSingleShot ( true );
    busyTimer.setInterval ( 150 );
    connect (
        &busyTimer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            canvas->setSpinner ( true );
        }
    );
    connect (
        &slideTimer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( busy || rendering || qApp->activeModalWidget () || qApp->activePopupWidget () )
                return;
            if ( prefs.slideRandom )
                random ( 1 );
            else if ( current + shownCount < entries.size () )
                turn ( 1 );
            else if ( prefs.loopSlide )
                navigate ( 0 );
            else
                slide ( 0 );
        }
    );
    chromeTimer.setSingleShot ( true );
    chromeTimer.setInterval ( 1450 );
    connect ( &chromeTimer, &QTimer::timeout, this, &Window::hideTransient );
    chromeTimer.start ();
    const auto desktop = screen ()->availableGeometry ();
    QSize      initial ( qMin ( 853, desktop.width () - 20 ), qMin ( 1035, desktop.height () - 28 ) );
    resize ( initial );
    if ( prefs.rememberWindow && settings.contains ( "geometry" ) )
        restoreGeometry ( settings.value ( "geometry" ).toByteArray () );
    else
        move ( desktop.center () - QPoint ( width () / 2, height () / 2 ) );
    refreshBars ();
    rearrange ();
    if ( prefs.pinned )
        setWindowFlag ( Qt::WindowStaysOnTopHint, true );
    canvas->setFocus ();
    qApp->installEventFilter ( this );
}
Window::~Window ()
{
    qApp->removeEventFilter ( this );
    cancelLoading ();
    stopMovie ();
    readers.waitForDone ();
}
QString Window::fileLabel () const
{
    return current >= 0 && current < entries.size () ? entries[ current ].label () : QString{};
}
void Window::closeEvent ( QCloseEvent* e )
{
    rememberPosition ();
    saveSettings ();
    cancelLoading ();
    slideTimer.stop ();
    stopMovie ();
    e->accept ();
}
void Window::dragEnterEvent ( QDragEnterEvent* event )
{
    if ( !localPaths ( event->mimeData () ).isEmpty () || event->mimeData ()->hasImage () )
        event->acceptProposedAction ();
}
void Window::dropEvent ( QDropEvent* event )
{
    const auto paths = localPaths ( event->mimeData () );
    if ( !paths.isEmpty () )
        open ( paths );
    else
        openMemory ( qvariant_cast<QImage> ( event->mimeData ()->imageData () ) );
    event->acceptProposedAction ();
}
void Window::chooseFile ()
{
    auto files = QFileDialog::getOpenFileNames ( this, "打开", browseDir, dialogFilter () );
    if ( !files.isEmpty () )
        open ( files );
}
void Window::chooseFolder ()
{
    auto path = QFileDialog::getExistingDirectory ( this, "打开文件夹", browseDir );
    if ( !path.isEmpty () )
        open ( { path } );
}
void Window::paste ()
{
    auto data = qApp->clipboard ()->mimeData ();
    if ( !data )
        return;
    auto files = localPaths ( data );
    if ( !files.isEmpty () )
        open ( files );
    else if ( data->hasImage () )
        openMemory ( qApp->clipboard ()->image () );
    else if ( data->hasText () && QFileInfo::exists ( data->text ().trimmed () ) )
        open ( { data->text ().trimmed () } );
    else
        notice ( "剪贴板里没有图片或本地图片路径" );
}
void Window::openMemory ( const QImage& input )
{
    if ( input.isNull () )
    {
        notice ( "无法读取剪贴板图像" );
        return;
    }
    cancelLoading ();
    rememberPosition ();
    slideTimer.stop ();
    Collection set;
    QImage     image = input;
    image.setDevicePixelRatio ( 1. );
    set.entries.push_back ( { {}, {}, image.sizeInBytes (), QDateTime::currentDateTime (), image } );
    openedPaths.clear ();
    beginCollection ( std::move ( set ), {} );
}
void Window::cloneWindow ()
{
    // A second top-level window keeps memory images and archive credentials
    // in process, and works even with single-instance forwarding enabled.
    auto other = new Window ( settings.fileName () );
    other->setAttribute ( Qt::WA_DeleteOnClose );
    other->resize ( size () );
    other->prefs = prefs;
    other->canvas->setPrefs ( prefs.canvas );
    other->recent      = recent;
    other->favorites   = favorites;
    other->archiveKeys = archiveKeys;
    other->browseDir   = browseDir;
    other->show ();
    if ( current < 0 || current >= entries.size () )
        return;
    other->openedPaths = openedPaths;
    other->ungrouped   = ungrouped;
    other->entries     = entries;
    other->strip->populate ( other->entries );
    if ( loaded () )
    {
        other->effects = effects;
        if ( canvas->mode () == Mode::Manual )
            connect (
                other,
                &Window::displayed,
                other,
                [ other, ratio = canvas->zoom () ]
                {
                    other->canvas->actual ( ratio );
                },
                Qt::SingleShotConnection
            );
    }
    other->request ( current, true, {}, loaded () ? photo.page : 0 );
}
void Window::setBusy ( bool value )
{
    busy = value;
    startPanel->setVisible ( !busy && current < 0 );
    if ( busy )
    {
        canvas->cancelClick ();
        busyTimer.start ();
    }
    else
    {
        busyTimer.stop ();
        canvas->setSpinner ( false );
    }
    refreshActions ();
}
void Window::cancelLoading ()
{
    stop ( catalogToken );
    stop ( decodeToken );
    stop ( effectToken );
    stop ( preloadToken );
    editTimer.stop ();
    busyTimer.stop ();
    rendering = false;
}
void Window::open ( const QStringList& paths, const QString& member )
{
    if ( paths.isEmpty () )
        return;
    rememberPosition ();
    cancelLoading ();
    slideTimer.stop ();
    scanPaths ( paths, member, {} );
}
void Window::scanPaths ( const QStringList& paths, const QString& member, Passwords passwords )
{
    auto token = fresh ( catalogToken );
    setBusy ( true );
    auto watcher = new QFutureWatcher<Collection> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, watcher, paths, member, token, passwords ] () mutable
        {
            watcher->deleteLater ();
            if ( cancelled ( token ) )
                return;
            auto set = watcher->result ();
            if ( !set.lockedArchive.isEmpty () )
            {
                auto key    = set.lockedArchive;
                auto answer = passwordPrompt ( this, key, bool ( passwords.value ( key ) ) );
                if ( cancelled ( token ) )
                    return;
                passwords.insert ( key, std::move ( answer ) );
                scanPaths ( paths, member, std::move ( passwords ) );
                return;
            }
            if ( set.entries.isEmpty () )
            {
                setBusy ( false );
                notice ( set.error );
                emit startFailed ( set.error );
                return;
            }
            openedPaths = paths;
            beginCollection ( std::move ( set ), member );
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            &readers,
            [ paths, recursive = prefs.recurse, order = prefs.sort, desc = prefs.descending, token, passwords ]
            {
                auto set = scan ( paths, recursive, token, passwords );
                if ( !cancelled ( token ) )
                    sortEntries ( set.entries, order, desc );
                return set;
            }
        )
    );
}
int Window::applyGrouping ( const QString& selectedKey )
{
    if ( !prefs.group && !prefs.artGroup )
    {
        entries = ungrouped;
        if ( !selectedKey.isEmpty () )
            for ( int i = 0; i < entries.size (); ++i )
                if ( entries[ i ].key () == selectedKey )
                    return i;
        return 0;
    }
    static const QSet<QString> raw{
        "arw",
        "cr2",
        "cr3",
        "dng",
        "nef",
        "orf",
        "raf",
        "rw2",
        "srw",
        "raw",
        "pef",
        "nrw",
        "sr2",
        "srf",
        "rwl",
        "3fr",
        "erf",
        "kdc",
        "dcr",
        "mos",
        "mrw",
        "crw"
    };
    static const QSet<QString> art{ "psd", "psb", "clip" }, jpeg{ "jpeg", "jpg", "hif", "heic", "heif", "jpe", "jfif" };
    enum Kind
    {
        Other   = 0,
        Raw     = 1,
        Artwork = 2,
        Preview = 4
    };
    auto kind = [] ( const Entry& e )
    {
        const auto ext = QFileInfo ( e.label () ).suffix ().toLower ();
        return raw.contains ( ext ) ? Raw : art.contains ( ext ) ? Artwork : jpeg.contains ( ext ) ? Preview : Other;
    };
    auto key = [] ( const Entry& e )
    {
        const QFileInfo f ( e.inArchive () ? e.member : e.path );
        return ( e.inArchive () ? e.path + "/" : QString () ) + f.path () + "/" + f.completeBaseName ().toCaseFolded ();
    };
    QHash<QString, int> groups;
    QString             selectedGroup;
    for ( const auto& e : std::as_const ( ungrouped ) )
    {
        const auto type = kind ( e );
        if ( type != Other )
            groups[ key ( e ) ] |= type;
        if ( !selectedKey.isEmpty () && selectedKey == e.key () )
            selectedGroup = key ( e );
    }
    int exact = -1, alternate = -1;
    entries.clear ();
    for ( const auto& e : std::as_const ( ungrouped ) )
    {
        const auto type = kind ( e );
        if ( type != Other )
        {
            const auto id    = key ( e );
            const auto flags = groups.value ( id );
            if ( type == Raw && prefs.group == 2 && ( flags & Preview ) )
                continue;
            if ( type == Artwork && prefs.artGroup == 2 && ( flags & Preview ) )
                continue;
            if ( type == Preview
                 && ( ( prefs.group == 1 && ( flags & Raw ) ) || ( prefs.artGroup == 1 && ( flags & Artwork ) ) ) )
                continue;
            if ( alternate < 0 && id == selectedGroup )
                alternate = int ( entries.size () );
        }
        if ( !selectedKey.isEmpty () && e.key () == selectedKey )
            exact = int ( entries.size () );
        entries.push_back ( e );
    }
    return exact >= 0 ? exact : qMax ( 0, alternate );
}
void Window::beginCollection ( Collection set, QString member )
{
    stopMovie ();
    thumbs->reset ( prefs.color, prefs.autoRotate );
    ungrouped  = set.entries;
    int target = applyGrouping ( set.selectedKey );
    randomTrail.clear ();
    if ( entries.isEmpty () )
    {
        closeFile ();
        return;
    }
    auto& first = entries.first ();
    if ( first.inArchive () )
    {
        if ( member.isEmpty () && prefs.archivePosition )
        {
            for ( const auto& stored : std::as_const ( archiveKeys ) )
            {
                auto parts = splitLocation ( stored );
                if ( parts[ 0 ] == first.path )
                {
                    member = parts[ 1 ];
                    break;
                }
            }
        }
        if ( !member.isEmpty () )
            for ( int i = 0; i < entries.size (); ++i )
                if ( entries[ i ].member == member )
                {
                    target = i;
                    break;
                }
    }
    if ( !first.clipboard () )
        browseDir = QFileInfo ( first.path ).absolutePath ();
    current = -1;
    strip->populate ( entries );
    request ( target, false );
    if ( !set.error.isEmpty () )
        notice ( set.error );
}
void Window::sort ( Sort order, bool descending )
{
    prefs.sort       = order;
    prefs.descending = descending;
    if ( entries.isEmpty () || current < 0 )
        return;
    auto saved = entries.at ( current );
    sortEntries ( ungrouped, order, descending );
    int target = applyGrouping ( saved.key () );
    strip->populate ( entries );
    request ( target, true, {}, entries[ target ].key () == saved.key () ? photo.page : 0 );
}
void Window::closeFile ()
{
    rememberPosition ();
    cancelLoading ();
    stopMovie ();
    slideTimer.stop ();
    thumbs->reset ( prefs.color, prefs.autoRotate );
    current = -1;
    entries.clear ();
    ungrouped.clear ();
    openedPaths.clear ();
    originals.clear ();
    photo      = {};
    effects    = {};
    shownCount = 1;
    panel->hide ();
    exif->hide ();
    strip->populate ( {} );
    canvas->setFrames ( {}, Mode::Fit );
    canvas->setContinuations ( false, false );
    {
        QMutexLocker guard ( &cacheGuard );
        cache.clear ();
    }
    setBusy ( false );
    refreshBars ();
    popBar ( true, false );
    rearrange ();
}
Photo Window::decode ( const Entry& e, bool color, const Cancel& token, bool autoRotate )
{
    if ( cancelled ( token ) )
        return {};
    auto key = e.key () + QString::number ( color ) + QString::number ( autoRotate );
    {
        QMutexLocker lock ( &cacheGuard );
        if ( auto cached = cache.object ( key ) )
            return *cached;
    }
    auto data = readPhoto ( e, color, 0, token, autoRotate );
    if ( !data.image.isNull () && !cancelled ( token ) && !e.clipboard () && !e.password
         && data.cost () <= cache.maxCost () )
    {
        QMutexLocker lock ( &cacheGuard );
        cache.insert ( key, new Photo ( data ), data.cost () );
    }
    return data;
}
void Window::warmNext ()
{
    stop ( preloadToken );
    int next = current + shownCount;
    if ( !prefs.preload || next >= entries.size () || entries[ next ].password || photo.cost () > 65536
         || prefs.mode == Mode::Scroll )
        return;
    auto token = fresh ( preloadToken );
    auto e     = entries.at ( next );
    (void) QtConcurrent::run (
        &readers,
        [ this, e, color = prefs.color, token, aut = prefs.autoRotate ]
        {
            decode ( e, color, token, aut );
        }
    );
}
void Window::navigate ( int index )
{
    request ( index, false );
}
void Window::request ( int index, bool retain, std::optional<double> offset, int page )
{
    if ( index < 0 || index >= entries.size () )
        return;
    if ( page < 0 )
        page = retain && index == current ? photo.page : 0;
    stop ( decodeToken );
    stop ( preloadToken );
    stop ( effectToken );
    rendering = false;
    editTimer.stop ();
    if ( !retain && !prefs.keepAdjustments )
        effects = {};
    panel->setEffects ( effects );
    current    = index;
    shownCount = 1;
    stopMovie ();
    canvas->setCropping ( false );
    auto token = fresh ( decodeToken );
    setBusy ( true );
    strip->select ( index );
    updateTitle ();
    auto view           = prefs.mode;
    bool pair           = pairMode ( view ) && !( prefs.cover && index == 0 );
    int  count          = view == Mode::Scroll ? 5 : pair ? 2 : 1;
    auto requested      = entries.mid ( index, count );
    requested[ 0 ].page = page;
    auto watcher        = new QFutureWatcher<QList<Photo>> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ =, this ]
        {
            watcher->deleteLater ();
            if ( cancelled ( token ) )
                return;
            install ( watcher->result (), offset );
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            &readers,
            [ this, requested, pair, color = prefs.color, token, aut = prefs.autoRotate ]
            {
                QList<Photo> pages;
                qsizetype    kilobytes = 0;
                double       aspect    = 0;
                for ( const auto& e : requested )
                {
                    if ( cancelled ( token ) )
                        break;
                    auto item = decode ( e, color, token, aut );
                    if ( item.image.isNull () )
                    {
                        if ( pages.isEmpty () )
                            pages.append ( item );
                        break;
                    }
                    const bool landscape = item.image.width () > item.image.height ();
                    if ( !pages.isEmpty () && ( ( pair && landscape ) || item.frames > 1 ) )
                        break;
                    pages.append ( item );
                    kilobytes += item.cost ();
                    aspect += double ( item.image.height () ) / item.image.width ();
                    if ( item.frames > 1 || ( pair && landscape ) || kilobytes > 160 * 1024
                         || ( !pair && aspect > 5. ) )
                        break;
                }
                return pages;
            }
        )
    );
}
void Window::install ( const QList<Photo>& pages, std::optional<double> offset )
{
    setBusy ( false );
    photo = pages.value ( 0 );
    originals.clear ();
    if ( photo.image.isNull () )
    {
        canvas->fail ( photo.error.isEmpty () ? QString ( "此图片无法显示。" ) : photo.error );
        panel->hide ();
        exif->hide ();
        refreshBars ();
        rearrange ();
        emit startFailed ( photo.error );
        return;
    }
    for ( const auto& page : pages )
        originals.append ( page.image );
#ifdef ASTRA_VIEW_HDR
    QList<bool> hdrPages;
    for ( const auto& page : pages )
        hdrPages.append ( !page.hdrSource.isNull () );
    canvas->setHdrPages ( hdrPages );
#endif
    shownCount = pairMode ( prefs.mode ) ? int ( pages.size () ) : 1;
    strip->select ( current, shownCount );
    canvas->setContinuations ( current > 0, current + 1 < entries.size () );
    canvas->setFrames (
        originals,
        prefs.mode,
        prefs.canvas.lockZoom && !canvas->displayed ().isNull () && !offset,
        offset
    );
    addRecent ( entries.at ( current ) );
    if ( effects.active () )
        render ();
    if ( !effects.active () || !photo.animated )
        startMovie ();
    updateDetails ();
    refreshBars ();
    rearrange ();
    canvas->setFocus ( Qt::OtherFocusReason );
    if ( slideTimer.isActive () )
        slideTimer.start ();
    warmNext ();
    emit displayed ( current );
}
void Window::changeEffects ( const Effects& value, bool debounce )
{
    if ( !loaded () )
        return;
    effects = value;
    if ( !debounce )
        panel->setEffects ( value );
    if ( movie && movie->state () == QMovie::Running )
    {
        movie->setPaused ( true );
        pausedForEditing = true;
        if ( !managedMovie ( photo.format ) )
            originals[ 0 ] = movie->currentImage ();
        updateMovieState ();
    }
    stop ( effectToken );
    editTimer.stop ();
    if ( debounce )
    {
        rendering = true;
        editTimer.start ();
    }
    else
        render ();
}
void Window::render ()
{
    if ( !loaded () )
        return;
    bool preserve = canvas->displayed ().size () == originals.first ().size ();
    if ( effects.turns % 2 )
        preserve = canvas->displayed ().size () == originals.first ().size ().transposed ();
    if ( !effects.active () )
    {
        rendering = false;
        canvas->setFrames ( originals, preserve ? canvas->mode () : prefs.mode, preserve );
        if ( pausedForEditing && movie )
        {
            movie->setPaused ( false );
            pausedForEditing = false;
            updateMovieState ();
        }
        else if ( !movie )
            startMovie ();
        updateDetails ();
        refreshBars ();
        return;
    }
    auto token   = fresh ( effectToken );
    rendering    = true;
    auto watcher = new QFutureWatcher<QList<QImage>> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, watcher, token, preserve ]
        {
            watcher->deleteLater ();
            if ( cancelled ( token ) )
                return;
            rendering   = false;
            auto frames = watcher->result ();
            if ( frames.isEmpty () || frames.contains ( QImage{} ) )
            {
                notice ( "处理图像时可用内存不足。" );
                return;
            }
            canvas->setFrames ( frames, preserve ? canvas->mode () : prefs.mode, preserve );
            updateDetails ();
            refreshBars ();
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            &readers,
            [ base = originals, e = effects, token ]
            {
                QList<QImage> frames;
                for ( const auto& image : base )
                {
                    if ( cancelled ( token ) )
                        break;
                    frames.append ( view::apply ( image, e ) );
                }
                return frames;
            }
        )
    );
}
void Window::rotate ( int n )
{
    auto e  = effects;
    e.turns = ( e.turns + n + 4 ) % 4;
    changeEffects ( e );
}
void Window::turn ( int delta, bool singlePage )
{
    if ( current < 0 || entries.isEmpty () )
        return;
    int next = current + delta;
    if ( !singlePage && pairMode ( prefs.mode ) )
    {
        if ( delta == 1 )
            next = current + shownCount;
        if ( delta == -1 && current > 1 && !( current == 2 && prefs.cover ) )
        {
            // Only go back two images if the preceding pair really consists of portrait pages.
            auto portrait = [ this ] ( int i )
            {
                const auto&  e   = entries[ i ];
                auto         key = e.key () + QString::number ( prefs.color ) + QString::number ( prefs.autoRotate );
                QMutexLocker lock ( &cacheGuard );
                if ( auto item = cache.object ( key ) )
                    return item->image.width () <= item->image.height ();
                if ( e.inArchive () || e.clipboard () )
                    return true;
                lock.unlock ();
                QImageReader reader ( e.path );
                reader.setAutoTransform ( prefs.autoRotate );
                auto size = reader.size ();
                return size.width () <= size.height ();
            };
            if ( portrait ( current - 2 ) && portrait ( current - 1 ) )
                next = current - 2;
        }
    }
    if ( next < 0 || next >= entries.size () )
    {
        if ( qAbs ( delta ) > 1 )
            next = qBound ( 0, next, int ( entries.size () - 1 ) );
        else
        {
            auto policy = entries[ current ].inArchive () ? prefs.lastArchive : prefs.lastAction;
            if ( policy == 0 )
            {
                notice ( delta < 0 ? "已是第一张" : "已是最后一张" );
                return;
            }
            if ( policy == 1
                 && QMessageBox::question (
                        this,
                        "浏览导航",
                        delta < 0 ? "已是第一张，转到最后一张？" : "已是最后一张，转到第一张？"
                    ) != QMessageBox::Yes )
                return;
            if ( policy == 3 )
            {
                adjacent ( delta );
                return;
            }
            next = delta < 0 ? int ( entries.size () - 1 ) : 0;
        }
    }
    if ( next != current )
        navigate ( next );
}
void Window::random ( int delta )
{
    if ( entries.size () < 2 || current < 0 )
        return;
    int next = current;
    if ( delta < 0 && !randomTrail.isEmpty () )
        next = randomTrail.takeLast ();
    else
    {
        next = QRandomGenerator::global ()->bounded ( int ( entries.size () - 1 ) );
        if ( next >= current )
            ++next;
        randomTrail.push_back ( current );
        if ( randomTrail.size () > 200 )
            randomTrail.pop_front ();
    }
    navigate ( next );
}
void Window::adjacent ( int delta )
{
    if ( current < 0 || entries[ current ].clipboard () )
        return;
    const auto& e = entries[ current ];
    QFileInfo   path ( e.inArchive () ? e.path : QFileInfo ( e.path ).absolutePath () );
    auto        neighbors =
        path.dir ().entryInfoList ( QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase );
    int pos = 0;
    for ( int i = 0; i < neighbors.size (); ++i )
        if ( neighbors[ i ] == path )
        {
            pos = i;
            break;
        }
    for ( int step = 1; step < neighbors.size (); ++step )
    {
        const auto& candidate = neighbors[ ( pos + neighbors.size () + step * delta ) % neighbors.size () ];
        if ( candidate.isDir () )
        {
            auto fileNames = QDir ( candidate.absoluteFilePath () ).entryList ( QDir::Files );
            if ( std::any_of ( fileNames.cbegin (), fileNames.cend (), supported ) )
            {
                open ( { candidate.absoluteFilePath () } );
                return;
            }
        }
        else if ( archiveFile ( candidate.fileName () ) )
        {
            open ( { candidate.absoluteFilePath () } );
            return;
        }
    }
    notice ( "没有其他可浏览的文件夹或压缩包" );
}
void Window::mode ( Mode m )
{
    auto previous = prefs.mode;
    prefs.mode    = m;
    if ( current < 0 )
    {
        refreshBars ();
        return;
    }
    if ( pairMode ( m ) || pairMode ( previous ) || m == Mode::Scroll || previous == Mode::Scroll )
        request ( current, true );
    else
    {
        canvas->setMode ( m );
        refreshBars ();
    }
}
void Window::slide ( int seconds )
{
    slideTimer.stop ();
    if ( seconds > 0 && current >= 0 )
    {
        prefs.slideSeconds = seconds;
        slideTimer.start ( seconds * 1000 );
        notice ( QString ( "幻灯片放映  ·  %1 秒" ).arg ( seconds ) );
    }
    else if ( current >= 0 )
        notice ( "已停止放映" );
    refreshActions ();
}
void Window::selectPage ()
{
    if ( entries.isEmpty () )
    {
        chooseFile ();
        return;
    }
    int i = choosePage ( this, thumbs, entries, current );
    if ( i >= 0 )
        navigate ( i );
}
void Window::batch ()
{
    if ( !loaded () )
        return;
    auto selection = entries;
    if ( photo.page > 0 )
        selection[ current ].page = photo.page;
    Converter dialog ( this, selection, current, effects, prefs.color, &settings );
    dialog.exec ();
}
void Window::startMovie ()
{
    if ( !photo.animated && photo.frames > 1 && current >= 0 )
    {
        playFrame->hide ();
        QSignalBlocker guard ( frameSlider );
        frameSlider->setAccessibleName ( "文档页" );
        frameSlider->setTracking ( false );
        frameSlider->setRange ( 0, photo.frames - 1 );
        frameSlider->setValue ( photo.page );
        frameText->setText ( QString ( "第 %1 / %2 页" ).arg ( photo.page + 1 ).arg ( photo.frames ) );
        return;
    }
    if ( !photo.animated || current < 0 || effects.active () || originals.size () != 1 )
        return;
    stopMovie ();
    playFrame->show ();
    frameSlider->setAccessibleName ( "动画帧" );
    frameSlider->setTracking ( true );
    auto movieFormat = photo.format == "APNG" ? QByteArray ( "apng" ) : QByteArray{};
#ifdef Q_OS_LINUX
    if ( photo.format == "BPG" )
        movieFormat = "bpg";
#endif
    if ( photo.compressed.isEmpty () )
        movie = new QMovie ( entries[ current ].path, movieFormat, this );
    else
    {
        movieBuffer = new QBuffer ( this );
        movieBuffer->setData ( photo.compressed );
        movieBuffer->open ( QIODevice::ReadOnly );
        movie = new QMovie ( movieBuffer, movieFormat, this );
    }
#ifdef ASTRA_VIEW_HDR
    if ( !photo.hdrSource.isNull () )
    {
        // Keep the same device across loops. CacheNone ensures every seek refreshes
        // the shared 16-bit frame, even on platforms with 8-bit QPixmap storage.
        if ( !movieBuffer )
        {
            auto file = new QFile ( entries[ current ].path, movie );
            if ( !file->open ( QIODevice::ReadOnly ) )
            {
                stopMovie ();
                return;
            }
            movie->setDevice ( file );
        }
        movie->device ()->setProperty ( "astraHdrFrame", QImage{} );
    }
    else
#endif
        if ( qint64 ( photo.frames ) * photo.image.sizeInBytes () < 48 * 1024 * 1024 )
        movie->setCacheMode ( QMovie::CacheAll );
    connect (
        movie,
        &QMovie::frameChanged,
        this,
        [ this ] ( int frame )
        {
            if ( !movie || frame < 0 || effects.active () )
                return;
            auto image = movie->currentImage ();
            if ( managedMovie ( photo.format ) )
            {
#ifdef ASTRA_VIEW_HDR
                if ( !photo.hdrSource.isNull () )
                {
                    auto raw = movie->device ()->property ( "astraHdrFrame" ).value<QImage> ();
                    image    = hdr::convert ( raw, photo.mapping );
                }
                else
#endif
                    if ( prefs.color && image.colorSpace ().isValid () && image.colorSpace () != QColorSpace::SRgb )
                    image.convertToColorSpace ( QColorSpace::SRgb );
                if ( image.isNull () )
                    return;
                originals[ 0 ] = image;
            }
            canvas->setAnimationFrame ( image );
            QSignalBlocker guard ( frameSlider );
            frameSlider->setValue ( frame );
            frameText->setText ( QString ( "%1 / %2" ).arg ( frame + 1 ).arg ( photo.frames ) );
        }
    );
    connect ( movie, &QMovie::stateChanged, this, &Window::updateMovieState );
    if ( photo.format == "APNG" )
    {
        // A bad late fdAT must not leave a partially composited frame onscreen.
        connect (
            movie,
            &QMovie::error,
            this,
            [ this, owner = QPointer<QMovie> ( movie ) ]
            {
                if ( !owner || owner != movie || !loaded () )
                    return;
                auto poster = pngPoster ( movie->device () );
                stopMovie ();
                if ( !poster.isNull () )
                {
                    if ( prefs.color && poster.colorSpace ().isValid () && poster.colorSpace () != QColorSpace::SRgb )
                        poster.convertToColorSpace ( QColorSpace::SRgb );
                    photo.image = std::move ( poster );
                }
                photo.animated = false;
                photo.frames   = 1;
                photo.format   = "PNG";
                photo.compressed.clear ();
                originals[ 0 ] = photo.image;
                if ( effects.active () )
                    render ();
                else
                    canvas->setAnimationFrame ( photo.image );
                updateDetails ();
                refreshBars ();
                rearrange ();
                notice ( "动画数据损坏，已切换到静态图片。" );
            },
            Qt::QueuedConnection
        );
    }
    {
        QSignalBlocker guard ( frameSlider );
        frameSlider->setRange ( 0, qMax ( 1, photo.frames - 1 ) );
        frameSlider->setValue ( 0 );
    }
    movie->start ();
    updateMovieState ();
}
void Window::stopMovie ()
{
    if ( movie )
    {
        movie->disconnect ( this );
        movie->stop ();
        delete movie;
        movie = nullptr;
    }
    delete movieBuffer;
    movieBuffer      = nullptr;
    pausedForEditing = false;
    if ( animBar )
        animBar->hide ();
}
void Window::toggleMovie ()
{
    if ( !movie || effects.active () )
    {
        if ( effects.active () )
            notice ( "重置图像效果后即可播放动画" );
        return;
    }
    if ( movie->state () == QMovie::NotRunning )
        movie->start ();
    else
        movie->setPaused ( movie->state () == QMovie::Running );
    updateMovieState ();
}
void Window::seekFrame ( int n )
{
    if ( loaded () && !photo.animated && photo.frames > 1 )
    {
        const int page = ( n + photo.frames ) % photo.frames;
        if ( page != photo.page )
            request ( current, true, {}, page );
        return;
    }
    if ( !movie || effects.active () )
        return;
    if ( movie->state () == QMovie::NotRunning )
        movie->start ();
    movie->setPaused ( true );
    auto target = ( n + photo.frames ) % photo.frames;
    if ( !movie->jumpToFrame ( target ) && target < movie->currentFrameNumber () )
    {
        movie->stop ();
        movie->start ();
        movie->setPaused ( true );
        movie->jumpToFrame ( target );
    }
    updateMovieState ();
}
void Window::updateMovieState ()
{
    bool playing = movie && movie->state () == QMovie::Running;
    playFrame->setIcon ( icon ( playing ? Glyph::Pause : Glyph::Play ) );
    const auto    key   = actions[ "framePlay" ]->shortcut ().toString ( QKeySequence::NativeText );
    const QString label = playing ? "暂停动画" : "播放动画";
    playFrame->setToolTip ( key.isEmpty () ? label : label + " (" + key + ")" );
    playFrame->setAccessibleName ( playFrame->toolTip () );
}
void Window::rememberPosition ()
{
    if ( !prefs.archivePosition || current < 0 || current >= entries.size () )
        return;
    const auto& e = entries.at ( current );
    if ( !e.inArchive () || e.password )
        return;
    archiveKeys.removeIf (
        [ & ] ( const QString& x )
        {
            return splitLocation ( x )[ 0 ] == e.path;
        }
    );
    archiveKeys.prepend ( encode ( e ) );
    while ( archiveKeys.size () > 64 )
        archiveKeys.removeLast ();
}
void Window::addRecent ( const Entry& e )
{
    if ( !prefs.remember || e.clipboard () )
        return;
    Entry root = e;
    root.member.clear ();
    auto s = encode ( root );
    recent.removeAll ( s );
    recent.prepend ( s );
    while ( recent.size () > 16 )
        recent.removeLast ();
}
void Window::openSaved ( const QString& value )
{
    const auto location = splitLocation ( value );
    if ( !location[ 0 ].isEmpty () )
        open ( { location[ 0 ] }, location[ 1 ] );
}
void Window::addBookmark ( bool folder )
{
    if ( current < 0 || entries[ current ].clipboard () )
        return;
    auto e = entries[ current ];
    if ( folder )
    {
        e.path = QFileInfo ( e.path ).absolutePath ();
        e.member.clear ();
    }
    auto value = encode ( e );
    if ( favorites.removeAll ( value ) )
        notice ( "已移除书签" );
    else
    {
        favorites.prepend ( value );
        notice ( e.password && !folder ? "已添加压缩包书签，不记录加密图片名称" : "已添加书签" );
    }
    settings.setValue ( "bookmarks", favorites );
}
void Window::refreshBookmarks ()
{
    bookmarkMenu->clear ();
    for ( auto id : { "bookmark", "bookmarkFolder", "bookmarkManager" } )
        bookmarkMenu->addAction ( actions[ id ] );
    if ( !favorites.isEmpty () )
        bookmarkMenu->addSeparator ();
    for ( const auto& value : std::as_const ( favorites ) )
    {
        auto info  = splitLocation ( value );
        auto label = QFileInfo ( info[ 0 ] ).fileName ();
        if ( !info[ 1 ].isEmpty () )
            label += "  ›  " + info[ 1 ];
        auto a =
            bookmarkMenu->addAction ( fontMetrics ().elidedText ( label, Qt::ElideMiddle, 330 ).replace ( "&", "&&" ) );
        a->setToolTip ( info[ 0 ] );
        connect (
            a,
            &QAction::triggered,
            this,
            [ this, value ]
            {
                openSaved ( value );
            }
        );
    }
}
void Window::refreshRecent ()
{
    recentMenu->clear ();
    if ( recent.isEmpty () )
        recentMenu->addAction ( "没有最近记录" )->setEnabled ( false );
    for ( const auto& item : std::as_const ( recent ) )
    {
        auto path = QDir::toNativeSeparators ( splitLocation ( item )[ 0 ] );
        auto action =
            recentMenu->addAction ( fontMetrics ().elidedText ( path, Qt::ElideMiddle, 420 ).replace ( "&", "&&" ) );
        action->setToolTip ( path );
        connect (
            action,
            &QAction::triggered,
            this,
            [ this, item ]
            {
                openSaved ( item );
            }
        );
    }
    recentMenu->addSeparator ();
    auto clear = recentMenu->addAction ( "清空最近记录" );
    connect (
        clear,
        &QAction::triggered,
        this,
        [ this ]
        {
            recent.clear ();
            settings.remove ( "recent" );
        }
    );
}
void Window::updateDetails ()
{
    if ( loaded () && exif->isVisible () )
        exif->updateData ( entries[ current ], photo, current, int ( entries.size () ) );
    if ( loaded () && panel->isVisible () && !panel->page () )
        panel->setInfo ( entries[ current ], photo, canvas->displayed () );
}
void Window::toggleInfo ()
{
    if ( !loaded () )
        return;
    exif->setVisible ( !exif->isVisible () );
    updateDetails ();
    rearrange ();
    refreshActions ();
    canvas->setFocus ();
}
void Window::notice ( const QString& msg )
{
    canvas->notify ( msg, 2200 );
}
} // namespace view
