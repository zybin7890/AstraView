#include "converter.h"
#include "design.h"
#include "filmstrip.h"
#include "panels.h"
#include "rasterfixtures.h"
#include "window.h"

#include <algorithm>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QColorSpace>
#include <QComboBox>
#include <QDataStream>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QImageReader>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMovie>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace view
{
namespace
{
QString nativeTitle ( QWidget* widget )
{
#ifdef Q_OS_WIN
    if ( qApp->platformName () == "windows" )
    {
        wchar_t    title[ 512 ]{};
        const auto n = GetWindowTextW ( reinterpret_cast<HWND> ( widget->winId () ), title, 512 );
        if ( n > 0 )
            return QString::fromWCharArray ( title, n );
    }
#endif
    return widget->windowTitle ();
}
void fixture ( const QString& path, QColor c, QSize size = { 360, 540 } )
{
    QImage img ( size, QImage::Format_RGB32 );
    img.fill ( c );
    QPainter p ( &img );
    p.fillRect ( 0, 0, qMax ( 1, size.width () / 3 ), qMax ( 1, size.height () / 3 ), QColor ( 23, 71, 111 ) );
    p.end ();
    QVERIFY2 ( img.save ( path ), qPrintable ( path ) );
}
void snapshot ( QWidget* widget, const QString& file, QWidget* overlay = nullptr, bool nativePixels = false )
{
    auto directory = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
    if ( directory.isEmpty () || !widget )
        return;
    QDir ().mkpath ( directory );
    auto screen = widget->grab ().toImage ();
    if ( overlay )
    {
        QPainter painter ( &screen );
        painter.drawPixmap ( widget->mapFromGlobal ( overlay->mapToGlobal ( QPoint () ) ), overlay->grab () );
    }
    if ( !nativePixels && screen.devicePixelRatio () > 1. )
        screen = screen.scaled ( widget->size (), Qt::KeepAspectRatio, Qt::SmoothTransformation );
    const auto prefix = QByteArray ( QTest::currentDataTag () ) == "light" ? "light-" : "";
    QVERIFY ( screen.save ( QDir ( directory ).filePath ( prefix + file + ".png" ) ) );
}
QByteArray gifData ()
{
    return QByteArray::fromHex (
        "47494638396102000200800000ff00000000ff"
        "21ff0b4e45545343415045322e300301000000"
        "21f904000c0000002c0000000002000200000202845100"
        "21f904000c0000002c00000000020002000002028c53003b"
    );
}
Entry fromPath ( const QString& path )
{
    QFileInfo f ( path );
    return { f.absoluteFilePath (), {}, f.size (), f.lastModified (), {} };
}
QByteArray locationTiff ()
{
    // Synthetic TIFF, 12° 30' S and 45° 15' 22.5" W, no personal photo.
    return QByteArray::fromHex (
        "49492a0008000000010025880400010000001a00000000000000040001000200"
        "0200000053000000020005000300000050000000030002000200000057000000"
        "040005000300000068000000000000000c000000010000001e00000001000000"
        "00000000010000002d000000010000000f000000010000002d00000002000000"
    );
}
} // namespace
class WorkflowTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir    dir;
    QString          gallery, first, second, last, archive;
    QList<QUrl>      mapRequests;
    Q_INVOKABLE void recordMap ( const QUrl& url )
    {
        mapRequests.append ( url );
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        qApp->setApplicationDisplayName ( "AstraView" );
#ifdef ASTRA_VIEW_HDR
        qApp->addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
#endif
        styleApp ();
        QImageReader::setAllocationLimit ( 512 );
        auto logo = qEnvironmentVariable ( "ASTRA_VIEW_ICON" );
        if ( !qEnvironmentVariableIsEmpty ( "ASTRA_VIEW_SHOTS" ) )
            qInfo () << "Device pixel ratio" << qApp->primaryScreen ()->devicePixelRatio () << "Available"
                     << qApp->primaryScreen ()->availableGeometry ().size ();
        if ( !logo.isEmpty () )
            qApp->setWindowIcon ( QIcon ( logo ) );
        gallery = dir.filePath ( "图册" );
        QVERIFY ( QDir ().mkpath ( gallery ) );
        first  = gallery + "/画面 1.png";
        second = gallery + "/画面 2.png";
        last   = gallery + "/画面 10.png";
        fixture ( last, QColor ( "#26af8f" ) );
        fixture ( first, QColor ( "#cf7926" ) );
        fixture ( second, QColor ( "#5b55c9" ) );
        archive = dir.filePath ( "封面 [夜].cbz" );
    }
#ifdef Q_OS_WIN
    void portableStorage ()
    {
        const auto root = dir.filePath ( "便携 应用" );
        QVERIFY ( QDir ().mkpath ( root ) );
        const Storage normal ( root );
        QVERIFY ( !normal.portable );
        QFile marker ( root + "/portable.flag" );
        QVERIFY ( marker.open ( QIODevice::WriteOnly ) );
        marker.close ();
        const Storage portable ( root );
        QVERIFY ( portable.portable );
        QCOMPARE ( portable.config, root + "/Data/view.ini" );
        QCOMPARE ( portable.localData, root + "/Data" );
        QVERIFY ( portable.instance != normal.instance );

        // A blocked Data directory must not cause a fallback to the installed profile.
        QFile blocked ( portable.localData );
        QVERIFY ( blocked.open ( QIODevice::WriteOnly ) );
        blocked.close ();
        QVERIFY ( !portable.prepare () );
        QVERIFY ( blocked.remove () );
        QVERIFY ( portable.prepare () );
        {
            Window w ( portable.config );
            w.prefs.singleInstance = true;
            w.addRecent ( fromPath ( first ) );
            w.saveSettings ();
            QCOMPARE ( w.settings.status (), QSettings::NoError );
        }
        QVERIFY ( QFileInfo ( portable.config ).isFile () );
        Window reopened ( portable.config );
        QVERIFY ( reopened.prefs.singleInstance );
        QCOMPARE ( reopened.recent.size (), 1 );
        QVERIFY ( reopened.recent.first ().contains ( QFileInfo ( first ).fileName () ) );
    }
#endif
    void collectionAndColor ()
    {
        auto c = scan ( { second } );
        sortEntries ( c.entries, Sort::Name, false );
        QCOMPARE ( c.entries.size (), 3 );
        QCOMPARE ( c.entries.first ().path, first );
        QCOMPARE ( c.entries[ 1 ].path, second );
        QCOMPARE ( c.entries.last ().path, last );
        QCOMPARE ( c.currentIndex (), 1 );
        sortEntries ( c.entries, Sort::Name, true );
        QCOMPARE ( c.entries.first ().path, last );
        QCOMPARE ( c.currentIndex (), 1 );
        auto p = readPhoto ( c.entries[ 1 ] );
        QVERIFY2 ( !p.image.isNull (), qPrintable ( p.error ) );
        QCOMPARE ( p.image.size (), QSize ( 360, 540 ) );
        auto thumb = readPhoto ( c.entries[ 1 ], true, 80 );
        QCOMPARE ( thumb.image.height (), 80 );
        auto h = histogram ( p.image );
        QCOMPARE ( h.bins[ 0 ][ 23 ], uint32_t ( 120 * 180 ) );
        QCOMPARE ( h.bins[ 2 ][ 201 ], uint32_t ( 360 * 540 - 120 * 180 ) );
        auto token = std::make_shared<std::atomic_bool> ( true );
        QVERIFY ( scan ( { gallery }, false, token ).cancelled );
        QVERIFY ( readPhoto ( c.entries[ 1 ], true, 0, token ).image.isNull () );
        auto  file = dir.filePath ( "损坏的.png" );
        QFile f ( file );
        QVERIFY ( f.open ( QIODevice::WriteOnly ) );
        f.write ( "bad image" );
        f.close ();
        QVERIFY ( !readPhoto ( fromPath ( file ) ).error.isEmpty () );
        QVERIFY ( scan ( { dir.filePath ( "missing" ) } ).entries.isEmpty () );
    }
    void exifReader ()
    {
        auto tiff = QByteArray::fromHex ( "49492a000800000001000f010200060000001a00000000000000" );
        tiff.append ( "Astra", 6 );
        auto result = readExif ( tiff );
        QCOMPARE ( result.size (), 1 );
        QCOMPARE ( result[ 0 ].second, QStringLiteral ( "Astra" ) );
        auto jpeg = QByteArray::fromHex ( "ffd8ffe10028" );
        jpeg.append ( "Exif\0\0", 6 );
        jpeg += tiff;
        QCOMPARE ( readExif ( jpeg ), result );
        for ( auto fmt : { "PNG", "JPEG" } )
        {
            QBuffer data;
            QVERIFY ( data.open ( QIODevice::WriteOnly ) );
            QVERIFY ( QImage ( first ).save ( &data, fmt ) );
            auto payload = mergeExif ( data.data (), tiff, QSize ( 360, 540 ) );
            QCOMPARE ( readExif ( payload ), result );
            QCOMPARE ( QImage::fromData ( payload ).size (), QSize ( 360, 540 ) );
            QCOMPARE ( exifPayload ( payload ), tiff );
        }
        for ( int n = 0; n < tiff.size (); ++n )
            QVERIFY ( readExif ( tiff.left ( n ) ).isEmpty () );
        tiff[ 18 ] = char ( 255 );
        tiff[ 19 ] = char ( 255 );
        QVERIFY ( readExif ( tiff ).isEmpty () );
    }
    void gpsCoordinates ()
    {
        auto data = locationTiff ();
        QCOMPARE ( exifCoordinates ( data ), "-12.5000000,-45.2562500" );
        auto big = QByteArray::fromHex (
            "4d4d002a00000008000188250004000000010000001a00000000000400010002"
            "000000024e000000000200050000000300000050000300020000000245000000"
            "000400050000000300000068000000000000000c000000010000001e00000001"
            "00000000000000010000002d000000010000000f000000010000002d00000002"
        );
        QCOMPARE ( exifCoordinates ( big ), "12.5000000,45.2562500" );
        for ( auto p : { 18, 36, 48, 60, 72, 80, 88, 104, 120 } )
        {
            auto bad = data;
            bad[ p ] = char ( 255 );
            QVERIFY ( exifCoordinates ( bad ).isEmpty () );
        }
        for ( auto p : { 84, 92, 100, 108, 116, 124 } )
        {
            auto bad = data;
            bad[ p ] = 0;
            QVERIFY ( exifCoordinates ( bad ).isEmpty () );
        }
        for ( int i = 0; i < data.size (); ++i )
            QVERIFY ( exifCoordinates ( data.left ( i ) ).isEmpty () );
    }
    void effectsAndResize ()
    {
        auto    img    = QImage ( second );
        auto    before = img;
        Effects e;
        e.turns  = 1;
        auto rot = view::apply ( img, e );
        QCOMPARE ( rot.size (), QSize ( 540, 360 ) );
        QCOMPARE ( rot.pixelColor ( 539, 0 ), img.pixelColor ( 0, 0 ) );
        e.mirror        = true;
        e.tone.negative = 1;
        auto inverted   = view::apply ( img, e );
        QCOMPARE ( inverted.pixelColor ( 0, 0 ), QColor ( 232, 184, 144 ) );
        QCOMPARE ( img, before );
        e                = {};
        e.tone.grayscale = 1;
        auto gray        = view::apply ( img, e ).pixelColor ( 100, 100 );
        QCOMPARE ( gray.red (), gray.green () );
        QCOMPARE ( gray.green (), gray.blue () );
        QImage alpha ( 2, 1, QImage::Format_RGBA8888 );
        alpha.fill ( QColor ( 21, 32, 87, 71 ) );
        e              = {};
        e.tone.channel = 4;
        QCOMPARE ( view::apply ( alpha, e ).pixelColor ( 0, 0 ), QColor ( 71, 71, 71, 255 ) );
        Conversion o;
        o.size   = QSize ( 100, 100 );
        o.resize = Resize::Inside;
        QCOMPARE ( resizeTo ( img, o ).size (), QSize ( 67, 100 ) );
        o.resize    = Resize::Pad;
        auto padded = resizeTo ( img, o );
        QCOMPARE ( padded.size (), QSize ( 100, 100 ) );
        QCOMPARE ( padded.pixelColor ( 0, 0 ), QColor ( Qt::white ) );
        o.resize = Resize::Fill;
        QCOMPARE ( resizeTo ( img, o ).size (), QSize ( 100, 100 ) );
        o.resize = Resize::Stretch;
        QCOMPARE ( resizeTo ( img, o ).size (), QSize ( 100, 100 ) );
        o.resize = Resize::Width;
        QCOMPARE ( resizeTo ( img, o ).size (), QSize ( 100, 150 ) );
        o.size    = QSize ( 65535, 65535 );
        o.enlarge = true;
        QVERIFY ( resizeTo ( img, o ).isNull () );
    }
    void safeBatch ()
    {
        Conversion options;
        options.destination = dir.filePath ( "导出" );
        QVERIFY ( QDir ().mkpath ( options.destination ) );
        options.format = "jpg";
        options.prefix = "../file\\";
        options.resize = Resize::Width;
        options.size   = QSize ( 80, 100 );
        options.rotate = 1;
        auto a         = convertOne ( fromPath ( second ), options );
        QVERIFY2 ( a.error.isEmpty (), qPrintable ( a.error ) );
        auto preview = previewOne ( fromPath ( second ), options );
        QCOMPARE ( preview.bytes, QFileInfo ( a.path ).size () );
        QCOMPARE ( preview.image.size (), QSize ( 80, 53 ) );
        QCOMPARE ( preview.filename, QFileInfo ( a.path ).fileName () );
        auto b = convertOne ( fromPath ( second ), options );
        QVERIFY2 ( b.error.isEmpty (), qPrintable ( b.error ) );
        QVERIFY ( a.path != b.path );
        QCOMPARE ( QFileInfo ( a.path ).absolutePath (), options.destination );
        QCOMPARE ( QFileInfo ( b.path ).absolutePath (), options.destination );
        auto img = QImage ( a.path );
        QCOMPARE ( img.size (), QSize ( 80, 53 ) );
        QVERIFY ( img.pixelColor ( 0, 0 ).blue () > 160 );
        QCOMPARE ( QImage ( second ).size (), QSize ( 360, 540 ) );
        auto token = std::make_shared<std::atomic_bool> ( true );
        QVERIFY ( convertOne ( fromPath ( second ), options, token ).path.isEmpty () );
        QCOMPARE ( QDir ( options.destination ).entryList ( QDir::Files ).size (), 2 );
        options.format = "../png";
        QVERIFY ( convertOne ( fromPath ( second ), options ).path.isEmpty () );
    }
    void interpolation ()
    {
        QImage flat ( 260, 179, QImage::Format_RGBA8888 );
        flat.fill ( QColor ( 110, 185, 239, 255 ) );
        for ( int method = 0; method < 3; ++method )
        {
            auto scaled = resamplePhoto ( flat, QSize ( 59, 57 ), method, 20 );
            QVERIFY ( !scaled.isNull () );
            QCOMPARE ( scaled.size (), QSize ( 59, 57 ) );
            auto center = scaled.pixelColor ( 28, 28 );
            QVERIFY ( qAbs ( center.red () - 110 ) <= 2 && qAbs ( center.blue () - 239 ) <= 2 );
            auto large = resamplePhoto ( flat, QSize ( 589, 303 ), method, 0 );
            QCOMPARE ( large.size (), QSize ( 589, 303 ) );
            QVERIFY ( qAbs ( large.pixelColor ( 0, 0 ).green () - 185 ) <= 2 );
        }
        flat.setPixelColor ( 3, 3, QColor ( 145, 183, 200, 255 ) );
        auto weak   = resamplePhoto ( flat, flat.size (), 1, 15 );
        auto strong = resamplePhoto ( flat, flat.size (), 1, 60 );
        QVERIFY ( weak.pixelColor ( 3, 3 ).red () > flat.pixelColor ( 3, 3 ).red () );
        QVERIFY ( weak.pixelColor ( 3, 3 ).red () < strong.pixelColor ( 3, 3 ).red () );
    }
    void archiveRoundtrip ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip not installed" );
        QProcess p;
        p.setWorkingDirectory ( gallery );
        p.start ( codecPath (), { "a", "-tzip", archive, "*.png" } );
        QVERIFY ( p.waitForFinished ( 10000 ) );
        QCOMPARE ( p.exitCode (), 0 );
        auto c = scan ( { archive } );
        QCOMPARE ( c.entries.size (), 3 );
        sortEntries ( c.entries, Sort::Name, false );
        QCOMPARE ( c.entries[ 0 ].member, QString ( "画面 1.png" ) );
        auto page = readPhoto ( c.entries[ 1 ] );
        QVERIFY2 ( !page.image.isNull (), qPrintable ( page.error ) );
        QCOMPARE ( page.image, QImage ( second ) );
        {
            Converter exportPage ( nullptr, c.entries, 1, {}, true );
            exportPage.show ();
            auto mode   = exportPage.findChild<QComboBox*> ( "destinationMode" );
            auto resize = exportPage.findChild<QComboBox*> ( "resizeMode" );
            auto sub    = exportPage.findChild<QLineEdit*> ( "outputSubfolder" );
            auto target = exportPage.findChild<QLineEdit*> ( "outputPreview" );
            auto start  = exportPage.findChild<QPushButton*> ( "convertStart" );
            auto open   = exportPage.findChild<QPushButton*> ( "showOutput" );
            QVERIFY ( mode && resize && sub && target && start && open );
            resize->setCurrentIndex ( int ( Resize::Original ) );
            mode->setCurrentIndex ( 2 );
            sub->setText ( "包旁导出" );
            const auto path = dir.filePath ( "包旁导出/AstraView_画面 2.png" );
            QTRY_COMPARE ( QDir::fromNativeSeparators ( target->text () ), path );
            QTest::mouseClick ( start, Qt::LeftButton );
            QTRY_VERIFY ( open->isVisible () );
            QCOMPARE ( QImage ( path ), QImage ( second ) );
        }
        c.entries[ 0 ].bytes += 1;
        QVERIFY ( readPhoto ( c.entries[ 0 ] ).image.isNull () );
        QString cfg = dir.filePath ( "archive.ini" );
        {
            Window w ( cfg );
            w.show ();
            w.open ( { archive } );
            QTRY_VERIFY ( w.loaded () );
            w.navigate ( 2 );
            QTRY_VERIFY ( w.loaded () );
            QCOMPARE ( w.pageIndex (), 2 );
            w.close ();
        }
        Window again ( cfg );
        again.show ();
        again.open ( { archive } );
        QTRY_VERIFY ( again.loaded () );
        QCOMPARE ( again.pageIndex (), 2 );
        again.close ();
    }
    void encryptedArchives ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip not installed" );
        for ( const auto& fmt : { QString ( "zip" ), QString ( "7z" ) } )
        {
            const auto target   = dir.filePath ( "密码." + fmt );
            auto       password = QString::number ( QRandomGenerator::system ()->generate64 (), 16 );
            // 7-Zip's AES ZIP writer restricts new passwords to ASCII.
            if ( fmt == "7z" )
                password += "密";
            QProcess writer;
            writer.setWorkingDirectory ( gallery );
            writer.start (
                codecPath (),
                { "a",
                    "-t" + fmt,
                    "-sccUTF-8",
                    "-bd",
                    "-p",
                    fmt == "7z" ? "-mhe=on" : "-mem=AES256",
                    target,
                    QFileInfo ( first ).fileName () }
            );
            QVERIFY ( writer.waitForStarted ( 5000 ) );
            writer.write ( ( password + "\n" ).toUtf8 ().repeated ( 2 ) );
            writer.closeWriteChannel ();
            QVERIFY ( writer.waitForFinished ( 10000 ) );
            QCOMPARE ( writer.exitCode (), 0 );
            auto locked = scan ( { target } );
            QCOMPARE ( locked.lockedArchive, target );
            QVERIFY ( locked.entries.isEmpty () );
            auto skipped = scan ( { target }, false, {}, { { target, Secret{} } } );
            QVERIFY ( skipped.lockedArchive.isEmpty () );
            QVERIFY ( skipped.entries.isEmpty () );
            auto answer   = std::make_shared<ArchivePassword> ( password );
            auto unlocked = scan ( { target }, false, {}, { { target, answer } } );
            QVERIFY2 ( unlocked.lockedArchive.isEmpty (), qPrintable ( unlocked.error ) );
            QCOMPARE ( unlocked.entries.size (), 1 );
            auto photo = readPhoto ( unlocked.entries[ 0 ] );
            QVERIFY2 ( !photo.image.isNull (), qPrintable ( photo.error ) );
            QCOMPARE ( photo.image, QImage ( first ) );
            auto   config = dir.filePath ( "encrypted-" + fmt + ".ini" );
            Window w ( config );
            w.show ();
            QTimer reply;
            connect (
                &reply,
                &QTimer::timeout,
                &w,
                [ & ]
                {
                    auto dialog = qobject_cast<QInputDialog*> ( qApp->activeModalWidget () );
                    if ( !dialog || dialog->objectName () != "archivePassword" )
                        return;
                    dialog->setTextValue ( password );
                    dialog->accept ();
                    reply.stop ();
                }
            );
            reply.start ( 60 );
            w.open ( { target } );
            QTRY_VERIFY_WITH_TIMEOUT ( w.loaded (), 6000 );
            QCOMPARE ( w.surface ()->displayed (), QImage ( first ) );
            w.addBookmark ( false );
            QCOMPARE ( w.favorites.size (), 1 );
            QVERIFY ( !w.favorites.first ().contains ( QFileInfo ( first ).fileName () ) );
            w.close ();
            QFile settings ( config );
            QVERIFY ( settings.open ( QIODevice::ReadOnly ) );
            auto bytes = settings.readAll ();
            QVERIFY ( !bytes.contains ( password.toUtf8 () ) );
            QVERIFY ( !bytes.contains ( QFileInfo ( first ).fileName ().toUtf8 () ) );
        }
    }
    void inputDialogButtons ()
    {
        Window w ( dir.filePath ( "inputs.ini" ) );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        int    answered = 0;
        QTimer reply;
        connect (
            &reply,
            &QTimer::timeout,
            &w,
            [ & ]
            {
                auto prompt = w.findChild<QInputDialog*> ();
                if ( !prompt || !prompt->isVisible () )
                    return;
                reply.stop ();
                // An assertion in the nested event loop should still close the dialog.
                const auto close = qScopeGuard (
                    [ prompt ]
                    {
                        if ( prompt->isVisible () )
                            prompt->reject ();
                    }
                );
                auto box = prompt->findChild<QDialogButtonBox*> ();
                QVERIFY ( box );
                auto ok     = box->button ( QDialogButtonBox::Ok );
                auto cancel = box->button ( QDialogButtonBox::Cancel );
                QVERIFY ( ok && cancel && ok->isVisible () && cancel->isVisible () );
                const bool password = prompt->objectName () == "archivePassword";
                QCOMPARE ( ok->text (), "确定" );
                QCOMPARE ( cancel->text (), password ? "跳过" : "取消" );
                QCOMPARE ( ok->size (), cancel->size () );
                QVERIFY ( ok->height () >= 32 );
                // Catch style changes that replace our glyphs with stock arrows.
                const auto image = [] ( const QIcon& icon )
                {
                    return icon.pixmap ( 18, 18 ).toImage ();
                };
                QCOMPARE ( image ( ok->icon () ), image ( icon ( Glyph::Check, QColor ( "#10283b" ) ) ) );
                QCOMPARE ( image ( cancel->icon () ), image ( icon ( Glyph::Close, QColor ( "#eef2f4" ) ) ) );
                if ( prompt->inputMode () == QInputDialog::DoubleInput )
                {
                    prompt->setDoubleValue ( 123.45 );
                    snapshot ( prompt, "input-zoom" );
                }
                else if ( prompt->inputMode () == QInputDialog::IntInput )
                {
                    prompt->setIntValue ( 42 );
                    snapshot ( prompt, "input-slide" );
                }
                else if ( password )
                {
                    QCOMPARE ( prompt->textEchoMode (), QLineEdit::Password );
                    snapshot ( prompt, "input-password" );
                }
                else
                {
                    QCOMPARE ( prompt->textValue (), QFileInfo ( first ).fileName () );
                    snapshot ( prompt, "input-rename" );
                    prompt->setTextValue ( "已取消.png" );
                }
                ++answered;
                QTest::mouseClick ( prompt->inputMode () == QInputDialog::TextInput ? cancel : ok, Qt::LeftButton );
            }
        );
        reply.start ( 30 );
        w.rename ();
        QVERIFY ( QFileInfo::exists ( first ) );
        reply.start ( 30 );
        w.showZoom ();
        QTRY_VERIFY ( qAbs ( w.surface ()->zoom () - 1.2345 ) < .001 );
        reply.start ( 30 );
        auto timer = w.actions.value ( "timer" );
        QVERIFY ( timer && timer->isEnabled () );
        timer->trigger ();
        QCOMPARE ( w.slideTimer.interval (), 42000 );
        w.slide ( 0 );
        reply.start ( 30 );
        QVERIFY ( !passwordPrompt ( &w, "图集.cbz", false ) );
        QCOMPARE ( answered, 4 );
    }
    void liveControls ()
    {
        Window w ( dir.filePath ( "controls.ini" ) );
        w.resize ( 840, 640 );
        w.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &w ) );
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( w.pageIndex (), 0 );
        auto c = w.surface ();
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_Right );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QCOMPARE ( w.fileLabel (), QFileInfo ( second ).fileName () );
        QTest::keyClick ( c, Qt::Key_End );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 2 );
        QTest::keyClick ( c, Qt::Key_Home );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        QTest::keyClick ( c, Qt::Key_0 );
        QTRY_VERIFY ( qAbs ( c->zoom () - 1. ) < .002 );
        QTest::keyClick ( c, Qt::Key_8 );
        QTRY_COMPARE ( c->mode (), Mode::Width );
        auto ratio = c->zoom ();
        QTest::keyClick ( c, Qt::Key_Equal );
        QTRY_VERIFY ( c->zoom () > ratio * 1.19 );
        auto previous = c->position ();
        QTest::mousePress ( c, Qt::LeftButton, Qt::NoModifier, QPoint ( 370, 330 ) );
        QTest::mouseMove ( c, QPoint ( 320, 270 ) );
        QTest::mouseRelease ( c, Qt::LeftButton, Qt::NoModifier, QPoint ( 320, 270 ) );
        QVERIFY ( c->position () != previous );
        QTest::keyClick ( c, Qt::Key_9 );
        QTest::keyClick ( c, Qt::Key_Right, Qt::AltModifier );
        QTRY_COMPARE ( c->displayed ().size (), QSize ( 540, 360 ) );
        QTest::keyClick ( c, Qt::Key_Up, Qt::AltModifier );
        QTRY_COMPARE ( c->displayed ().size (), QSize ( 360, 540 ) );
        QTest::keyClick ( c, Qt::Key_I, Qt::ControlModifier );
        QTRY_COMPARE ( c->displayed ().pixelColor ( 0, 0 ), QColor ( 232, 184, 144 ) );
        QTest::keyClick ( c, Qt::Key_R, Qt::ControlModifier );
        QTRY_COMPARE ( c->displayed ().pixelColor ( 0, 0 ), QColor ( 23, 71, 111 ) );
        QTest::keyClick ( c, Qt::Key_Tab );
        QTRY_VERIFY ( w.exif->isVisible () );
        QTest::keyClick ( c, Qt::Key_Tab );
        QTRY_VERIFY ( !w.exif->isVisible () );
        QTest::keyClick ( c, Qt::Key_C );
        QVERIFY ( c->cropping () );
        auto pos = c->rect ().center ();
        QTest::mousePress ( c, Qt::LeftButton, Qt::NoModifier, pos - QPoint ( 10, 10 ) );
        QTest::mouseMove ( c, pos + QPoint ( 40, 50 ) );
        QTest::mouseRelease ( c, Qt::LeftButton, Qt::NoModifier, pos + QPoint ( 40, 50 ) );
        QVERIFY ( !c->selection ().isEmpty () );
        QTest::keyClick ( c, Qt::Key_Escape );
        QVERIFY ( !c->cropping () );
        QTest::keyClick ( c, Qt::Key_T );
        QTRY_VERIFY ( w.strip->isVisible () );
        w.popBar ( false, true );
        QVERIFY ( !w.strip->geometry ().intersects ( w.bottom->geometry () ) );
        QTest::qWait ( 150 );
        snapshot ( &w, "10-strip" );
        QTest::keyClick ( c, Qt::Key_7 );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( w.shownCount, 1 );
        QTest::keyClick ( c, Qt::Key_Right );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QCOMPARE ( w.shownCount, 2 );
        QTest::keyClick ( c, Qt::Key_6 );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( c->mode (), Mode::PairRtl );
        QTest::keyClick ( c, Qt::Key_5 );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( c->mode (), Mode::Scroll );
        QTest::keyClick ( c, Qt::Key_Home );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        for ( int i = 0; i < 6 && w.pageIndex () == 0; ++i )
            QTest::keyClick ( c, Qt::Key_PageDown );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () > 0 );
        QTest::mouseClick ( c, Qt::MiddleButton );
        QTRY_VERIFY ( w.loaded () && w.prefs.mode == Mode::Actual && c->mode () == Mode::Actual );
        QTest::mouseClick ( c, Qt::MiddleButton );
        QTRY_VERIFY ( w.loaded () && w.prefs.mode == Mode::Fit && c->mode () == Mode::Fit );
        QTest::keyClick ( c, Qt::Key_9 );
        QTRY_VERIFY ( w.loaded () );
        QTest::keyClick ( c, Qt::Key_F11 );
        QTRY_VERIFY ( w.isFullScreen () );
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_Escape );
        QTRY_VERIFY ( !w.isFullScreen () );
        w.navigate ( 0 );
        QTRY_VERIFY ( w.loaded () );
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_1, Qt::ControlModifier );
        QTRY_VERIFY_WITH_TIMEOUT ( w.pageIndex () != 0, 3200 );
        QTest::keyClick ( c, Qt::Key_0, Qt::ControlModifier );
        QVERIFY ( !w.slideTimer.isActive () );
        w.close ();
    }
    void layeredDocuments ()
    {
        for ( int compression = 0; compression < 4; ++compression )
        {
            const bool large = compression & 1;
            const int  depth = compression == 3 ? 16 : 8;
            const auto path =
                dir.filePath ( QString ( "合成图-%1.%2" ).arg ( compression ).arg ( large ? "psb" : "psd" ) );
            QByteArray  document;
            QDataStream stream ( &document, QIODevice::WriteOnly );
            stream.writeRawData ( "8BPS", 4 );
            stream << quint16 ( large ? 2 : 1 ) << quint32 ( 0 ) << quint16 ( 0 ) << quint16 ( 3 ) << quint32 ( 2 )
                   << quint32 ( 3 ) << quint16 ( depth ) << quint16 ( 3 ) << quint32 ( 0 ) << quint32 ( 0 );
            if ( large )
                stream << quint64 ( 0 );
            else
                stream << quint32 ( 0 );
            stream << quint16 ( compression );
            QByteArray pixels;
            for ( int channel = 0; channel < 3; ++channel )
                for ( int y = 0; y < 2; ++y )
                {
                    int previous = 0;
                    if ( compression == 1 )
                    {
                        if ( large )
                            stream << quint32 ( 4 );
                        else
                            stream << quint16 ( 4 );
                        pixels.append ( char ( 2 ) );
                    }
                    for ( int x = 0; x < 3; ++x )
                    {
                        int v = 10 + channel * 60 + y * 12 + x * 8;
                        if ( depth == 16 )
                        {
                            quint16 value = quint16 ( ( v - previous ) * 257 );
                            pixels.append ( char ( value >> 8 ) );
                            pixels.append ( char ( value & 255 ) );
                        }
                        else
                            pixels.append ( char ( v ) );
                        previous = v;
                    }
                }
            document.append ( compression > 1 ? qCompress ( pixels ).mid ( 4 ) : pixels );
            auto write = [ & ] ( const QByteArray& bytes )
            {
                QFile f ( path );
                return f.open ( QIODevice::WriteOnly ) && f.write ( bytes ) == bytes.size ();
            };
            QVERIFY ( write ( document ) );
            auto data = readPhoto ( fromPath ( path ) );
            QVERIFY2 ( !data.image.isNull (), qPrintable ( data.error ) );
            QCOMPARE ( data.format, large ? "PSB" : "PSD" );
            QCOMPARE ( data.image.size (), QSize ( 3, 2 ) );
            QCOMPARE ( data.image.pixelColor ( 2, 1 ), QColor ( 38, 98, 158 ) );
            auto thumb = readPhoto ( fromPath ( path ), true, 1 );
            QCOMPARE ( thumb.image.size (), QSize ( 1, 1 ) );
            QVERIFY ( write ( document.chopped ( 2 ) ) );
            QVERIFY ( readPhoto ( fromPath ( path ) ).image.isNull () );
        }
    }
    void clipCanvas ()
    {
        // Two SQLite pages, CanvasPreview(Id INTEGER PRIMARY KEY, ImageData BLOB).
        // The single row has a 512-byte placeholder for a generated PNG preview.
        auto db = qUncompress (
            QByteArray::fromBase64 (
                "AAAIAHjaCw70ySxJVUjLL8pNLFEwZmBhYGRkcFBQYIAAJgYEYARiFjQ+"
                "UYAXpJh5CgMQjYJRMAoIgCxGdnF1dcZG4ZLEpJxU58S8ssTigKLUsszUchQOk3OQq2OIq0KIo5OPqwKKlIKGZ4qCp1+"
                "Iq7trkEJAkKevY1CkgrdrpI6CZ25ieqpLYkmigpOPv5MmOG8y/mQAolEwkkALCyMLQwfPaECMbAAA8xwsKQ=="
            )
        );
        QCOMPARE ( db.size (), 2048 );
        QImage picture ( 11, 9, QImage::Format_RGB32 );
        picture.fill ( QColor ( "#59b7c3" ) );
        QByteArray png;
        QBuffer    image ( &png );
        QVERIFY ( image.open ( QIODevice::WriteOnly ) );
        QVERIFY ( picture.save ( &image, "PNG" ) );
        image.close ();
        QVERIFY ( png.size () < 512 );
        db.replace ( db.size () - 512, png.size (), png );
        auto  path = dir.filePath ( "画布.clip" );
        QFile file ( path );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        QDataStream stream ( &file );
        stream.writeRawData ( "CSFCHUNK", 8 );
        stream << quint64 ( 76 + db.size () ) << quint64 ( 24 );
        stream.writeRawData ( "CHNKHead", 8 );
        stream << quint64 ( 4 ) << quint32 ( 1 );
        stream.writeRawData ( "CHNKSQLi", 8 );
        stream << quint64 ( db.size () );
        file.write ( db );
        stream.writeRawData ( "CHNKFoot", 8 );
        stream << quint64 ( 0 );
        file.close ();
        auto preview = readPhoto ( fromPath ( path ) );
        QVERIFY2 ( !preview.image.isNull (), qPrintable ( preview.error ) );
        QCOMPARE ( preview.format, "CLIP" );
        QCOMPARE ( preview.image, picture );
        auto sibling = dir.filePath ( "画布.jpg" );
        fixture ( sibling, Qt::red, QSize ( 56, 40 ) );
        Window w ( dir.filePath ( "groups.ini" ) );
        w.show ();
        w.actions[ "artGroup2" ]->trigger ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.fileLabel () == "画布.jpg" );
        QCOMPARE ( w.surface ()->displayed ().size (), QSize ( 56, 40 ) );
        w.actions[ "artGroup1" ]->trigger ();
        QTRY_VERIFY ( w.loaded () && w.fileLabel () == "画布.clip" );
        QCOMPARE ( w.surface ()->displayed (), picture );
        w.close ();
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        file.write ( "CSFCHUNK" );
        file.close ();
        QVERIFY ( readPhoto ( fromPath ( path ) ).image.isNull () );
    }
    void multiPage ()
    {
        if ( !imageExtensions ().contains ( "tiff" ) )
            QSKIP ( "Qt TIFF plugin unavailable" );
        auto  path = dir.filePath ( "两页文档.tiff" );
        QFile f ( path );
        QVERIFY ( f.open ( QIODevice::WriteOnly ) );
        QDataStream stream ( &f );
        stream.setByteOrder ( QDataStream::LittleEndian );
        stream << quint16 ( 0x4949 ) << quint16 ( 42 ) << quint32 ( 8 );
        auto tag = [ & ] ( int key, int type, int value )
        {
            stream << quint16 ( key ) << quint16 ( type ) << quint32 ( 1 ) << quint32 ( value );
        };
        for ( int i = 0; i < 2; ++i )
        {
            stream << quint16 ( 9 );
            tag ( 256, 4, 1 );
            tag ( 257, 4, 1 );
            tag ( 258, 3, 8 );
            tag ( 259, 3, 1 );
            tag ( 262, 3, 1 );
            tag ( 273, 4, 236 + i );
            tag ( 277, 3, 1 );
            tag ( 278, 4, 1 );
            tag ( 279, 4, 1 );
            stream << quint32 ( i ? 0 : 122 );
        }
        stream << quint8 ( 201 ) << quint8 ( 54 );
        f.close ();
        auto entry = fromPath ( path );
        auto image = readPhoto ( entry );
        QVERIFY2 ( !image.image.isNull (), qPrintable ( image.error ) );
        QCOMPARE ( image.frames, 2 );
        QVERIFY ( !image.animated );
        QCOMPARE ( image.image.pixelColor ( 0, 0 ).red (), 201 );
        Window w ( dir.filePath ( "multipage.ini" ) );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.animBar->isVisible () );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QVERIFY ( w.playFrame->isHidden () );
        QTest::keyClick ( w.surface (), Qt::Key_Period );
        QTRY_VERIFY ( w.loaded () && w.photo.page == 1 );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 0, 0 ).red (), 54 );
        QCOMPARE ( w.frameSlider->value (), 1 );
        w.frameSlider->setValue ( 0 );
        QTRY_VERIFY ( w.loaded () && w.photo.page == 0 );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 0, 0 ).red (), 201 );
        w.close ();
    }
#ifdef ASTRA_VIEW_HDR
    void avifFrames ()
    {
        const auto path = QFINDTESTDATA ( "avif/motion.avif" );
        QVERIFY ( !path.isEmpty () );
        QVERIFY ( imageExtensions ().contains ( "avifs" ) );
        QVERIFY ( QMovie::supportedFormats ().contains ( "avif" ) );
        QFile file ( path );
        QVERIFY ( file.open ( QIODevice::ReadOnly ) );
        QByteArray bytes = file.readAll ();
        QBuffer    stream ( &bytes );
        QVERIFY ( stream.open ( QIODevice::ReadOnly ) );
        QImageReader r ( &stream );
        QVERIFY ( r.canRead () );
        QVERIFY ( r.supportsAnimation () );
        QCOMPARE ( r.imageCount (), 3 );
        QCOMPARE ( r.size (), QSize ( 96, 64 ) );
        QCOMPARE ( r.loopCount (), -1 );
        QCOMPARE ( r.currentImageNumber (), -1 );
        constexpr int delays[] = { 180, 320, 240 };
        for ( int i = 0; i < 3; ++i )
        {
            QVERIFY ( r.canRead () );
            const auto image = r.read ();
            QCOMPARE ( image.size (), QSize ( 96, 64 ) );
            const auto color = image.pixelColor ( 48, 32 );
            const int  rgb[] = { color.red (), color.green (), color.blue () };
            QVERIFY ( rgb[ i ] > 220 );
            QCOMPARE ( color.alpha (), 64 * ( i + 1 ) );
            QCOMPARE ( r.currentImageNumber (), i );
            QCOMPARE ( r.nextImageDelay (), delays[ i ] );
        }
        QVERIFY ( !r.canRead () );
        QVERIFY ( r.read ().isNull () );
        QVERIFY ( !r.jumpToImage ( -1 ) );
        QVERIFY ( !r.jumpToImage ( 3 ) );
        QVERIFY ( r.jumpToImage ( 0 ) );
        QVERIFY ( r.read ().pixelColor ( 48, 32 ).red () > 220 );
        QVERIFY ( r.jumpToNextImage () );
        QVERIFY ( r.read ().pixelColor ( 48, 32 ).green () > 220 );
        QVERIFY ( r.jumpToImage ( 2 ) );
        QVERIFY ( r.read ().pixelColor ( 48, 32 ).blue () > 220 );
        QVERIFY ( !r.jumpToNextImage () );
        const auto thumb = readPhoto ( fromPath ( path ), true, 48 );
        QCOMPARE ( thumb.image.size (), QSize ( 48, 32 ) );
        QVERIFY ( !thumb.animated );
        QVERIFY ( thumb.image.pixelColor ( 24, 16 ).red () > 220 );
        QCOMPARE ( thumb.image.pixelColor ( 24, 16 ).alpha (), 64 );

        const auto   single = QFINDTESTDATA ( "avif/still.avif" );
        QImageReader still ( single );
        QVERIFY ( still.canRead () );
        QCOMPARE ( still.imageCount (), 1 );
        QVERIFY ( !still.supportsAnimation () );
        QCOMPARE ( still.read ().pixelColor ( 48, 32 ).alpha (), 64 );
        QVERIFY ( !still.canRead () );
        QVERIFY ( !readPhoto ( fromPath ( single ) ).animated );
        // Same AV1 tracks with a still poster as primary brand and one playthrough.
        auto once = bytes;
        once.replace ( 8, 4, "avif" );
        once.replace ( QByteArray ( "elst\1\0\0\1", 8 ), QByteArray ( "elst\1\0\0\0", 8 ) );
        QBuffer limited ( &once );
        QVERIFY ( limited.open ( QIODevice::ReadOnly ) );
        QImageReader singlePass ( &limited );
        QCOMPARE ( singlePass.imageCount (), 3 );
        QCOMPARE ( singlePass.loopCount (), 0 );
        QVERIFY ( singlePass.jumpToImage ( 1 ) );
        QVERIFY ( singlePass.read ().pixelColor ( 48, 32 ).green () > 220 );

        bytes.chop ( 32 );
        QBuffer truncated ( &bytes );
        QVERIFY ( truncated.open ( QIODevice::ReadOnly ) );
        QImageReader damaged ( &truncated, "avif" );
        QVERIFY ( !damaged.jumpToImage ( 2 ) || damaged.read ().isNull () );
    }
    void avifUncached ()
    {
        QFile f ( QFINDTESTDATA ( "avif/motion.avif" ) );
        QVERIFY ( f.open ( QIODevice::ReadOnly ) );
        QBuffer input;
        input.setData ( f.readAll () );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        QMovie movie ( &input );
        movie.setCacheMode ( QMovie::CacheNone );
        movie.start ();
        movie.setPaused ( true );
        QCOMPARE ( movie.frameCount (), 3 );
        QVERIFY ( movie.jumpToFrame ( 2 ) );
        QVERIFY ( movie.currentImage ().pixelColor ( 48, 32 ).blue () > 220 );
        QVERIFY ( movie.jumpToFrame ( 1 ) );
        QVERIFY ( movie.currentImage ().pixelColor ( 48, 32 ).green () > 220 );
        movie.setPaused ( false );
        QTRY_COMPARE ( movie.currentFrameNumber (), 0 );
        QVERIFY ( movie.currentImage ().pixelColor ( 48, 32 ).red () > 220 );
    }
    void avifPlayback ()
    {
        const auto path = dir.filePath ( "animated.avifs" );
        QVERIFY ( QFile::copy ( QFINDTESTDATA ( "avif/motion.avif" ), path ) );
        auto data = readPhoto ( fromPath ( path ) );
        QVERIFY ( data.animated );
        QCOMPARE ( data.frames, 3 );
        Window w ( dir.filePath ( "avif.ini" ) );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.movie );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 1 );
        QTest::keyClick ( w.surface (), Qt::Key_P );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        QCOMPARE ( w.frameSlider->value (), 1 );
        QVERIFY ( w.surface ()->displayed ().pixelColor ( 48, 32 ).green () > 220 );
        snapshot ( &w, "avif-paused" );
        QTest::keyClick ( w.surface (), Qt::Key_Comma );
        QCOMPARE ( w.movie->currentFrameNumber (), 0 );
        QVERIFY ( w.surface ()->displayed ().pixelColor ( 48, 32 ).red () > 220 );
        QTest::keyClick ( w.surface (), Qt::Key_Comma );
        QCOMPARE ( w.movie->currentFrameNumber (), 2 );
        QVERIFY ( w.surface ()->displayed ().pixelColor ( 48, 32 ).blue () > 220 );
        QTest::keyClick ( w.surface (), Qt::Key_Period );
        QCOMPARE ( w.movie->currentFrameNumber (), 0 );
        w.frameSlider->setValue ( 2 );
        QCOMPARE ( w.movie->currentFrameNumber (), 2 );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        QTest::keyClick ( w.surface (), Qt::Key_P );
        QCOMPARE ( w.movie->state (), QMovie::Running );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 0 );
        w.close ();
    }
    void avifHdrFrames ()
    {
        const auto path = dir.filePath ( "animated-pq.avifs" );
        QVERIFY ( QFile::copy ( QFINDTESTDATA ( "avif/pq.avif" ), path ) );
        const auto photo = readPhoto ( fromPath ( path ) );
        QCOMPARE ( photo.format, QString ( "AVIF" ) );
        QVERIFY ( hdr::supported ( photo.hdrSource ) );
        QImageReader reader ( path );
        QCOMPARE ( reader.imageCount (), 3 );
        QVERIFY ( reader.supportsAnimation () );
        QVERIFY ( reader.jumpToImage ( 1 ) );
        const auto raw = reader.read ();
        QVERIFY ( hdr::supported ( raw ) );
        QCOMPARE ( reader.nextImageDelay (), 200 );
        const auto expected = hdr::convert ( raw );
        Window     w ( dir.filePath ( "avif-hdr.ini" ) );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.movie );
        w.seekFrame ( 1 );
        QCOMPARE ( w.movie->currentFrameNumber (), 1 );
        const auto actual = w.surface ()->displayed ();
        QCOMPARE ( actual.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QCOMPARE ( actual, expected );
        w.seekFrame ( 2 );
        w.seekFrame ( 0 );
        QCOMPARE ( w.surface ()->displayed (), w.photo.image );
        w.toggleMovie ();
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 2 );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 0 );
        QCOMPARE ( w.surface ()->displayed (), w.photo.image );
        w.close ();
    }
#endif
    void apngCompositing ()
    {
        QVERIFY ( QMovie::supportedFormats ().contains ( "apng" ) );
        auto    bytes = fixtures::apng ( false, 3 );
        QBuffer stream ( &bytes );
        QVERIFY ( stream.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &stream, "apng" );
        QVERIFY ( reader.canRead () );
        QVERIFY ( reader.supportsAnimation () );
        QCOMPARE ( reader.imageCount (), 4 );
        QCOMPARE ( reader.loopCount (), 2 );
        QCOMPARE ( reader.size (), QSize ( 420, 260 ) );
        const QColor base ( 26, 62, 99 );
        const auto   firstFrame = reader.read ();
        QCOMPARE ( firstFrame.pixelColor ( 12, 12 ), base );
        QCOMPARE ( firstFrame.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QCOMPARE ( reader.nextImageDelay (), 180 );
        const auto over = reader.read ();
        QCOMPARE ( reader.nextImageDelay (), 320 );
        const auto blend = over.pixelColor ( 12, 12 );
        QVERIFY (
            qAbs ( blend.red () - 135 ) <= 1 && qAbs ( blend.green () - 89 ) <= 1 && qAbs ( blend.blue () - 62 ) <= 1
        );
        QCOMPARE ( blend.alpha (), 255 );
        const auto replace = reader.read ();
        QCOMPARE ( reader.nextImageDelay (), 240 );
        QCOMPARE ( replace.pixelColor ( 12, 12 ), base );
        QCOMPARE ( replace.pixelColor ( 152, 12 ), QColor ( 37, 220, 163, 198 ) );
        const auto clear = reader.read ();
        QCOMPARE ( reader.nextImageDelay (), 125 );
        QCOMPARE ( clear.pixelColor ( 12, 12 ), base );
        QCOMPARE ( clear.pixelColor ( 152, 12 ).alpha (), 0 );
        QCOMPARE ( clear.pixelColor ( 292, 12 ).alpha (), 0 );
        QCOMPARE ( clear.pixelColor ( 350, 130 ), QColor ( "#fcb834" ) );
        QVERIFY ( !reader.canRead () );
        QVERIFY ( !reader.jumpToImage ( 4 ) );
        QVERIFY ( reader.jumpToImage ( 1 ) );
        QCOMPARE ( reader.read (), over );
        QVERIFY ( reader.jumpToNextImage () );
        QCOMPARE ( reader.read (), replace );
        QVERIFY ( reader.jumpToImage ( 0 ) );
        QCOMPARE ( reader.read (), firstFrame );
        QVERIFY ( reader.jumpToImage ( 3 ) );
        QCOMPARE ( reader.read (), clear );

        auto    invalid = fixtures::apng ( false, 1, true );
        QBuffer corrupt ( &invalid );
        QVERIFY ( corrupt.open ( QIODevice::ReadOnly ) );
        QImageReader bad ( &corrupt, "apng" );
        QVERIFY ( !bad.canRead () );
        auto broken = fixtures::apng ();
        broken[ broken.indexOf ( "fdAT" ) + 8 ] ^= 1;
        QBuffer damaged ( &broken );
        QVERIFY ( damaged.open ( QIODevice::ReadOnly ) );
        QImageReader crc ( &damaged, "apng" );
        QVERIFY ( !crc.read ().isNull () );
        QVERIFY ( crc.read ().isNull () );
    }
    void apngPalette ()
    {
        auto    data = fixtures::indexedPng ();
        QBuffer input ( &data );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        QImageReader reader ( &input, "apng" );
        QCOMPARE ( reader.imageCount (), 3 );
        const auto start = reader.read ();
        QCOMPARE ( start.pixelColor ( 0, 0 ), QColor ( Qt::red ) );
        QCOMPARE ( start.pixelColor ( 1, 0 ), QColor ( 0, 255, 0, 128 ) );
        QCOMPARE ( start.pixelColor ( 2, 0 ).alpha (), 0 );
        QCOMPARE ( reader.nextImageDelay (), 1 );
        const auto middle = reader.read ();
        QCOMPARE ( middle.pixelColor ( 0, 0 ).alpha (), 0 );
        QCOMPARE ( middle.pixelColor ( 1, 0 ), QColor ( 0, 255, 0, 128 ) );
        QCOMPARE ( reader.nextImageDelay (), 100 );
        const auto lastFrame = reader.read ();
        QCOMPARE ( lastFrame.pixelColor ( 2, 0 ), QColor ( Qt::red ) );
        QVERIFY ( reader.jumpToImage ( 0 ) );
        QCOMPARE ( reader.read (), start );
        QVERIFY ( reader.jumpToImage ( 2 ) );
        QCOMPARE ( reader.read (), lastFrame );
    }
    void apngPlayback ()
    {
        const auto path = dir.filePath ( "动画.png" );
        QFile      file ( path );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        auto bytes = fixtures::apng ();
        QCOMPARE ( file.write ( bytes ), bytes.size () );
        file.close ();
        const auto image = readPhoto ( fromPath ( path ) );
        QCOMPARE ( image.format, "APNG" );
        QVERIFY ( image.animated );
        QCOMPARE ( image.frames, 4 );
        const auto thumb = readPhoto ( fromPath ( path ), true, 84 );
        QCOMPARE ( thumb.image.size (), QSize ( 84, 52 ) );
        QVERIFY ( !thumb.animated );
        QCOMPARE ( thumb.image.pixelColor ( 2, 2 ), QColor ( 26, 62, 99 ) );
        QBuffer input ( &bytes );
        QVERIFY ( input.open ( QIODevice::ReadOnly ) );
        QMovie movie ( &input, "apng" );
        movie.setCacheMode ( QMovie::CacheNone );
        movie.start ();
        movie.setPaused ( true );
        QCOMPARE ( movie.frameCount (), 4 );
        QCOMPARE ( movie.loopCount (), -1 );
        QVERIFY ( movie.jumpToFrame ( 3 ) );
        QCOMPARE ( movie.currentImage ().pixelColor ( 152, 12 ).alpha (), 0 );
        QVERIFY ( movie.jumpToFrame ( 1 ) );
        QCOMPARE ( movie.currentImage ().pixelColor ( 152, 12 ).alpha (), 255 );
        movie.setPaused ( false );
        QTRY_COMPARE ( movie.currentFrameNumber (), 0 );
        movie.stop ();

        Window w ( dir.filePath ( "apng.ini" ) );
        w.resize ( 945, 660 );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.movie );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 1 );
        QTest::keyClick ( w.surface (), Qt::Key_P );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        QCOMPARE ( w.frameSlider->value (), 1 );
        snapshot ( &w, "apng-over" );
        QTest::keyClick ( w.surface (), Qt::Key_Period );
        QCOMPARE ( w.movie->currentFrameNumber (), 2 );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 12, 12 ), QColor ( 26, 62, 99 ) );
        QTest::keyClick ( w.surface (), Qt::Key_Period );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 152, 12 ).alpha (), 0 );
        snapshot ( &w, "apng-cleared" );
        QTest::keyClick ( w.surface (), Qt::Key_Comma );
        QCOMPARE ( w.frameSlider->value (), 2 );
        w.frameSlider->setValue ( 0 );
        QCOMPARE ( w.movie->currentFrameNumber (), 0 );
        QTest::keyClick ( w.surface (), Qt::Key_P );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 1 );
        w.close ();

        // The letters acTL inside a text chunk must not redirect a still PNG.
        const auto plain       = dir.filePath ( "普通.apng" );
        auto       staticImage = QImage ( first );
        staticImage.setText ( "Description", "acTL" );
        QVERIFY ( staticImage.save ( plain, "png" ) );
        auto normal = readPhoto ( fromPath ( plain ) );
        QVERIFY ( !normal.animated );
        QCOMPARE ( normal.frames, 1 );
        QCOMPARE ( normal.format, "PNG" );
        QCOMPARE ( normal.image, staticImage );
    }
    void apngPosterRecovery ()
    {
        // Reject invalid control sequences, then read the static PNG on its own.
        auto  malformed = fixtures::apng ( true, 1, true );
        QFile file ( dir.filePath ( "错误序号.png" ) );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( file.write ( malformed ), malformed.size () );
        file.close ();
        auto fallback = readPhoto ( fromPath ( file.fileName () ) );
        QVERIFY ( !fallback.animated );
        QCOMPARE ( fallback.format, "PNG" );
        QCOMPARE ( fallback.image.pixelColor ( 12, 12 ), QColor ( Qt::magenta ) );

        // The first two fdAT chunks are valid. Damage the second animation frame.
        auto       late  = fixtures::apng ( true, 1 );
        const auto third = late.indexOf ( "fdAT", late.indexOf ( "fdAT", late.indexOf ( "fdAT" ) + 4 ) + 4 );
        QVERIFY ( third > 0 );
        late[ third + 8 ] ^= 1;
        file.setFileName ( dir.filePath ( "坏帧.png" ) );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( file.write ( late ), late.size () );
        file.close ();
        const auto firstFrame = readPhoto ( fromPath ( file.fileName () ) );
        QVERIFY ( firstFrame.animated );
        QCOMPARE ( firstFrame.image.pixelColor ( 12, 12 ), QColor ( 26, 62, 99 ) );
        Window w ( dir.filePath ( "fallback.ini" ) );
        w.show ();
        w.open ( { file.fileName () } );
        QTRY_VERIFY ( w.loaded () && !w.movie );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 12, 12 ), QColor ( Qt::magenta ) );
        w.close ();
    }
    void qoiDecoding ()
    {
        QVERIFY ( supported ( "test.qoi" ) );
        QVERIFY ( dialogFilter ().contains ( "*.qoi" ) );
        auto packed = QByteArray::fromHex ( "feff010272a1b3ff081b2d5afe040506c205" );
        auto qoi    = fixtures::qoi ( 9, 1, packed );
        // Exercise the actual dispatch path even if Qt also has a system QOI plugin.
        auto decode = [ & ] ( const QByteArray& data )
        {
            QFile input ( dir.filePath ( "decode.qoi" ) );
            if ( !input.open ( QIODevice::WriteOnly ) || input.write ( data ) != data.size () )
            {
                QTest::qFail ( "Cannot write QOI fixture", __FILE__, __LINE__ );
                return QImage{};
            }
            input.close ();
            return readPhoto ( fromPath ( input.fileName () ), false ).image;
        };
        auto image = decode ( qoi );
        QCOMPARE ( image.size (), QSize ( 9, 1 ) );
        QCOMPARE ( image.pixelColor ( 0, 0 ), QColor ( 255, 1, 2 ) );
        QCOMPARE ( image.pixelColor ( 1, 0 ), QColor ( 0, 255, 2 ) );
        QCOMPARE ( image.pixelColor ( 2, 0 ), QColor ( 4, 0, 254 ) );
        QCOMPARE ( image.pixelColor ( 3, 0 ), QColor ( 8, 27, 45, 90 ) );
        for ( int i = 4; i < 8; ++i )
            QCOMPARE ( image.pixelColor ( i, 0 ), QColor ( 4, 5, 6, 90 ) );
        QCOMPARE ( image.pixelColor ( 8, 0 ), image.pixelColor ( 0, 0 ) );
        QCOMPARE ( image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QCOMPARE (
            decode ( fixtures::qoi ( 9, 1, packed, true ) ).colorSpace (),
            QColorSpace ( QColorSpace::SRgbLinear )
        );
        QVERIFY ( decode ( fixtures::qoi ( 8, 1, packed ) ).isNull () );
        QVERIFY ( decode ( fixtures::qoi ( 1, 1, QByteArray::fromHex ( "fd" ) ) ).isNull () );
        QVERIFY ( decode ( fixtures::qoi ( 1, 1, QByteArray::fromHex ( "feaa" ) ) ).isNull () );
        QVERIFY ( decode ( fixtures::qoi ( 0xffffffff, 0xffffffff, packed ) ).isNull () );
        qoi.back () = '\0';
        QVERIFY ( decode ( qoi ).isNull () );
    }
    void archiveRasters ()
    {
        const auto folder = dir.filePath ( "格式" );
        QVERIFY ( QDir ().mkpath ( folder ) );
        const auto animated = folder + "/01 海面.apng", qoi = folder + "/02 湖泊.qoi";
        auto       poster = fixtures::apng ( true, 1 ), still = fixtures::qoiPanel ();
        QFile      firstFile ( animated ), secondFile ( qoi );
        QVERIFY ( firstFile.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( firstFile.write ( poster ), poster.size () );
        firstFile.close ();
        QVERIFY ( secondFile.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( secondFile.write ( still ), still.size () );
        secondFile.close ();
        auto output = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        if ( !output.isEmpty () )
        {
            QDir ().mkpath ( output + "/fixtures" );
            QFile::copy ( animated, output + "/fixtures/01.apng" );
            QFile::copy ( qoi, output + "/fixtures/02.qoi" );
        }
        auto card = readPhoto ( fromPath ( qoi ) );
        QCOMPARE ( card.format, "QOI" );
        QCOMPARE ( card.image.size (), QSize ( 210, 130 ) );
        QCOMPARE ( card.image.pixelColor ( 2, 2 ), QColor ( "#196e85" ) );
        auto thumb = readPhoto ( fromPath ( qoi ), true, 84 );
        QCOMPARE ( thumb.image.size (), QSize ( 84, 52 ) );
        auto photo = readPhoto ( fromPath ( animated ) );
        QVERIFY ( photo.animated );
        QCOMPARE ( photo.image.pixelColor ( 12, 12 ), QColor ( 26, 62, 99 ) );
        QCOMPARE ( photo.image.pixelColor ( 350, 12 ).alpha (), 0 );
        auto small = readPhoto ( fromPath ( animated ), true, 84 );
        QCOMPARE ( small.image.pixelColor ( 70, 2 ).alpha (), 0 );
        Conversion options;
        options.destination = folder;
        options.format      = "auto";
        auto preview        = previewOne ( fromPath ( qoi ), options );
        QCOMPARE ( preview.pixels, card.image.size () );
        QVERIFY ( preview.filename.endsWith ( ".png" ) );
        QVERIFY ( preview.bytes > 0 );
        auto result = convertOne ( fromPath ( qoi ), options );
        QVERIFY2 ( result.error.isEmpty (), qPrintable ( result.error ) );
        QCOMPARE ( QImage ( result.path ), card.image );
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip not installed" );
        auto     archivePath = dir.filePath ( "动画和静态图.cbz" );
        QProcess codec;
        codec.setWorkingDirectory ( folder );
        codec.start ( codecPath (), { "a", "-tzip", archivePath, "*.apng", "*.qoi" } );
        QVERIFY ( codec.waitForFinished ( 10000 ) );
        QCOMPARE ( codec.exitCode (), 0 );
        auto comic = scan ( { archivePath } );
        QCOMPARE ( comic.entries.size (), 2 );
        sortEntries ( comic.entries, Sort::Name, false );
        auto stored = readPhoto ( comic.entries.at ( 0 ) );
        QVERIFY ( stored.animated );
        QCOMPARE ( stored.compressed, poster );
        QCOMPARE ( stored.image, photo.image );
        QCOMPARE ( readPhoto ( comic.entries.at ( 1 ) ).image, card.image );
        Window w ( dir.filePath ( "apng-archive.ini" ) );
        w.resize ( 945, 660 );
        w.show ();
        w.open ( { archivePath } );
        QTRY_VERIFY ( w.loaded () && w.movie );
        QCOMPARE ( w.movie->loopCount (), 0 );
        QTRY_COMPARE ( w.movie->state (), QMovie::NotRunning );
        QCOMPARE ( w.movie->currentFrameNumber (), 3 );
        w.seekFrame ( 1 );
        QCOMPARE ( w.movie->currentFrameNumber (), 1 );
        w.toggleStrip ();
        QTRY_VERIFY (
            w.thumbs->get ( w.entries.first () ).width () > 1 && w.thumbs->get ( w.entries.last () ).width () > 1
        );
        snapshot ( &w, "apng-archive" );
        QTest::mouseClick (
            w.strip,
            Qt::LeftButton,
            {},
            QPoint ( w.strip->width () / 2 + 39, w.strip->height () / 2 )
        );
        QTRY_VERIFY ( w.loaded () && w.fileLabel ().endsWith ( ".qoi" ) && !w.movie );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 2, 2 ), QColor ( "#196e85" ) );
        snapshot ( &w, "qoi-archive" );
        w.close ();
    }
    void animation ()
    {
        auto  path = dir.filePath ( "two-frames.gif" );
        QFile f ( path );
        QVERIFY ( f.open ( QIODevice::WriteOnly ) );
        f.write ( gifData () );
        f.close ();
        auto data = readPhoto ( fromPath ( path ) );
        QVERIFY ( data.animated );
        QCOMPARE ( data.frames, 2 );
        const auto config = dir.filePath ( "animation.ini" );
        QSettings  prefs ( config, QSettings::IniFormat );
        prefs.setValue ( "keys/frameFirst", "Alt+Home" );
        prefs.setValue ( "keys/frameLast", "Alt+End" );
        Window w ( config );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () && w.movie );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTRY_COMPARE ( w.movie->currentFrameNumber (), 1 );
        QTest::keyClick ( w.surface (), Qt::Key_P );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        QTest::keyClick ( w.surface (), Qt::Key_Comma );
        QCOMPARE ( w.movie->currentFrameNumber (), 0 );
        QTest::keyClick ( w.surface (), Qt::Key_Period );
        QCOMPARE ( w.movie->currentFrameNumber (), 1 );
        QTest::keyClick ( w.surface (), Qt::Key_Home, Qt::AltModifier );
        QCOMPARE ( w.movie->currentFrameNumber (), 0 );
        QTest::keyClick ( w.surface (), Qt::Key_End, Qt::AltModifier );
        QCOMPARE ( w.movie->currentFrameNumber (), 1 );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        w.close ();
    }
    void frameShortcut ()
    {
        const auto config = dir.filePath ( "frame-key.ini" );
        QSettings  settings ( config, QSettings::IniFormat );
        settings.setValue ( "keys/frameToggle", "Shift+F5" );
        settings.setValue ( "keys/filePopup", "Alt+F" );
        settings.setValue ( "lockTop", true );
        {
            Window w ( config );
            w.resize ( 720, 520 );
            w.show ();
            w.open ( { first } );
            QTRY_VERIFY ( w.loaded () );
            auto c = w.surface ();
            w.activateWindow ();
            c->setFocus ();
            QTRY_VERIFY ( w.isActiveWindow () );
            c->actual ( 4. );
            QTRY_COMPARE ( c->zoom (), 4. );
            const auto outer = w.geometry (), inner = c->geometry ();
            const auto focus = c->position () + c->pos ();
            const auto flags = w.windowFlags ();
            QCOMPARE ( inner.x (), 1 );
            for ( bool shown : { false, true, false } )
            {
                QTest::keyClick ( c, Qt::Key_F5, Qt::ShiftModifier );
                QCOMPARE ( w.prefs.showBorder, shown );
                QCOMPARE ( w.actions[ "frameToggle" ]->isChecked (), shown );
                QCOMPARE ( w.windowFlags (), flags );
                QCOMPARE ( w.geometry (), outer );
                QCOMPARE ( c->geometry (), shown ? inner : inner.adjusted ( -1, -1, 1, 1 ) );
                QCOMPARE ( c->zoom (), 4. );
                QCOMPARE ( c->position () + c->pos (), focus );
                QVERIFY ( w.prefs.lockTop );
            }
            QTest::keyClick ( c, Qt::Key_F, Qt::AltModifier );
            QTRY_VERIFY ( w.fileMenu->isVisible () );
            w.fileMenu->close ();
            w.close ();
        }
        Window restored ( config );
        QVERIFY ( !restored.prefs.showBorder );
        QVERIFY ( !restored.actions[ "frameToggle" ]->isChecked () );
    }
    void photoShortcuts ()
    {
        QTemporaryDir images ( dir.filePath ( "photo-XXXXXX" ) );
        QVERIFY ( images.isValid () );
        const auto path = images.filePath ( "01.jpg" ), other = images.filePath ( "02.png" );
        QBuffer    jpeg;
        QVERIFY ( jpeg.open ( QIODevice::WriteOnly ) );
        QVERIFY ( QImage ( first ).save ( &jpeg, "JPEG" ) );
        const auto bytes = mergeExif ( jpeg.data (), locationTiff (), QSize ( 360, 540 ) );
        QFile      file ( path );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( file.write ( bytes ), bytes.size () );
        file.close ();
        fixture ( other, Qt::blue );

        const auto config = dir.filePath ( "photo-keys.ini" );
        QSettings  settings ( config, QSettings::IniFormat );
        settings.setValue ( "keys/gps", "Ctrl+Shift+G" );
        settings.setValue ( "keys/deletePermanent", "Shift+Del" );
        settings.setValue ( "confirmDelete", false ); // ordinary Delete preference must not bypass this prompt
        mapRequests.clear ();
        QDesktopServices::setUrlHandler ( "https", this, "recordMap" );
        const auto cleanup = qScopeGuard (
            []
            {
                QDesktopServices::unsetUrlHandler ( "https" );
            }
        );
        Window w ( config );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( w.pageCount (), 2 );
        auto c   = w.surface ();
        auto run = [ & ] ( bool deleting, bool accept, bool replace = false )
        {
            w.activateWindow ();
            c->setFocus ();
            QTRY_VERIFY ( w.isActiveWindow () );
            bool   shown = false, safe = false, details = false, replaced = false;
            QTimer timer;
            timer.setSingleShot ( true );
            connect (
                &timer,
                &QTimer::timeout,
                this,
                [ & ]
                {
                    auto dialog = qobject_cast<QMessageBox*> ( qApp->activeModalWidget () );
                    if ( !dialog )
                        return;
                    shown   = dialog->objectName () == ( deleting ? "confirmPermanentDelete" : "confirmMap" );
                    safe    = dialog->defaultButton () == dialog->button ( QMessageBox::Cancel )
                           && dialog->escapeButton () == dialog->button ( QMessageBox::Cancel );
                    details = dialog->informativeText ()
                           == ( deleting ? QDir::toNativeSeparators ( path ) : QString ( "-12.5000000,-45.2562500" ) );
                    if ( replace )
                    {
                        const auto before = images.filePath ( "held.original" );
                        const auto date   = QFileInfo ( path ).lastModified ();
                        replaced          = QFile::rename ( path, before ) && QFile::copy ( before, path );
                        QFile replacement ( path );
                        replaced = replaced && replacement.open ( QIODevice::ReadWrite )
                                && replacement.setFileTime ( date, QFileDevice::FileModificationTime );
                    }
                    if ( accept && shown && safe && details && ( !replace || replaced ) )
                        for ( auto button : dialog->buttons () )
                            if ( dialog->buttonRole ( button )
                                 == ( deleting ? QMessageBox::DestructiveRole : QMessageBox::AcceptRole ) )
                            {
                                button->click ();
                                return;
                            }
                    QTest::keyClick ( dialog, Qt::Key_Return );
                }
            );
            timer.start ( 20 );
            if ( deleting )
                QTest::keyClick ( c, Qt::Key_Delete, Qt::ShiftModifier );
            else
                QTest::keyClick ( c, Qt::Key_G, Qt::ControlModifier | Qt::ShiftModifier );
            QVERIFY ( shown && safe && details );
            QVERIFY ( !replace || replaced );
        };
        QVERIFY ( !w.actions[ "deletePermanent" ]->autoRepeat () );
        QVERIFY ( !w.prefs.confirmDelete );
        run ( false, false );
        QVERIFY ( mapRequests.isEmpty () );
        run ( false, true );
        QCOMPARE ( mapRequests.size (), 1 );
        QCOMPARE (
            mapRequests.front ().toEncoded (),
            "https://www.google.com/maps/search/?api=1&query=-12.5000000%2C-45.2562500"
        );
        run ( true, false );
        QVERIFY ( QFile::exists ( path ) );
        run ( true, true, true );
        QVERIFY ( QFile::exists ( path ) );
        QCOMPARE ( w.pageCount (), 2 );
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () );
        run ( true, true );
        QVERIFY ( !QFile::exists ( path ) );
        QVERIFY ( QFile::exists ( other ) );
        QTRY_VERIFY ( w.loaded () && w.pageCount () == 1 );
        w.actions[ "gps" ]->trigger ();
        QCOMPARE ( mapRequests.size (), 1 );
        w.openMemory ( QImage ( other ) );
        QTRY_VERIFY ( w.loaded () && w.entries.first ().clipboard () );
        QVERIFY ( !w.actions[ "deletePermanent" ]->isEnabled () );
        QVERIFY ( !w.actions[ "gps" ]->isEnabled () );
        w.close ();
    }
    void saveScaledShortcut ()
    {
        if ( qApp->platformName () != "offscreen" )
            QSKIP ( "This test drives the isolated, non-native file picker only." );
        const auto config = dir.filePath ( "scaled-save.ini" );
        QSettings  settings ( config, QSettings::IniFormat );
        settings.setValue ( "keys/saveScaled", "Ctrl+Alt+S" );
        Window w ( config );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        auto c = w.surface ();
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        c->actual ( .5 );
        QTRY_COMPARE ( c->zoom (), .5 );
        const auto output = dir.filePath ( "scaled.png" );
        bool       shown  = false;
        QTimer::singleShot (
            50,
            &w,
            [ & ]
            {
                auto picker = qobject_cast<QFileDialog*> ( qApp->activeModalWidget () );
                if ( !picker )
                    return;
                shown = picker->windowTitle ().contains ( "180 × 270" );
                // With a focused filename edit, Qt 6.8 can keep the suggested
                // basename when selectFile() switches to a different directory.
                picker->setDirectory ( dir.path () );
                auto edit = picker->findChild<QLineEdit*> ( "fileNameEdit" );
                if ( !edit )
                {
                    picker->reject ();
                    return;
                }
                edit->setText ( QFileInfo ( output ).fileName () );
                QMetaObject::invokeMethod ( picker, "accept" );
            }
        );
        QTest::keyClick ( c, Qt::Key_S, Qt::ControlModifier | Qt::AltModifier );
        QVERIFY ( shown );
        QCOMPARE ( QImage ( output ).size (), QSize ( 180, 270 ) );
        QCOMPARE ( QImage ( first ).size (), QSize ( 360, 540 ) );
        w.close ();
    }
    void extraShortcuts ()
    {
        const auto config = dir.filePath ( "extra-keys.ini" );
        {
            Window original ( config );
            QVERIFY ( original.actions[ "clone" ]->shortcuts ().isEmpty () );
            QCOMPARE ( original.actions[ "rotateR" ]->shortcut (), QKeySequence ( "Alt+Right" ) );
        }
        QSettings settings ( config, QSettings::IniFormat );
        settings.setValue ( "keys/rotateR", "R" );
        settings.setValue ( "keys/rotateL", "Shift+R" );
        settings.setValue ( "keys/rotate180", "" );
        settings.setValue ( "keys/orientRight", "Alt+Right" );
        settings.setValue ( "keys/orientLeft", "Alt+Left" );
        settings.setValue ( "keys/orientDown", "Alt+Down" );
        settings.setValue ( "keys/singlePrev", "Shift+PgUp" );
        settings.setValue ( "keys/singleNext", "Shift+PgDown" );
        settings.setValue ( "keys/swapPair", "2" );
        settings.setValue ( "keys/lastBookmark", "Ctrl+B" );
        settings.setValue ( "keys/clone", "Ctrl+N" );
        settings.setValue ( "keys/filePopup", "Alt+F" );
        Window w ( config );
        w.resize ( 780, 550 );
        w.show ();
        w.open ( { second } );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        auto c = w.surface ();
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_Right, Qt::AltModifier );
        QTest::keyClick ( c, Qt::Key_Right, Qt::AltModifier );
        QTRY_VERIFY ( !w.rendering && w.effects.turns == 1 );
        QCOMPARE ( c->displayed ().size (), QSize ( 540, 360 ) );
        QTest::keyClick ( c, Qt::Key_Left, Qt::AltModifier );
        QCOMPARE ( w.effects.turns, 3 );
        QTest::keyClick ( c, Qt::Key_Down, Qt::AltModifier );
        QCOMPARE ( w.effects.turns, 2 );
        QTest::keyClick ( c, Qt::Key_Up, Qt::AltModifier );
        QCOMPARE ( w.effects.turns, 0 );

        QTest::keyClick ( c, Qt::Key_B );
        QTest::keyClick ( c, Qt::Key_7 );
        QTRY_VERIFY ( w.loaded () && w.shownCount == 2 );
        QTest::keyClick ( c, Qt::Key_PageDown, Qt::ShiftModifier );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 2 );
        QTest::keyClick ( c, Qt::Key_PageUp, Qt::ShiftModifier );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QTest::keyClick ( c, Qt::Key_2 );
        QTRY_VERIFY ( w.loaded () && c->mode () == Mode::PairRtl );
        QTest::keyClick ( c, Qt::Key_5 );
        QTRY_VERIFY ( w.loaded () && c->mode () == Mode::Scroll );
        QTest::keyClick ( c, Qt::Key_PageUp, Qt::ShiftModifier );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        QTest::keyClick ( c, Qt::Key_B, Qt::ControlModifier );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QTest::keyClick ( c, Qt::Key_N, Qt::ControlModifier );
        QPointer<Window> other;
        for ( auto widget : QApplication::topLevelWidgets () )
            if ( auto copy = qobject_cast<Window*> ( widget ); copy && copy != &w && copy->isVisible () )
                other = copy;
        QTRY_VERIFY ( other && other->loaded () );
        QCOMPARE ( other->pageIndex (), w.pageIndex () );
        QCOMPARE ( other->pageCount (), w.pageCount () );
        QCOMPARE ( other->surface ()->mode (), Mode::Scroll );
        other->navigate ( 0 );
        QTRY_VERIFY ( other->loaded () && other->pageIndex () == 0 );
        QCOMPARE ( w.pageIndex (), 1 );
        other->close ();
        QTRY_VERIFY ( !other );
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_F, Qt::AltModifier );
        QTRY_VERIFY ( w.fileMenu->isVisible () );
        w.fileMenu->close ();
        w.close ();
    }
    void preciseZoomKeys ()
    {
        const auto config = dir.filePath ( "precision.ini" );
        QSettings  settings ( config, QSettings::IniFormat );
        settings.setValue ( "keys/zoomStepIn", "Shift++" );
        settings.setValue ( "keys/zoomStepOut", "Shift+-" );
        settings.setValue ( "keys/zoomReset", "Alt+0" );
        settings.setValue ( "keys/panTopLeft", "Num+7" );
        settings.setValue ( "keys/panBottomRight", "Num+3" );
        settings.setValue ( "keys/panCenter", "Num+5" );
        settings.setValue ( "keys/copyScaled", "Ctrl+Alt+C" );
        settings.setValue ( "keys/copyFile", "Alt+C" );
        Window w ( config );
        w.resize ( 640, 480 );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        auto c = w.surface ();
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::keyClick ( c, Qt::Key_0 );
        QTest::keyClick ( c, Qt::Key_Plus, Qt::ShiftModifier );
        QTest::keyClick ( c, Qt::Key_Plus, Qt::ShiftModifier );
        QTRY_VERIFY ( qAbs ( c->zoom () - 1.02 ) < .0001 );
        QTest::keyClick ( c, Qt::Key_Minus, Qt::ShiftModifier );
        QTRY_VERIFY ( qAbs ( c->zoom () - 1.01 ) < .0001 );
        QTest::keyClick ( c, Qt::Key_0, Qt::AltModifier );
        QCOMPARE ( c->mode (), Mode::Actual );
        QCOMPARE ( c->zoom (), 1. );
        c->actual ( 8. );
        QTest::keyClick ( c, Qt::Key_7, Qt::KeypadModifier );
        QCOMPARE ( c->position (), QPointF () );
        QTest::keyClick ( c, Qt::Key_3, Qt::KeypadModifier );
        const auto corner = c->position ();
        QVERIFY ( corner.x () < 0 && corner.y () < 0 );
        QTest::keyClick ( c, Qt::Key_5, Qt::KeypadModifier );
        QCOMPARE ( c->position (), corner / 2 );
        if ( qApp->platformName () == "offscreen" )
        {
            c->actual ( .5 );
            QTRY_VERIFY ( qAbs ( c->zoom () - .5 ) < .0001 );
            QTest::keyClick ( c, Qt::Key_C, Qt::ControlModifier | Qt::AltModifier );
            QCOMPARE ( qApp->clipboard ()->image ().size (), QSize ( 180, 270 ) );
            QTest::keyClick ( c, Qt::Key_C, Qt::AltModifier );
            QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), QList<QUrl>{ QUrl::fromLocalFile ( first ) } );
        }
        w.close ();
    }
    void staleResult ()
    {
        Window w ( dir.filePath ( "rapid.ini" ) );
        w.show ();
        w.open ( { first } );
        w.open ( { second } );
        w.open ( { last } );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( w.pageIndex (), 2 );
        w.navigate ( 0 );
        w.navigate ( 2 );
        w.navigate ( 1 );
        QTRY_VERIFY ( w.loaded () );
        QCOMPARE ( w.surface ()->displayed ().pixelColor ( 300, 300 ), QColor ( "#5b55c9" ) );
        w.openMemory ( QImage ( first ) );
        QTRY_VERIFY ( w.loaded () && w.pageCount () == 1 );
        QCOMPARE ( w.surface ()->displayed (), QImage ( first ) );
        w.closeFile ();
        QVERIFY ( !w.loaded () );
        QCOMPARE ( w.pageCount (), 0 );
        w.close ();
    }
    void edgeControls ()
    {
        Window w ( dir.filePath ( "edges.ini" ) );
        w.prefs.canvas.animation = false;
        w.prefs.hints            = false;
        w.resize ( 853, 735 );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.popBar ( false, false );
        const auto area = w.surface ()->geometry ();
        w.motion ( { 246, 8 } );
        QVERIFY ( w.top->isVisible () );
        QVERIFY ( !w.bottom->isVisible () );
        QTest::mouseClick ( w.pinTop, Qt::LeftButton );
        QCOMPARE ( w.surface ()->geometry ().top (), area.top () + w.top->height () );
        w.motion ( { 246, w.height () - 9 } );
        QVERIFY ( w.top->isVisible () );
        QVERIFY ( w.bottom->isVisible () );
        QTest::mouseClick ( w.pinBottom, Qt::LeftButton );
        QCOMPARE ( w.surface ()->geometry ().bottom (), area.bottom () - w.bottom->height () );
        QTest::mouseClick ( w.pinBottom, Qt::LeftButton );
        QTest::mouseClick ( w.pinTop, Qt::LeftButton );
        QCOMPARE ( w.surface ()->geometry (), area );
        w.popBar ( false, true );
        auto slider = w.pageSlider;
        QVERIFY ( slider->isVisible () );
        QPoint start ( 6, slider->height () / 2 ), end ( slider->width () - 6, slider->height () / 2 );
        QTest::mousePress ( slider, Qt::LeftButton, {}, start );
        QMouseEvent move ( QEvent::MouseMove, end, slider->mapToGlobal ( end ), Qt::NoButton, Qt::LeftButton, {} );
        QCoreApplication::sendEvent ( slider, &move );
        QCOMPARE ( w.pageIndex (), 0 );
        QCOMPARE ( w.indexControl->text (), "3 / 3" );
        QTest::mouseRelease ( slider, Qt::LeftButton, {}, end );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 2 );
        QTest::mouseClick ( slider, Qt::LeftButton, {}, slider->rect ().center () );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QTest::mouseClick ( slider, Qt::LeftButton, {}, QPoint ( 1, start.y () ) );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        QTest::mouseClick ( slider, Qt::LeftButton, {}, QPoint ( slider->width () - 2, start.y () ) );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 2 );
        w.toggleStrip ();
        w.popBar ( false, false );
        w.motion ( { 246, w.height () - 9 } );
        QVERIFY ( !w.bottom->isVisible () );
        w.motion ( { 246, w.strip->y () - 9 } );
        QVERIFY ( w.bottom->isVisible () );
        w.close ();
    }
    void switchPosition ()
    {
        Switch control ( false );
        control.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &control ) );
        QSignalSpy changes ( &control, &QCheckBox::toggled );
        auto       thumbAt = [ & ] ( bool right )
        {
            const auto image = control.grab ().toImage ();
            auto       white = [ & ] ( int x )
            {
                const auto dpr = image.devicePixelRatio ();
                return image.pixelColor ( qRound ( x * dpr ), qRound ( 10 * dpr ) ) == QColor ( Qt::white );
            };
            return white ( 26 ) == right && white ( 10 ) != right;
        };
        auto silently = [ & ] ( bool value )
        {
            const QSignalBlocker guard ( &control );
            control.setChecked ( value );
        };
        QVERIFY ( thumbAt ( false ) );
        silently ( true );
        QVERIFY ( thumbAt ( true ) );
        QCOMPARE ( changes.count (), 0 );
        QTest::mouseClick ( &control, Qt::LeftButton );
        QVERIFY ( !control.isChecked () );
        QTest::qWait ( 35 );
        silently ( true );
        QVERIFY ( thumbAt ( true ) );
        QTest::qWait ( 140 );
        QVERIFY ( thumbAt ( true ) );
        QCOMPARE ( changes.count (), 1 );
        QTest::mouseClick ( &control, Qt::LeftButton );
        QTRY_VERIFY ( thumbAt ( false ) );
        QCOMPARE ( changes.count (), 2 );
    }
    void settingsRows ()
    {
        Window w ( dir.filePath ( "settings-rows.ini" ) );
        w.show ();
        bool   toggled = false, changed = false, selected = false;
        QTimer wait;
        connect (
            &wait,
            &QTimer::timeout,
            &w,
            [ & ]
            {
                auto dialog = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                if ( !dialog )
                    return;
                wait.stop ();
                for ( auto text : dialog->findChildren<QLabel*> () )
                {
                    if ( text->text () == "按 ESC 退出" && text->buddy () )
                    {
                        auto sw = qobject_cast<QCheckBox*> ( text->buddy () );
                        if ( !sw )
                            continue;
                        const bool value = sw->isChecked ();
                        QTest::mouseClick ( text, Qt::LeftButton );
                        toggled = sw->isChecked () != value;
                    }
                }
                for ( auto box : dialog->findChildren<QComboBox*> () )
                {
                    if ( !box->isVisible () || !box->property ( "inlineChoice" ).toBool () )
                        continue;
                    const auto index = box->currentIndex ();
                    box->setFocus ();
                    QTest::keyClick ( box, Qt::Key_End );
                    changed = index != box->currentIndex ();
                    box->showPopup ();
                    QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
                    auto list = box->view ();
                    snapshot ( dialog, "settings-choices", list->window () );
                    const auto top    = list->visualRect ( box->model ()->index ( 0, 0 ) );
                    const auto bottom = list->visualRect ( box->model ()->index ( box->count () - 1, 0 ) );
                    if ( list->viewport ()->rect ().contains ( top ) && list->viewport ()->rect ().contains ( bottom )
                         && QTest::qWaitForWindowExposed ( list->window () ) )
                    {
                        // On Windows the popup can finish its selection animation
                        // after the list view has emitted clicked().
                        QTest::mouseClick ( list->viewport (), Qt::LeftButton, {}, top.center () );
                        selected = QTest::qWaitFor (
                            [ box ]
                            {
                                return box->currentIndex () == 0;
                            },
                            1200
                        );
                    }
                    box->hidePopup ();
                    break;
                }
                dialog->reject ();
            }
        );
        wait.start ( 65 );
        w.options ();
        QVERIFY ( toggled );
        QVERIFY ( changed );
        QVERIFY ( selected );
        QVERIFY ( w.prefs.escapeQuit );
        QCOMPARE ( w.prefs.lastAction, 2 );
        w.close ();
    }
    void updatePreferences ()
    {
        const auto config = dir.filePath ( "update-settings.ini" );
        const auto edit   = [] ( Window& window, bool apply, bool previewOnly )
        {
            bool   changed = false;
            QTimer inspect;
            connect (
                &inspect,
                &QTimer::timeout,
                &window,
                [ & ]
                {
                    auto dialog = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                    if ( !dialog )
                        return;
                    inspect.stop ();
                    auto automatic = dialog->findChild<QCheckBox*> ( "checkUpdates" );
                    auto previews  = dialog->findChild<QCheckBox*> ( "previewUpdates" );
                    auto ok        = dialog->findChild<QPushButton*> ( "settingsApply" );
                    if ( !automatic || !previews || !ok || !automatic->isVisible () || !previews->isVisible ()
                         || automatic->isChecked () != window.prefs.checkUpdates
                         || previews->isChecked () != window.prefs.previewUpdates )
                    {
                        dialog->reject ();
                        return;
                    }
                    if ( !previewOnly )
                        QTest::mouseClick ( automatic, Qt::LeftButton );
                    QTest::mouseClick ( previews, Qt::LeftButton );
                    const bool expected = previewOnly ? window.prefs.checkUpdates : !window.prefs.checkUpdates;
                    changed =
                        automatic->isChecked () == expected && previews->isChecked () != window.prefs.previewUpdates;
                    if ( apply )
                        QTest::mouseClick ( ok, Qt::LeftButton );
                    else
                        QTest::keyClick ( dialog, Qt::Key_Escape );
                }
            );
            inspect.start ( 40 );
            window.options ();
            return changed;
        };
        {
            Window w ( config );
            w.show ();
            QVERIFY ( !w.prefs.checkUpdates && !w.prefs.previewUpdates );
            auto action = w.findChild<QAction*> ( "checkForUpdates" );
            QVERIFY ( action && w.helpMenu->actions ().contains ( action ) );
            QVERIFY ( w.fileMenu->actions ().contains ( w.helpMenu->menuAction () ) );
            QVERIFY ( edit ( w, true, false ) );
            QVERIFY ( w.prefs.checkUpdates && w.prefs.previewUpdates );
            QVERIFY ( edit ( w, false, false ) );
            QVERIFY ( w.prefs.checkUpdates && w.prefs.previewUpdates );
            QSettings saved ( config, QSettings::IniFormat );
            QVERIFY ( saved.value ( "checkUpdates" ).toBool () );
            QVERIFY ( saved.value ( "previewUpdates" ).toBool () );
            w.close ();
        }
        Window reopened ( config );
        reopened.show ();
        QVERIFY ( reopened.prefs.checkUpdates && reopened.prefs.previewUpdates );
        QVERIFY ( edit ( reopened, true, true ) );
        QSettings saved ( config, QSettings::IniFormat );
        QVERIFY ( saved.value ( "checkUpdates" ).toBool () );
        QVERIFY ( !saved.value ( "previewUpdates", true ).toBool () );
        reopened.close ();
    }
    void mouseSettings ()
    {
        const auto path = dir.filePath ( "mouse-settings.ini" );
        auto       edit = [] ( Window& w, bool apply )
        {
            bool   success = false;
            QTimer inspect;
            connect (
                &inspect,
                &QTimer::timeout,
                &w,
                [ & ]
                {
                    auto dlg = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                    if ( !dlg )
                        return;
                    inspect.stop ();
                    auto mouseTab = dlg->findChild<QToolButton*> ( "settingsTab5" );
                    auto keyTab   = dlg->findChild<QToolButton*> ( "settingsTab4" );
                    auto controls = dlg->findChild<QCheckBox*> ( "clickControls" );
                    auto left     = dlg->findChild<QComboBox*> ( "mouse_left" );
                    auto right    = dlg->findChild<QComboBox*> ( "mouse_right" );
                    auto table    = dlg->findChild<QTableWidget*> ();
                    auto keyInput = dlg->findChild<QKeySequenceEdit*> ();
                    auto change   = dlg->findChild<QPushButton*> ( "shortcutChange" );
                    auto remove   = dlg->findChild<QPushButton*> ( "shortcutRemove" );
                    auto ok       = dlg->findChild<QPushButton*> ( "settingsApply" );
                    if ( !mouseTab || !keyTab || !controls || !left || !right || !table || !keyInput || !change
                         || !remove || !ok )
                        return dlg->reject ();
                    QTest::mouseClick ( mouseTab, Qt::LeftButton );
                    QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
                    if ( !controls->isVisible () || !controls->isEnabled () || left->currentIndex () != 0 )
                        return dlg->reject ();
                    if ( apply )
                        snapshot ( dlg, "mouse-defaults", nullptr, true );
                    QTest::mouseClick ( controls, Qt::LeftButton );
                    QTest::keyClick ( left, Qt::Key_Down );
                    if ( controls->isEnabled () || left->currentData ().toString () != "none" )
                        return dlg->reject ();
                    QTest::keyClick ( left, Qt::Key_Home );
                    if ( !controls->isEnabled () )
                        return dlg->reject ();
                    if ( apply )
                    {
                        right->showPopup ();
                        const auto view   = right->view ();
                        const auto target = right->model ()->index ( right->findData ( "exif" ), 0 );
                        if ( !target.isValid () || !QTest::qWaitForWindowExposed ( view->window () ) )
                        {
                            right->hidePopup ();
                            return dlg->reject ();
                        }
                        view->scrollTo ( target, QAbstractItemView::PositionAtCenter );
                        QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
                        snapshot ( view->window (), "mouse-actions", nullptr, true );
                        QTest::mouseClick (
                            view->viewport (),
                            Qt::LeftButton,
                            {},
                            view->visualRect ( target ).center ()
                        );
                        if ( !QTest::qWaitFor (
                                 [ right ]
                                 {
                                     return right->currentData ().toString () == "exif";
                                 },
                                 1200
                             ) )
                        {
                            right->hidePopup ();
                            return dlg->reject ();
                        }
                        QTest::qWait ( 130 );
                        snapshot ( dlg, "mouse-settings", nullptr, true );
                    }
                    else
                        right->setCurrentIndex ( 0 );
                    QTest::mouseClick ( keyTab, Qt::LeftButton );
                    int updated = 0;
                    for ( int row = 0; row < table->rowCount (); ++row )
                    {
                        const auto id = table->item ( row, 0 )->data ( Qt::UserRole ).toString ();
                        if ( id != "contextPopup" && id != "rotateL" && id != "open" )
                            continue;
                        table->setCurrentCell ( row, 0 );
                        if ( !apply || id == "open" )
                            QTest::mouseClick ( remove, Qt::LeftButton );
                        else
                        {
                            keyInput->setKeySequence (
                                QKeySequence ( id == "contextPopup" ? "Ctrl+Shift+F10" : "Ctrl+Shift+F9" )
                            );
                            QTest::mouseClick ( change, Qt::LeftButton );
                        }
                        ++updated;
                    }
                    success = updated == 3;
                    if ( apply )
                        QTest::mouseClick ( ok, Qt::LeftButton );
                    else
                        QTest::keyClick ( dlg, Qt::Key_Escape );
                }
            );
            inspect.start ( 40 );
            w.options ();
            return success;
        };
        {
            Window w ( path );
            w.show ();
            QVERIFY ( edit ( w, true ) );
            QVERIFY ( w.prefs.canvas.clickControls );
            QCOMPARE ( w.prefs.canvas.mouseBindings.value ( MouseInput::Right ), "exif" );
            QVERIFY ( edit ( w, false ) );
            QVERIFY ( w.prefs.canvas.clickControls );
            QCOMPARE ( w.prefs.canvas.mouseBindings.value ( MouseInput::Right ), "exif" );
            w.close ();
        }
        Window w ( path );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.activateWindow ();
        auto c = w.surface ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        QVERIFY ( w.prefs.canvas.clickControls );
        QCOMPARE ( w.prefs.canvas.mouseBindings.size (), 1 );
        auto rotate = w.findChild<QToolButton*> ( "rotateLeftButton" );
        auto open   = w.findChild<QToolButton*> ( "openButton" );
        QVERIFY ( rotate && open );
        QCOMPARE ( open->toolTip (), "打开" );
        QCOMPARE (
            rotate->toolTip (),
            "逆时针旋转 (" + QKeySequence ( "Ctrl+Shift+F9" ).toString ( QKeySequence::NativeText ) + ")"
        );
        QCOMPARE ( rotate->toolTip (), rotate->accessibleName () );
        QTest::mouseClick ( c, Qt::RightButton );
        QTRY_VERIFY ( w.exif->isVisible () && !w.contextMenu->isVisible () );
        QTest::mouseClick ( c, Qt::RightButton );
        QTRY_VERIFY ( !w.exif->isVisible () );
        auto key = QKeySequence ( "Ctrl+Shift+F10" );
        QTest::keySequence ( c, key );
        QTRY_VERIFY ( w.contextMenu->isVisible () );
        snapshot ( w.contextMenu, "context-by-key", nullptr, true );
        QTest::keyClick ( w.contextMenu, Qt::Key_Escape );
        QTRY_VERIFY ( !w.contextMenu->isVisible () );
        w.actions[ "contextPopup" ]->setShortcuts ( QList<QKeySequence>{} );
        QTest::keySequence ( c, key );
        QVERIFY ( !w.contextMenu->isVisible () );
        w.actions[ "rotateL" ]->setShortcuts ( QList<QKeySequence>{} );
        QCOMPARE ( rotate->toolTip (), "逆时针旋转" );
        const QKeySequence jump ( "Ctrl+Shift+F8" );
        w.actions[ "previous10" ]->setShortcut ( jump );
        QVERIFY ( w.turnLeft->toolTip ().contains ( jump.toString ( QKeySequence::NativeText ) ) );
        w.actions[ "previous10" ]->setShortcuts ( QList<QKeySequence>{} );
        QVERIFY ( !w.turnLeft->toolTip ().contains ( jump.toString ( QKeySequence::NativeText ) ) );
        w.actions[ "pinBottom" ]->setShortcuts ( QList<QKeySequence>{} );
        QCOMPARE ( w.pinBottom->toolTip (), "锁定控制栏" );
        w.close ();
    }
    void canvasGestures ()
    {
        Window w ( dir.filePath ( "clicks.ini" ) );
        w.resize ( 853, 730 );
        auto  c                                       = w.surface ();
        auto& prefs                                   = w.prefs.canvas;
        prefs.animation                               = false;
        prefs.clickControls                           = true;
        prefs.clickSides                              = true;
        prefs.mouseBindings[ MouseInput::DoubleLeft ] = "exif";
        c->setPrefs ( prefs );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        w.popBar ( false, false );
        const auto center = c->rect ().center ();
        const auto area   = c->geometry ();
        QTest::mouseClick ( c, Qt::LeftButton, {}, center );
        QTRY_VERIFY ( w.top->isVisible () && w.bottom->isVisible () );
        QVERIFY ( !w.prefs.lockTop && !w.prefs.lockBottom );
        QCOMPARE ( c->geometry (), area );
        snapshot ( &w, "click-controls", nullptr, true );
        QTest::mouseClick ( c, Qt::LeftButton, {}, center );
        QTRY_VERIFY ( !w.top->isVisible () && !w.bottom->isVisible () );
        QSignalSpy controls ( w.actions[ "toggleControls" ], &QAction::triggered );
        QTest::mouseClick ( c, Qt::LeftButton, {}, center );
        QTest::mouseDClick ( c, Qt::LeftButton, {}, center );
        QTRY_VERIFY ( w.exif->isVisible () );
        QTest::qWait ( QApplication::doubleClickInterval () + 50 );
        QCOMPARE ( controls.count (), 0 );
        QVERIFY ( !w.isFullScreen () );
        w.toggleInfo ();
        c->zoomAt ( 3., center );
        const auto previous = c->position ();
        const auto end      = center - QPoint ( 64, 55 );
        QTest::mousePress ( c, Qt::LeftButton, {}, center );
        QMouseEvent move ( QEvent::MouseMove, end, c->mapToGlobal ( end ), Qt::NoButton, Qt::LeftButton, {} );
        QCoreApplication::sendEvent ( c, &move );
        QTest::mouseRelease ( c, Qt::LeftButton, {}, end );
        QVERIFY ( c->position () != previous );
        QTest::qWait ( QApplication::doubleClickInterval () + 50 );
        QCOMPARE ( controls.count (), 0 );
        c->setCropping ( true );
        QTest::mousePress ( c, Qt::LeftButton, {}, center );
        QTest::mouseRelease ( c, Qt::LeftButton, {}, end );
        QVERIFY ( !c->selection ().isEmpty () );
        c->setCropping ( false );
        QTest::mouseClick ( c, Qt::LeftButton, {}, { c->width () - 55, 170 } );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        const auto sample = qEnvironmentVariable ( "ASTRA_VIEW_FIXTURE" );
        if ( !sample.isEmpty () && !qEnvironmentVariableIsEmpty ( "ASTRA_VIEW_SHOTS" ) )
        {
            w.resize ( QSize ( 853, 1035 ).boundedTo ( w.screen ()->availableGeometry ().size () - QSize ( 20, 20 ) ) );
            w.open ( { sample } );
            QTRY_VERIFY ( w.loaded () && w.fileLabel () == QFileInfo ( sample ).fileName () );
            w.popBar ( false, false );
            QTest::qWait ( 200 );
            snapshot ( &w, "canvas-before", nullptr, true );
            const auto target = c->rect ().center ();
            QTest::mouseClick ( c, Qt::LeftButton, {}, target );
            QTRY_VERIFY ( w.top->isVisible () && w.bottom->isVisible () );
            snapshot ( &w, "canvas-after", nullptr, true );
            controls.clear ();
        }
        QTest::mouseClick ( c, Qt::LeftButton, {}, center );
        w.close ();
        QTest::qWait ( QApplication::doubleClickInterval () + 50 );
        QCOMPARE ( controls.count (), 0 );
    }
    void mouseNavigationAndAnimation ()
    {
        const auto path = dir.filePath ( "pointer-input.ini" );
        {
            QSettings cfg ( path, QSettings::IniFormat );
            cfg.setValue ( "mouse/left", "next" );
            cfg.setValue ( "mouse/back", "none" );
            cfg.setValue ( "mouse/forward", "previous" );
            cfg.setValue ( "mouse/middle", "framePlay" );
            cfg.setValue ( "mouse/wheelDown", "next" );
            cfg.setValue ( "mouse/wheelUp", "previous" );
            cfg.setValue ( "mouse/right", "unknown" );
        }
        Window w ( path );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.activateWindow ();
        auto c = w.surface ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        QTest::mouseClick ( c, Qt::RightButton );
        QTRY_VERIFY ( w.contextMenu->isVisible () );
        // Let Qt deliver the popup's queued activation before dismissing it.
        QVERIFY ( QTest::qWaitForWindowExposed ( w.contextMenu ) );
        QTest::keyClick ( w.contextMenu, Qt::Key_Escape );
        QTRY_VERIFY ( !w.contextMenu->isVisible () );
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        QTest::mouseClick ( c, Qt::LeftButton );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        QTest::mouseClick ( c, Qt::BackButton );
        QCOMPARE ( w.pageIndex (), 1 );
        QTest::mouseClick ( c, Qt::ForwardButton );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        const auto wheel = [ c ] ( int steps, Qt::KeyboardModifiers mods = {} )
        {
            const auto  center = c->rect ().center ();
            QWheelEvent ev ( center, c->mapToGlobal ( center ), {}, { 0, steps }, {}, mods, Qt::NoScrollPhase, false );
            QCoreApplication::sendEvent ( c, &ev );
        };
        wheel ( -60 );
        QCOMPARE ( w.pageIndex (), 0 );
        wheel ( -60 );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 1 );
        const auto before = c->zoom ();
        wheel ( 120, Qt::ControlModifier );
        QTRY_VERIFY ( c->zoom () > before * 1.19 );
        QCOMPARE ( w.pageIndex (), 1 );
        wheel ( 120 );
        QTRY_VERIFY ( w.loaded () && w.pageIndex () == 0 );
        QFile gif ( dir.filePath ( "pointer.gif" ) );
        QVERIFY ( gif.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( gif.write ( gifData () ), gifData ().size () );
        gif.close ();
        w.open ( { gif.fileName () } );
        QTRY_VERIFY ( w.loaded () && w.movie && w.movie->state () == QMovie::Running );
        QTest::mouseClick ( c, Qt::MiddleButton );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        auto frame = w.movie->currentFrameNumber ();
        QTest::mouseClick ( w.findChild<QToolButton*> ( "nextFrame" ), Qt::LeftButton );
        QTRY_VERIFY ( w.movie->currentFrameNumber () != frame );
        QCOMPARE ( w.movie->state (), QMovie::Paused );
        QTest::mouseClick ( c, Qt::MiddleButton );
        QTRY_VERIFY ( w.movie->state () == QMovie::Running );
        w.close ();
    }
    void exifShortcut_data ()
    {
        QTest::addColumn<QString> ( "binding" );
        QTest::newRow ( "default" ) << QString ( "Tab" );
        QTest::newRow ( "remapped" ) << QString ( "Ctrl+Shift+F8" );
        QTest::newRow ( "removed" ) << QString ();
    }
    void exifShortcut ()
    {
        QFETCH ( QString, binding );
        const QString tag    = QString ( "exif-" ) + QTest::currentDataTag ();
        const auto    config = dir.filePath ( tag + ".ini" );
        if ( binding != "Tab" )
            QSettings ( config, QSettings::IniFormat ).setValue ( "keys/exif", binding );
        Window w ( config );
        w.resize ( 780, 600 );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.activateWindow ();
        auto c = w.surface ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        auto action = w.actions.value ( "exif" );
        QVERIFY ( action && w.fileMenu->actions ().contains ( action ) );
        QCOMPARE ( action->shortcut (), QKeySequence::fromString ( binding ) );
        QSignalSpy toggles ( action, &QAction::triggered );
        QTest::keyClick ( c, Qt::Key_Tab );
        snapshot ( &w, tag + "-tab" );
        QCOMPARE ( w.exif->isVisible (), binding == "Tab" );
        QCOMPARE ( toggles.count (), binding == "Tab" ? 1 : 0 );
        if ( binding == "Tab" )
            QTest::keyClick ( c, Qt::Key_Tab );
        c->setFocus ();
        QTest::keyClick ( c, Qt::Key_Tab, Qt::ControlModifier );
        QVERIFY ( !w.exif->isVisible () );

        if ( !binding.isEmpty () )
        {
            c->setFocus ();
            QTest::keySequence ( c, action->shortcut () );
            QVERIFY ( w.exif->isVisible () );
            QTest::keySequence ( c, action->shortcut () );
            QVERIFY ( !w.exif->isVisible () );
        }
        else
            QVERIFY ( action->shortcuts ().isEmpty () );

        w.fileMenu->popup ( w.mapToGlobal ( QPoint ( 0, 56 ) ) );
        QVERIFY ( QTest::qWaitForWindowExposed ( w.fileMenu ) );
        snapshot ( w.fileMenu, tag + "-menu" );
        // QMenu can dismiss a click without pointer travel. Approach the row
        // through the popup window without moving the desktop cursor.
        const auto point = w.fileMenu->actionGeometry ( action ).center ();
        for ( int step = 1; step <= 12; ++step )
            QTest::mouseMove ( w.fileMenu->windowHandle (), { point.x (), point.y () * step / 12 } );
        QTRY_COMPARE ( w.fileMenu->activeAction (), action );
        QTest::mouseClick ( w.fileMenu, Qt::LeftButton, Qt::NoModifier, point );
        QTRY_VERIFY ( w.exif->isVisible () );
        const auto key    = action->shortcut ().toString ( QKeySequence::NativeText );
        const auto suffix = key.isEmpty () ? QString () : " (" + key + ")";
        auto       info   = w.findChild<QToolButton*> ( "infoButton" );
        auto       close  = w.findChild<QToolButton*> ( "exifClose" );
        QVERIFY ( info && close );
        QCOMPARE ( info->toolTip (), "图片 / EXIF 信息" + suffix );
        QCOMPARE ( close->toolTip (), "关闭" + suffix );
        QTest::mouseClick ( close, Qt::LeftButton );
        QVERIFY ( !w.exif->isVisible () );
    }
    void pictureMenuShortcuts ()
    {
        Window w ( dir.filePath ( "picture-menu.ini" ) );
        w.resize ( 853, 820 );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        w.popBar ( true, false );
        auto picture = w.findChild<QToolButton*> ( "pictureButton" );
        QVERIFY ( picture && !picture->icon ().isNull () );
        const auto before = picture->icon ().pixmap ( 28, 18 ).toImage ();
        auto       action = w.actions.value ( "prompts" );
        QVERIFY ( action );
        w.fileMenu->popup ( w.mapToGlobal ( QPoint ( 0, 56 ) ) );
        QTRY_VERIFY ( w.fileMenu->isVisible () );
        QVERIFY ( !w.fileMenu->actions ().contains ( action ) );
        QVERIFY ( w.QWidget::actions ().contains ( action ) );
        w.fileMenu->close ();
        w.activateWindow ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QTest::mouseClick ( picture, Qt::LeftButton );
        QTRY_VERIFY ( qApp->activePopupWidget () );
        auto popup = qApp->activePopupWidget ();
        QVERIFY ( popup->objectName () == "picturePopup" );
        auto stretch  = popup->findChild<QCheckBox*> ( "stretchSmall" );
        auto strength = popup->findChild<QSlider*> ( "sharpness" );
        QVERIFY ( stretch && strength );
        const auto prior = w.prefs.canvas.stretch;
        QTest::keyClick ( popup, Qt::Key_Z );
        QTRY_COMPARE ( w.prefs.canvas.stretch, !prior );
        QCOMPARE ( stretch->isChecked (), !prior );
        auto label = popup->findChild<QPushButton*> ( "stretchLabel" );
        QVERIFY ( label );
        QTest::mouseClick ( label, Qt::LeftButton );
        QTRY_COMPARE ( w.prefs.canvas.stretch, prior );
        QCOMPARE ( stretch->isChecked (), prior );
        QTest::keyClick ( popup, Qt::Key_S );
        QTRY_VERIFY ( strength->isEnabled () );
        QCOMPARE ( w.prefs.canvas.filter, 2 );
        QTest::keyClick ( popup, Qt::Key_8 );
        QTRY_VERIFY ( !qApp->activePopupWidget () );
        QCOMPARE ( w.prefs.mode, Mode::Width );
        QVERIFY ( picture->icon ().pixmap ( 28, 18 ).toImage () != before );
        QCOMPARE ( picture->accessibleDescription (), QString ( "适合宽度" ) );
        w.close ();
    }
    void converterDropAndZoom ()
    {
        Converter dialog ( nullptr, { fromPath ( first ) }, 0, Effects{}, true );
        dialog.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &dialog ) );
        auto list    = dialog.findChild<QTreeWidget*> ( "files" );
        auto preview = dialog.findChild<QWidget*> ( "convertPreview" );
        auto fit     = dialog.findChild<QCheckBox*> ( "previewFit" );
        auto zoom    = dialog.findChild<QLabel*> ( "previewZoom" );
        auto prefix  = dialog.findChild<QLineEdit*> ( "prefix" );
        QVERIFY ( list && preview && fit && zoom && prefix );
        QMimeData files;
        files.setUrls (
            { QUrl::fromLocalFile ( first ), QUrl::fromLocalFile ( second ), QUrl::fromLocalFile ( second ) }
        );
        QDragEnterEvent enter ( { 50, 50 }, Qt::CopyAction | Qt::MoveAction, &files, Qt::LeftButton, {} );
        QCoreApplication::sendEvent ( &dialog, &enter );
        QVERIFY ( enter.isAccepted () );
        QDropEvent drop ( { 50, 50 }, Qt::CopyAction | Qt::MoveAction, &files, Qt::LeftButton, {} );
        QCoreApplication::sendEvent ( &dialog, &drop );
        QCOMPARE ( drop.dropAction (), Qt::CopyAction );
        QCOMPARE ( list->topLevelItemCount (), 2 );
        dialog.activateWindow ();
        QTRY_VERIFY ( dialog.isActiveWindow () );
        list->setFocus ();
        QTRY_VERIFY ( list->hasFocus () );
        list->setCurrentItem ( list->topLevelItem ( 1 ), 0, QItemSelectionModel::ClearAndSelect );
        QTest::keyClick ( list, Qt::Key_Delete );
        QCOMPARE ( list->topLevelItemCount (), 1 );
        QVERIFY ( QFileInfo::exists ( first ) && QFileInfo::exists ( second ) );
        QTRY_VERIFY ( preview->accessibleDescription ().contains ( "画面 1" ) );
        QTest::mouseDClick ( preview, Qt::LeftButton );
        QVERIFY ( fit->isChecked () );
        auto        center = preview->rect ().center ();
        QWheelEvent wheel ( center, preview->mapToGlobal ( center ), {}, { 0, 120 }, {}, {}, Qt::NoScrollPhase, false );
        QCoreApplication::sendEvent ( preview, &wheel );
        QVERIFY ( !fit->isChecked () );
        QVERIFY ( !zoom->text ().isEmpty () );
        auto percent = zoom->text ();
        prefix->setText ( "test_" );
        QTRY_VERIFY ( preview->accessibleDescription ().contains ( "test_" ) );
        QCOMPARE ( zoom->text (), percent );
        dialog.reject ();
    }
    void conversionControls ()
    {
        const auto source = dir.filePath ( "原始.qoi" );
        QFile      file ( source );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        const auto bytes = fixtures::qoiPanel ();
        QCOMPARE ( file.write ( bytes ), bytes.size () );
        file.close ();
        const auto entry       = fromPath ( source );
        auto       destination = dir.filePath ( "QOI 转换" );
        Converter  dialog ( nullptr, { entry }, 0, Effects{}, true );
        dialog.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &dialog ) );
        auto sizes   = dialog.findChild<QToolButton*> ( "sizes" );
        auto filter  = dialog.findChild<QToolButton*> ( "resizeSettings" );
        auto encoder = dialog.findChild<QToolButton*> ( "formatSettings" );
        auto width   = dialog.findChild<QSpinBox*> ( "width" );
        auto height  = dialog.findChild<QSpinBox*> ( "height" );
        auto start   = dialog.findChild<QPushButton*> ( "convertStart" );
        auto folder  = dialog.findChild<QLineEdit*> ( "destination" );
        auto format  = dialog.findChild<QComboBox*> ( "format" );
        auto preview = dialog.findChild<QWidget*> ( "convertPreview" );
        QVERIFY ( sizes && filter && encoder && width && height && start && folder && format && preview );
        auto choose = [ & ] ( QToolButton* button, const QString& text, const QString& shot )
        {
            dialog.findChild<QScrollArea*> ()->ensureWidgetVisible ( button );
            auto   menu = button->menu ();
            QTimer wait;
            bool   clicked = false;
            connect (
                &wait,
                &QTimer::timeout,
                &dialog,
                [ & ]
                {
                    if ( !menu->isVisible () )
                        return;
                    wait.stop ();
                    for ( auto item : menu->actions () )
                        if ( item->text () == text && item->isEnabled () )
                        {
                            menu->setActiveAction ( item );
                            snapshot ( menu, shot );
                            QSignalSpy invoked ( item, &QAction::triggered );
                            QTest::keyClick ( menu, Qt::Key_Return );
                            clicked = invoked.size () == 1;
                            if ( menu->isVisible () )
                                menu->close ();
                            return;
                        }
                    menu->close ();
                }
            );
            wait.start ( 90 );
            QTest::mouseClick ( button, Qt::LeftButton );
            return clicked;
        };
        folder->setText ( destination );
        QVERIFY ( choose ( sizes, "交换宽高", "convert-sizes" ) );
        QCOMPARE ( width->value (), 480 );
        QCOMPARE ( height->value (), 640 );
        QVERIFY ( choose ( filter, "Lanczos 插值", "convert-filter" ) );
        QVERIFY ( choose ( filter, "轻微 · 15%", "convert-sharpness" ) );
        QVERIFY ( choose ( encoder, "高压缩", "convert-encoding" ) );
        format->setCurrentIndex ( format->findData ( "png" ) );
        width->setValue ( 105 );
        height->setValue ( 90 );
        QTRY_VERIFY ( preview->accessibleDescription ().contains ( "105 × 65" ) );
        Conversion settings;
        settings.destination             = destination;
        settings.size                    = { 105, 90 };
        settings.resize                  = Resize::Inside;
        settings.sampling                = 2;
        settings.sharpness               = 15;
        settings.encoding.pngCompression = 100;
        const auto expected              = previewOne ( entry, settings );
        QVERIFY ( expected.error.isEmpty () );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( dialog.findChild<QPushButton*> ( "showOutput" )->isVisible () );
        auto files = QDir ( destination ).entryList ( { "*.png" }, QDir::Files );
        QCOMPARE ( files.size (), 1 );
        auto target = QDir ( destination ).filePath ( files.first () );
        QCOMPARE ( QFileInfo ( target ).size (), expected.bytes );
        QCOMPARE ( QImage ( target ), expected.image );
        settings.encoding.pngCompression = 0;
        auto uncompressed                = previewOne ( entry, settings );
        QVERIFY ( uncompressed.bytes > expected.bytes );
        QCOMPARE ( uncompressed.image, expected.image );
        format->setCurrentIndex ( format->findData ( "jpg" ) );
        QVERIFY ( choose ( encoder, "渐进式显示", "convert-jpeg" ) );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( dialog.findChild<QPushButton*> ( "showOutput" )->isVisible () );
        files = QDir ( destination ).entryList ( { "*.jpg" }, QDir::Files );
        QCOMPARE ( files.size (), 1 );
        QFile jpeg ( QDir ( destination ).filePath ( files.first () ) );
        QVERIFY ( jpeg.open ( QIODevice::ReadOnly ) );
        QVERIFY ( jpeg.readAll ().contains ( QByteArray::fromHex ( "ffc2" ) ) );
        QFile original ( source );
        QVERIFY ( original.open ( QIODevice::ReadOnly ) );
        QCOMPARE ( original.readAll (), bytes );
        dialog.close ();
    }
    void converterPresets ()
    {
        const auto config = dir.filePath ( "presets.ini" );
        {
            QSettings settings ( config, QSettings::IniFormat );
            Converter dialog ( nullptr, { fromPath ( first ) }, 0, {}, true, &settings );
            dialog.show ();
            QVERIFY ( QTest::qWaitForWindowExposed ( &dialog ) );
            auto action = dialog.findChild<QAction*> ( "editPresets" );
            QVERIFY ( action );
            for ( int pass = 0; pass < 2; ++pass )
            {
                QTimer inspect;
                bool   edited = false;
                connect (
                    &inspect,
                    &QTimer::timeout,
                    &dialog,
                    [ & ]
                    {
                        auto modal = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                        if ( !modal )
                            return;
                        inspect.stop ();
                        auto list   = modal->findChild<QListWidget*> ( "presetList" );
                        auto width  = modal->findChild<QSpinBox*> ( "presetWidth" );
                        auto height = modal->findChild<QSpinBox*> ( "presetHeight" );
                        auto add    = modal->findChild<QPushButton*> ( "presetAdd" );
                        auto reset  = modal->findChild<QPushButton*> ( "presetReset" );
                        auto save   = modal->findChild<QPushButton*> ( "presetSave" );
                        if ( !list || !width || !height || !add || !save || !reset )
                        {
                            modal->reject ();
                            return;
                        }
                        const auto before = list->count ();
                        if ( pass == 0 )
                        {
                            QTest::mouseClick ( add, Qt::LeftButton );
                            width->setValue ( 312 );
                            height->setValue ( 208 );
                            edited = list->count () == before + 1 && list->currentItem ()->text () == "312 × 208";
                            snapshot ( modal, "edit-presets" );
                            QTest::mouseClick ( save, Qt::LeftButton );
                        }
                        else
                        {
                            QTest::mouseClick ( reset, Qt::LeftButton );
                            edited = list->count () == before - 1;
                            QTest::keyClick ( modal, Qt::Key_Escape );
                        }
                    }
                );
                inspect.start ( 50 );
                action->trigger ();
                QVERIFY ( edited );
            }
        }
        QSettings saved ( config, QSettings::IniFormat );
        Converter dialog ( nullptr, { fromPath ( first ) }, 0, {}, true, &saved );
        dialog.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &dialog ) );
        auto sizes   = dialog.findChild<QToolButton*> ( "sizes" );
        auto preview = dialog.findChild<QWidget*> ( "convertPreview" );
        QVERIFY ( sizes && preview );
        auto menu    = sizes->menu ();
        auto actions = menu->actions ();
        auto item    = std::find_if (
            actions.begin (),
            actions.end (),
            [] ( auto a )
            {
                return a->text () == "312 × 208";
            }
        );
        QVERIFY ( item != actions.end () );
        menu->popup ( sizes->mapToGlobal ( QPoint ( 0, sizes->height () ) ) );
        QTRY_VERIFY ( menu->isVisible () );
        menu->setActiveAction ( *item );
        QTest::keyClick ( menu, Qt::Key_Return );
        QTRY_VERIFY ( preview->accessibleDescription ().contains ( "139 × 208" ) );
        dialog.reject ();
    }
    void converterDestinations ()
    {
        const QString a = dir.filePath ( "左侧 & A" ), b = dir.filePath ( "右侧 B" );
        QVERIFY ( QDir ().mkpath ( a ) && QDir ().mkpath ( b ) );
        const auto one = a + "/原图.png", two = b + "/原图.png";
        fixture ( one, Qt::blue );
        fixture ( two, Qt::red );
        auto bytes = [] ( const QString& path )
        {
            QFile f ( path );
            return f.open ( QIODevice::ReadOnly ) ? f.readAll () : QByteArray{};
        };
        const auto left = bytes ( one ), right = bytes ( two );
        QVERIFY ( !left.isEmpty () && left != right );
        Converter c ( nullptr, { fromPath ( one ), fromPath ( two ) }, 0, {}, true );
        c.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &c ) );
        auto mode    = c.findChild<QComboBox*> ( "destinationMode" );
        auto sub     = c.findChild<QLineEdit*> ( "outputSubfolder" );
        auto target  = c.findChild<QLineEdit*> ( "outputPreview" );
        auto jump    = c.findChild<QPushButton*> ( "jumpToOutput" );
        auto prefix  = c.findChild<QLineEdit*> ( "prefix" );
        auto all     = c.findChild<QPushButton*> ( "all" );
        auto start   = c.findChild<QPushButton*> ( "convertStart" );
        auto open    = c.findChild<QPushButton*> ( "showOutput" );
        auto status  = c.findChild<QLabel*> ( "conversionStatus" );
        auto errors  = c.findChild<QPlainTextEdit*> ();
        auto threads = c.findChild<QComboBox*> ( "threads" );
        auto area    = c.findChild<QScrollArea*> ();
        QVERIFY ( mode && sub && target && prefix && all && start && open && status && errors && threads && area );
        QVERIFY ( jump );
        QTest::mouseClick ( all, Qt::LeftButton );
        prefix->clear ();
        mode->setCurrentIndex ( 2 );
        sub->setText ( "../bad" );
        QVERIFY ( !start->isEnabled () );
        sub->setText ( "预览" );
        QTRY_COMPARE ( QDir::fromNativeSeparators ( target->text () ), a + "/预览/原图.png" );
        area->ensureWidgetVisible ( jump );
        QTest::mouseClick ( jump, Qt::LeftButton );
        QTRY_VERIFY ( !mode->visibleRegion ().isEmpty () );
        QTRY_VERIFY ( target->visibleRegion ().boundingRect ().height () == target->height () );
        snapshot ( &c, "converter-output" );
        QTest::mouseClick ( target, Qt::LeftButton );
        QTest::keyClick ( target, Qt::Key_A, Qt::ControlModifier );
        QCOMPARE ( target->selectedText (), QDir::toNativeSeparators ( a + "/预览/原图.png" ) );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( open->isVisible () && open->menu () );
        QCOMPARE ( open->menu ()->actions ().size (), 2 );
        for ( auto dir : { a, b } )
            QVERIFY ( QFileInfo::exists ( dir + "/预览/原图.png" ) );
        mode->setCurrentIndex ( 1 );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( open->isVisible () && open->menu () );
        QVERIFY ( QFileInfo::exists ( a + "/原图 (2).png" ) && QFileInfo::exists ( b + "/原图 (2).png" ) );
        mode->setCurrentIndex ( 2 );
        sub->setText ( "混合" );
        QFile blocked ( a + "/混合" );
        QVERIFY ( blocked.open ( QIODevice::WriteOnly ) );
        blocked.write ( "preserve" );
        blocked.close ();
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( errors->isVisible () && status->text ().contains ( "已保存 1 张，失败 1 张" ) );
        QVERIFY ( !open->menu () && open->isVisible () );
        QCOMPARE ( bytes ( blocked.fileName () ), QByteArray ( "preserve" ) );
        QVERIFY ( QFileInfo::exists ( b + "/混合/原图.png" ) );
        sub->setText ( "停止" );
        threads->setCurrentIndex ( 1 );
        start->click ();
        start->click ();
        QTRY_VERIFY ( status->text ().contains ( "已停止" ) );
        QVERIFY ( !QFileInfo::exists ( b + "/停止" ) );
        QCOMPARE ( bytes ( one ), left );
        QCOMPARE ( bytes ( two ), right );
        c.close ();
    }
    void batchDialog ()
    {
        auto      source = scan ( { gallery } );
        auto      target = dir.filePath ( "交互导出" );
        Converter d ( nullptr, source.entries, 0, Effects{}, true );
        d.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &d ) );
        auto input  = d.findChild<QLineEdit*> ( "destination" );
        auto fmt    = d.findChild<QComboBox*> ( "format" );
        auto select = d.findChild<QPushButton*> ( "all" );
        auto start  = d.findChild<QPushButton*> ( "convertStart" );
        QVERIFY ( input && fmt && select && start );
        input->setText ( target );
        fmt->setCurrentIndex ( fmt->findData ( "png" ) );
        QTest::mouseClick ( select, Qt::LeftButton );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_COMPARE_WITH_TIMEOUT ( QDir ( target ).entryList ( { "*.png" }, QDir::Files ).size (), 3, 8000 );
        QTRY_VERIFY ( d.findChild<QPushButton*> ( "showOutput" )->isVisible () );
        d.close ();
    }
    void compactMenusAndSettings ()
    {
        Window w ( dir.filePath ( "compact.ini" ) );
        w.resize ( 640, 380 );
        w.show ();
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        auto menu = w.contextMenu;
        w.popup ( w.mapToGlobal ( QPoint ( 610, 310 ) ) );
        QTRY_VERIFY ( menu->isVisible () );
        const auto firstRect = menu->actionGeometry ( w.actions[ "open" ] );
        const auto lastRect  = menu->actionGeometry ( w.actions[ "quit" ] );
        QCOMPARE ( firstRect.x (), lastRect.x () );
        snapshot ( menu, "compact-menu" );
        if ( lastRect.bottom () >= menu->height () )
        {
            const auto  point = menu->rect ().center ();
            QWheelEvent wheel ( point, menu->mapToGlobal ( point ), {}, { 0, -120 }, {}, {}, Qt::NoScrollPhase, false );
            QCoreApplication::sendEvent ( menu, &wheel );
            QTRY_VERIFY ( menu->actionGeometry ( w.actions[ "open" ] ).y () < firstRect.y () );
        }
        QTest::keyClick ( menu, Qt::Key_End );
        QTRY_COMPARE ( menu->activeAction (), w.actions[ "quit" ] );
        QVERIFY ( menu->rect ().contains ( menu->actionGeometry ( menu->activeAction () ) ) );
        snapshot ( menu, "compact-menu-end" );
        QTest::keyClick ( menu, Qt::Key_Escape );
        QTRY_VERIFY ( !menu->isVisible () );

        w.fileMenu->popup ( w.mapToGlobal ( QPoint ( 6, 57 ) ) );
        QTRY_VERIFY ( w.fileMenu->isVisible () );
        snapshot ( w.fileMenu, "compact-file" );
        QTest::keyClick ( w.fileMenu, Qt::Key_End );
        QTRY_COMPARE ( w.fileMenu->activeAction (), w.actions[ "quit" ] );
        QVERIFY ( w.fileMenu->rect ().contains ( w.fileMenu->actionGeometry ( w.fileMenu->activeAction () ) ) );
        snapshot ( w.fileMenu, "compact-file-end" );
        QTest::keyClick ( w.fileMenu, Qt::Key_Escape );
        QTRY_VERIFY ( !w.fileMenu->isVisible () );
        bool   allVisible = true, editable = false;
        QTimer inspect;
        connect (
            &inspect,
            &QTimer::timeout,
            &w,
            [ & ]
            {
                auto dialog = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                if ( !dialog )
                    return;
                inspect.stop ();
                dialog->resize ( 630, 414 );
                QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
                snapshot ( dialog, "compact-settings" );
                for ( int i = 0; i < 11; ++i )
                {
                    auto tab = dialog->findChild<QToolButton*> ( "settingsTab" + QString::number ( i ) );
                    if ( !tab || tab->visibleRegion ().boundingRect () != tab->rect () )
                    {
                        allVisible = false;
                        break;
                    }
                    if ( i == 4 )
                    {
                        QTest::mouseClick ( tab, Qt::LeftButton );
                        QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
                        auto field = dialog->findChild<QKeySequenceEdit*> ();
                        editable =
                            field && field->isVisible () && field->visibleRegion ().boundingRect () == field->rect ();
                        snapshot ( dialog, "compact-shortcuts" );
                    }
                }
                dialog->reject ();
            }
        );
        inspect.start ( 80 );
        w.options ();
        QVERIFY ( allVisible );
        QVERIFY ( editable );
        w.close ();
    }
    void compactConversion ()
    {
        const auto name = dir.filePath ( "晨风与云海 - 这是一张文件名非常长的色卡 (2026-12).png" );
        fixture ( name, QColor ( "#fd8836" ), QSize ( 720, 720 ) );
        const auto bad = dir.filePath ( "损坏色卡.png" );
        QFile      file ( bad );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        file.write ( "bad" );
        file.close ();
        Converter c ( nullptr, { fromPath ( name ), fromPath ( bad ) }, 0, {}, true );
        c.resize ( 685, 445 );
        c.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &c ) );
        auto preview = c.findChild<QWidget*> ( "convertPreview" );
        auto details = c.findChild<QWidget*> ( "previewDetails" );
        auto fit     = c.findChild<QCheckBox*> ( "previewFit" );
        auto zoom    = c.findChild<QLabel*> ( "previewZoom" );
        auto status  = c.findChild<QLabel*> ( "conversionStatus" );
        auto start   = c.findChild<QPushButton*> ( "convertStart" );
        auto output  = c.findChild<QPushButton*> ( "showOutput" );
        auto folder  = c.findChild<QLineEdit*> ( "destination" );
        auto all     = c.findChild<QPushButton*> ( "all" );
        QVERIFY ( preview && details && fit && zoom && status && start && output && folder && all );
        const auto target = dir.filePath ( "小窗" );
        folder->setText ( target );
        QTRY_VERIFY ( preview->accessibleDescription ().contains ( QFileInfo ( name ).fileName () ) );
        QTest::mouseClick ( fit, Qt::LeftButton, {}, QPoint ( 7, fit->height () / 2 ) );
        QVERIFY ( fit->isVisible () && fit->isChecked () );
        QTRY_VERIFY (
            zoom->text ().endsWith ( '%' ) && zoom->width () >= zoom->fontMetrics ().horizontalAdvance ( zoom->text () )
        );
        const auto image = preview->grab ().toImage ().scaled ( preview->size () );
        // The complete square, including the top-left marker, must be visible
        // below the details card.
        const int span = qMin ( image.width (), image.height () - details->geometry ().bottom () - 7 );
        QVERIFY ( span > 260 );
        auto sample = [ & ] ( int edge )
        {
            return image.pixelColor ( image.width () / 2 - span / 2 + edge, image.height () - span + edge );
        };
        QCOMPARE ( sample ( 15 ), QColor ( 23, 71, 111 ) );
        QCOMPARE ( sample ( span - 15 ), QColor ( "#fd8836" ) );
        snapshot ( &c, "compact-fit" );
        QTest::mouseClick ( all, Qt::LeftButton );
        QTest::mouseClick ( start, Qt::LeftButton );
        QTRY_VERIFY ( output->isVisible () );
        c.resize ( 655, 345 );
        QTRY_VERIFY ( status->isVisible () && status->text ().contains ( "已保存 1 张，失败 1 张" ) );
        QTRY_VERIFY ( status->width () >= status->fontMetrics ().horizontalAdvance ( status->text () ) );
        QVERIFY ( c.rect ().contains ( start->geometry () ) && c.rect ().contains ( output->geometry () ) );
        QCOMPARE ( QDir ( target ).entryList ( { "*.png" }, QDir::Files ).size (), 1 );
        QTRY_VERIFY ( !preview->accessibleDescription ().contains ( QFileInfo ( name ).fileName () ) );
        snapshot ( &c, "compact-result" );
        c.resize ( QSize ( 1488, 865 ).boundedTo ( c.screen ()->availableGeometry ().size () - QSize ( 18, 65 ) ) );
        QTRY_VERIFY ( fit->isVisible () && fit->isChecked () );
        QTest::mouseClick ( fit, Qt::LeftButton, {}, QPoint ( 7, fit->height () / 2 ) );
        QVERIFY ( !fit->isChecked () );
        c.reject ();
    }
    void themeChrome ()
    {
        const auto path = dir.filePath ( "appearance.ini" );
        QSettings config ( path, QSettings::IniFormat );
        config.setValue ( "keys/exif", "" );
        config.setValue ( "background", int ( Backdrop::Black ) );
        Window w ( path );
        w.prefs.canvas.animation = false;
        w.resize ( 840, 550 );
        w.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &w ) );
        QVERIFY ( w.startPanel->isVisible () );
        for ( auto id : { "start_open", "start_folder" } )
        {
            auto button = w.startPanel->findChild<QPushButton*> ( id );
            QVERIFY ( button && button->isVisible () && !button->accessibleName ().isEmpty () );
        }
        auto preferences = w.findChild<QToolButton*> ( "preferencesButton" );
        QVERIFY ( preferences && preferences->isVisible () );
        auto change = [ & ] ( int value, bool accept )
        {
            bool edited = false;
            QTimer::singleShot ( 100, &w, [ & ]
            {
                auto dialog = qApp->activeModalWidget ();
                if ( !dialog )
                    return;
                auto tab = dialog->findChild<QToolButton*> ( "settingsTab1" );
                auto theme = dialog->findChild<QComboBox*> ( "viewTheme" );
                auto done = dialog->findChild<QPushButton*> ( accept ? "settingsApply" : "settingsCancel" );
                if ( !tab || !theme || !done )
                {
                    dialog->close ();
                    return;
                }
                QTest::mouseClick ( tab, Qt::LeftButton );
                theme->setFocus ();
                QTest::keyClick ( theme, value == 1 ? Qt::Key_End : Qt::Key_Home );
                edited = theme->isVisible () && theme->currentIndex () == value;
                QTest::mouseClick ( done, Qt::LeftButton );
            } );
            QTest::mouseClick ( preferences, Qt::LeftButton );
            QVERIFY ( edited );
        };
        const auto initial = w.palette ().color ( QPalette::Window );
        change ( 1, false );
        QCOMPARE ( w.palette ().color ( QPalette::Window ), initial );
        change ( 1, true );
        QVERIFY ( w.palette ().color ( QPalette::Window ).lightness () > 220 );
        QCOMPARE ( w.prefs.canvas.background, Backdrop::Black );
        QVERIFY ( w.actions[ "exif" ]->shortcuts ().isEmpty () );
        w.open ( { first } );
        QTRY_VERIFY ( w.loaded () );
        QVERIFY ( !w.startPanel->isVisible () );
        w.popBar ( true, true );
        for ( int width : { 390, 465, 495, 565, 640, 701, 768, 853, 1100, 1280 } )
        {
            w.resize ( width, 460 );
            QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
            w.popBar ( true, true );
            for ( auto bar : { w.top, w.bottom } )
            {
                QVERIFY ( w.sheet->rect ().contains ( bar->geometry () ) );
                for ( auto child : bar->findChildren<QAbstractButton*> () )
                {
                    if ( !child->isVisible () || child->window () != &w )
                        continue;
                    const QRect box ( child->mapTo ( bar, QPoint () ), child->size () );
                    QVERIFY2 ( bar->rect ().contains ( box ), qPrintable ( child->objectName () + QString::number ( width ) ) );
                }
            }
            QVERIFY2 ( !w.fileTitle->text ().isEmpty () && w.fileTitle->width () > 34,
                       qPrintable ( QString ( "window %1, caption %2, text %3" ).arg ( width ).arg ( w.fileTitle->width () ).arg ( w.fileTitle->text () ) ) );
            if ( width == 390 || width == 853 || width == 1280 )
                snapshot ( &w, "chrome-" + QString::number ( width ) );
        }
        w.resize ( 853, 620 );
        w.toggleStrip ();
        QTest::qWait ( 150 );
        w.popBar ( true, true );
        snapshot ( &w, "chrome-strip" );
        auto crop = w.findChild<QToolButton*> ( "cropButton" );
        QVERIFY ( crop && crop->isVisible () );
        QTest::mouseClick ( crop, Qt::LeftButton );
        auto c = w.surface ();
        QVERIFY ( c->cropping () );
        w.popBar ( false, false );
        auto center = c->rect ().center ();
        QTest::mousePress ( c, Qt::LeftButton, Qt::NoModifier, center - QPoint ( 104, 126 ) );
        auto end = center + QPoint ( 112, 142 );
        QMouseEvent drag ( QEvent::MouseMove, end, c->mapToGlobal ( end ), Qt::NoButton, Qt::LeftButton, {} );
        QCoreApplication::sendEvent ( c, &drag );
        QTest::mouseRelease ( c, Qt::LeftButton, {}, end );
        QVERIFY ( !c->selection ().isEmpty () );
        snapshot ( &w, "chrome-crop" );
        // Offscreen platforms don't restore the active window when an options
        // dialog closes. Window shortcuts need the same focus as a real click.
        w.activateWindow ();
        c->setFocus ();
        QTRY_VERIFY ( c->hasFocus () );
        QTest::keyClick ( c, Qt::Key_Escape );
        QVERIFY ( !c->cropping () );
        w.closeFile ();
        QVERIFY ( w.startPanel->isVisible () );
        w.close ();
        Window restored ( path );
        QCOMPARE ( restored.prefs.theme, 1 );
        QCOMPARE ( restored.prefs.canvas.background, Backdrop::Black );
        QVERIFY ( restored.actions[ "exif" ]->shortcuts ().isEmpty () );
    }

    void visualWorkflows_data ()
    {
        QTest::addColumn<int> ( "theme" );
        QTest::newRow ( "dark" ) << 0;
        QTest::newRow ( "light" ) << 1;
    }
    void visualWorkflows ()
    {
        QFETCH ( int, theme );
        auto source = qEnvironmentVariable ( "ASTRA_VIEW_FIXTURE" );
        if ( source.isEmpty () )
            source = second;
        auto config = dir.filePath ( QString ( "visual-%1.ini" ).arg ( theme ) );
        QSettings ( config, QSettings::IniFormat ).setValue ( "theme", theme );
        Window w ( config );
        w.resize ( 853, 1035 );
        w.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &w ) );
        w.popBar ( true, false );
        snapshot ( &w, "01-home" );
        w.open ( { source } );
        QTRY_VERIFY ( w.loaded () );
        const auto title = nativeTitle ( &w );
        QVERIFY2 (
            title.contains ( QFileInfo ( source ).fileName () ) && title.count ( "AstraView" ) <= 1,
            qPrintable ( title )
        );
        w.popBar ( false, false );
        QTest::qWait ( 230 );
        snapshot ( &w, "02-image" );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.surface ()->hasFocus () );
        QTest::keyClick ( w.surface (), Qt::Key_Tab );
        QTRY_VERIFY ( w.exif->isVisible () );
        snapshot ( &w, "03-info" );
        QTest::keyClick ( w.surface (), Qt::Key_Tab );
        w.popBar ( true, false );
        QTest::qWait ( 150 );
        snapshot ( &w, "04-toolbar" );
        auto picture = w.findChild<QToolButton*> ( "pictureButton" );
        QVERIFY ( picture );
        QTest::mouseClick ( picture, Qt::LeftButton );
        QTRY_VERIFY ( qApp->activePopupWidget () != nullptr );
        auto popup = qApp->activePopupWidget ();
        QCOMPARE ( popup->objectName (), QString ( "picturePopup" ) );
        QCoreApplication::processEvents ( QEventLoop::ExcludeUserInputEvents );
        snapshot ( popup, "04-picture" );
        snapshot ( &w, "04-picture-window", popup );
        auto sharpen = popup->findChild<QRadioButton*> ( "filter2" );
        auto soft    = popup->findChild<QRadioButton*> ( "filter1" );
        auto slider  = popup->findChild<QSlider*> ( "sharpness" );
        QVERIFY ( sharpen && soft && slider );
        QVERIFY ( !slider->isEnabled () );
        QTest::mouseClick ( sharpen, Qt::LeftButton, Qt::NoModifier, QPoint ( 18, 15 ) );
        QVERIFY ( slider->isEnabled () );
        QTest::keyClick ( slider, Qt::Key_Right );
        QCOMPARE ( w.prefs.canvas.sharpness, 21 );
        QTest::mouseClick ( soft, Qt::LeftButton, Qt::NoModifier, QPoint ( 18, 15 ) );
        QVERIFY ( !slider->isEnabled () );
        auto fit = popup->findChild<QToolButton*> ( "selectMode0" );
        QVERIFY ( fit );
        QTest::mouseClick ( fit, Qt::LeftButton );
        QTRY_VERIFY ( !qApp->activePopupWidget () );
        w.activateWindow ();
        QTRY_VERIFY ( w.isActiveWindow () );
        w.fileMenu->popup ( w.mapToGlobal ( QPoint ( 1, 55 ) ) );
        QTRY_VERIFY ( w.fileMenu->isVisible () );
        snapshot ( w.fileMenu, "04-file" );
        snapshot ( &w, "04-file-window", w.fileMenu );
        w.fileMenu->hide ();
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        w.popBar ( false, true );
        QTest::qWait ( 150 );
        snapshot ( &w, "05-footer" );
        bool checked = false;
        QTimer::singleShot (
            120,
            &w,
            [ & ]
            {
                auto dlg = qApp->activeModalWidget ();
                if ( !dlg )
                    return;
                auto pages = dlg->findChild<QStackedWidget*> ( "settingsPages" );
                auto apply = dlg->findChild<QPushButton*> ( "settingsApply" );
                if ( !pages || !apply )
                {
                    dlg->close ();
                    return;
                }
                snapshot ( dlg, "06-settings" );
                checked = pages->count () == 11;
                for ( int i = 0; i < pages->count (); ++i )
                {
                    auto b = dlg->findChild<QToolButton*> ( "settingsTab" + QString::number ( i ) );
                    if ( !b )
                    {
                        checked = false;
                        break;
                    }
                    QTest::mouseClick ( b, Qt::LeftButton );
                    if ( pages->currentIndex () != i )
                        checked = false;
                    if ( i == 1 || i == 4 || i == 5 )
                        snapshot ( dlg, "settings-" + QString::number ( i ) );
                }
                QTest::mouseClick ( apply, Qt::LeftButton );
            }
        );
        QTest::keyClick ( w.surface (), Qt::Key_F5 );
        QVERIFY ( checked );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        QString aboutTitle, converterTitle;
        bool    guideValid = false;
        QTimer::singleShot (
            130,
            &w,
            [ & ]
            {
                auto dlg = qApp->activeModalWidget ();
                if ( !dlg )
                    return;
                if ( auto list = dlg->findChild<QTableWidget*> () )
                {
                    guideValid = list->rowCount () > 0;
                    for ( int i = 0; i < list->rowCount (); ++i )
                        guideValid &= !list->item ( i, 1 )->text ().isEmpty ();
                }
                aboutTitle = nativeTitle ( dlg );
                snapshot ( dlg, "11-shortcuts" );
                dlg->close ();
            }
        );
        QTest::keyClick ( w.surface (), Qt::Key_F1 );
        QVERIFY ( guideValid );
        QVERIFY2 ( aboutTitle.contains ( "关于" ) && aboutTitle.count ( "AstraView" ) <= 1, qPrintable ( aboutTitle ) );
        w.activateWindow ();
        w.surface ()->setFocus ();
        QTRY_VERIFY ( w.isActiveWindow () );
        bool conversion = false;
        QTimer::singleShot (
            460,
            &w,
            [ & ]
            {
                auto dlg = qApp->activeModalWidget ();
                if ( !dlg )
                    return;
                conversion     = dlg->objectName () == "converter";
                converterTitle = nativeTitle ( dlg );
                snapshot ( dlg, "07-converter" );
                dlg->close ();
            }
        );
        QTest::keyClick ( w.surface (), Qt::Key_T, Qt::ControlModifier );
        QVERIFY ( conversion );
        QVERIFY2 (
            converterTitle.contains ( "图片转换" ) && converterTitle.count ( "AstraView" ) <= 1,
            qPrintable ( converterTitle )
        );
        qInfo ().noquote () << title << "|" << aboutTitle << "|" << converterTitle;
        w.togglePanel ( 1 );
        QVERIFY ( w.panel->isVisible () );
        QVERIFY ( !w.panel->geometry ().intersects ( w.top->geometry () ) || !w.topVisible );
        snapshot ( &w, "08-adjust" );
        w.togglePanel ( 0 );
        snapshot ( &w, "09-detail" );
        w.close ();
    }
};
} // namespace view
QTEST_MAIN ( view::WorkflowTest )
#include "test_view.moc"
