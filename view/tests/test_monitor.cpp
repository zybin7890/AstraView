// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "monitor.h"
#include "window.h"
#ifdef ASTRA_VIEW_HDR
#include "hdrfixtures.h"
#endif
#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QWindow>

namespace view
{
namespace
{
QImage sample ( QSize size = { 160, 100 } )
{
    QImage picture ( size, QImage::Format_RGB32 );
    picture.fill ( QColor ( 215, 53, 79 ) );
    picture.setColorSpace ( QColorSpace::SRgb );
    return picture;
}
QColor center ( QWidget& w, int dx = 0 )
{
    const QImage image = w.grab ().toImage ();
    return image.pixelColor ( image.width () / 2 + dx, image.height () / 2 );
}
bool writeFile ( const QString& path, const QByteArray& bytes )
{
    QFile profile ( path );
    return profile.open ( QIODevice::WriteOnly ) && profile.write ( bytes ) == bytes.size ();
}
} // namespace

class MonitorTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        styleApp ();
        qApp->addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
    }

    void switchAndRefresh ()
    {
        const auto        a = dir.filePath ( "广色域.icc" ), b = dir.filePath ( "second.icm" );
        const QColorSpace p3 ( QColorSpace::DisplayP3 ), adobe ( QColorSpace::AdobeRgb );
        QVERIFY ( writeFile ( a, p3.iccProfile () ) );
        QVERIFY ( writeFile ( b, adobe.iccProfile () ) );
        auto   path = a;
        Canvas canvas;
        canvas.resize ( 360, 240 );
        int            lookups = 0;
        MonitorProfile watch (
            &canvas,
            [ & ] ( WId )
            {
                ++lookups;
                return path;
            }
        );
        connect ( &watch, &MonitorProfile::targetChanged, &canvas, &Canvas::setMonitorSpace );
        QSignalSpy changes ( &watch, &MonitorProfile::targetChanged );
        const auto image  = sample ();
        const auto red    = image.pixelColor ( 0, 0 );
        const auto mapped = [ & ] ( const QColorSpace& space )
        {
            return image.convertedToColorSpace ( QColorSpace::fromIccProfile ( space.iccProfile () ) )
                .pixelColor ( 0, 0 );
        };
        canvas.setFrames ( { image }, Mode::Actual );
        canvas.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &canvas ) );
        QCOMPARE ( lookups, 0 );
        QCOMPARE ( center ( canvas ), red );
        watch.setEnabled ( true );
        QCOMPARE ( changes.size (), 1 );
        QCOMPARE ( center ( canvas ), mapped ( p3 ) );
        QVERIFY ( center ( canvas ) != red );
        auto count = lookups;
        for ( int i = 0; i < 4; ++i )
            QCOMPARE ( center ( canvas ), mapped ( p3 ) );
        QCOMPARE ( lookups, count );
        // Emit the actual QWindow signal; only the profile path lookup is synthetic.
        auto changed = [ & ]
        {
            canvas.windowHandle ()->screenChanged ( canvas.screen () );
        };
        changed ();
        QCOMPARE ( changes.size (), 1 );
        path = b;
        changed ();
        QCOMPARE ( changes.size (), 2 );
        QCOMPARE ( center ( canvas ), mapped ( adobe ) );
        QVERIFY ( writeFile ( b, p3.iccProfile () ) );
        watch.configurationChanged ();
        watch.configurationChanged ();
        QTRY_COMPARE ( changes.size (), 3 );
        QCOMPARE ( center ( canvas ), mapped ( p3 ) );
        QVERIFY ( writeFile ( b, QByteArray ( 256, '?' ) ) );
        changed ();
        QCOMPARE ( center ( canvas ), red );
        path.clear ();
        changed ();
        QCOMPARE ( center ( canvas ), red );
        path = a;
        changed ();
        QCOMPARE ( center ( canvas ), mapped ( p3 ) );
        QCOMPARE ( canvas.displayed ().cacheKey (), image.cacheKey () );
        const auto file = dir.filePath ( "export.png" );
        QVERIFY ( saveImage ( canvas.displayed (), file, "png", 100 ).isEmpty () );
        const QImage saved ( file );
        QCOMPARE ( saved.pixelColor ( 0, 0 ), red );
        QCOMPARE ( saved.colorSpace (), image.colorSpace () );
        auto untagged = image;
        untagged.setColorSpace ( {} );
        canvas.setAnimationFrame ( untagged );
        QCOMPARE ( center ( canvas ), mapped ( p3 ) );
        QVERIFY ( !canvas.displayed ().colorSpace ().isValid () );
        auto wide = image;
        wide.setColorSpace ( QColorSpace::AdobeRgb );
        canvas.setAnimationFrame ( wide );
        QCOMPARE ( center ( canvas ), wide.convertedToColorSpace ( p3 ).pixelColor ( 0, 0 ) );
        path.clear ();
        changed ();
        QCOMPARE ( center ( canvas ), wide.convertedToColorSpace ( QColorSpace::SRgb ).pixelColor ( 0, 0 ) );
        watch.setEnabled ( false );
        QCOMPARE ( center ( canvas ), red );
        QCOMPARE ( canvas.displayed ().colorSpace (), QColorSpace ( QColorSpace::AdobeRgb ) );
    }

    void pagesAndAsync ()
    {
        Canvas canvas;
        canvas.resize ( 440, 260 );
        const auto        image = sample ();
        const QColorSpace target ( QColorSpace::AdobeRgb );
        const auto        expected = image.convertedToColorSpace ( target ).pixelColor ( 0, 0 );
        const auto        red      = image.pixelColor ( 0, 0 );
        canvas.setMonitorSpace ( target );
        canvas.setHdrPages ( { false, true } );
        canvas.setFrames ( { image, image }, Mode::Pair );
        canvas.show ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &canvas ) );
        QCOMPARE ( center ( canvas, -60 ), expected );
        QCOMPARE ( center ( canvas, 60 ), red );
        canvas.setHdrPages ( { false } );
        canvas.setFrames ( { sample ( { 2048, 1536 } ) }, Mode::Actual );
        canvas.setMonitorSpace ( QColorSpace::DisplayP3 );
        canvas.setMonitorSpace ( target );
        QTRY_COMPARE ( center ( canvas ), expected );
        canvas.setMode ( Mode::Fit );
        QTest::qWait ( 240 );
        QCOMPARE ( center ( canvas ), expected );
        canvas.setMonitorSpace ( QColorSpace::DisplayP3 );
        auto newer = sample ();
        newer.fill ( Qt::green );
        canvas.setFrames ( { newer }, Mode::Actual );
        const auto green = newer.convertedToColorSpace ( QColorSpace::DisplayP3 ).pixelColor ( 0, 0 );
        QTest::qWait ( 180 );
        QCOMPARE ( center ( canvas ), green );
        QCOMPARE ( canvas.displayed (), newer );
    }

#ifdef ASTRA_VIEW_HDR
    void hdrIsolation ()
    {
        const auto path = dir.filePath ( "hdr.avif" );
        QVERIFY ( writeFile ( path, QByteArray::fromBase64 ( hdr::fixtures[ 0 ].base64 ) ) );
        Window w ( dir.filePath ( "hdr.ini" ) );
        w.show ();
        w.open ( { path } );
        QTRY_VERIFY ( w.loaded () );
        auto canvas   = w.surface ();
        auto original = canvas->displayed ();
        QCOMPARE ( original.format (), QImage::Format_RGBA64 );
        const auto before = center ( *canvas );
        canvas->setMonitorSpace ( QColorSpace::SRgbLinear );
        QCOMPARE ( center ( *canvas ), before );
        QCOMPARE ( canvas->displayed (), original );
        const auto normal = sample ();
        w.openMemory ( normal );
        const auto mapped = normal.convertedToColorSpace ( QColorSpace::SRgbLinear );
        QTRY_VERIFY ( w.loaded () && canvas->displayed () == normal );
        QTRY_COMPARE ( center ( *canvas ), mapped.pixelColor ( 0, 0 ) );
    }
#endif

    void settingsAndNativeLookup ()
    {
        const auto config = dir.filePath ( "test.ini" );
        Window     w ( config );
        w.show ();
        w.activateWindow ();
        QVERIFY ( QTest::qWaitForWindowExposed ( &w ) );
        QTRY_VERIFY ( w.isActiveWindow () );
        const auto profile = monitorProfilePath ( w.winId () );
        QFile      file ( profile );
        auto       icc = ( !profile.isEmpty () && file.open ( QIODevice::ReadOnly ) )
                           ? QColorSpace::fromIccProfile ( file.read ( 16 * 1024 * 1024 ) )
                           : QColorSpace{};
        qInfo () << "Windows screens" << qApp->screens ().size () << "profile returned" << !profile.isEmpty ()
                 << "ICC valid" << icc.isValid () << "sRGB" << ( icc == QColorSpace::SRgb );
        bool clicked = false;
        QTimer::singleShot (
            140,
            &w,
            [ & ]
            {
                auto dialog = qApp->activeModalWidget ();
                if ( !dialog )
                    return;
                auto tab    = dialog->findChild<QToolButton*> ( "settingsTab2" );
                auto follow = dialog->findChild<QCheckBox*> ( "followMonitor" );
                auto ok     = dialog->findChild<QPushButton*> ( "settingsApply" );
                if ( !tab || !follow || !ok || follow->isChecked () )
                {
                    dialog->close ();
                    return;
                }
                QTest::mouseClick ( tab, Qt::LeftButton );
                QTest::mouseClick ( follow, Qt::LeftButton );
                clicked          = follow->isChecked ();
                const auto shots = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
                if ( !shots.isEmpty () )
                {
                    QDir ().mkpath ( shots );
                    dialog->grab ().save ( QDir ( shots ).filePath ( "monitor.png" ) );
                }
                QTest::mouseClick ( ok, Qt::LeftButton );
            }
        );
        QTest::keyClick ( w.surface (), Qt::Key_F5 );
        QVERIFY ( clicked );
        w.close ();
        QSettings saved ( config, QSettings::IniFormat );
        QVERIFY ( saved.value ( "followMonitor" ).toBool () );
        QVERIFY ( saved.value ( "color" ).toBool () );
        Window reopened ( config );
        auto   monitor = reopened.findChild<MonitorProfile*> ();
        QVERIFY ( monitor );
        QSignalSpy changes ( monitor, &MonitorProfile::targetChanged );
        reopened.show ();
        QTRY_COMPARE ( changes.size (), 1 );
        const auto target = changes.first ().first ().value<QColorSpace> ();
        QVERIFY ( target == QColorSpace::SRgb || target == icc );
    }
};
} // namespace view
QTEST_MAIN ( view::MonitorTest )
#include "test_monitor.moc"
