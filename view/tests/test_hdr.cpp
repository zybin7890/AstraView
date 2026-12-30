// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "hdrdisplay.h"
#include "hdrfixtures.h"
#include "window.h"

#include <cmath>
#include <QApplication>
#include <QColorSpace>
#include <QDialog>
#include <QFile>
#include <QImageReader>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QtCore/qfloat16.h>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

namespace view::hdr
{
namespace
{
float component ( const QImage& image, int x, int channel = 0 )
{
    return float ( reinterpret_cast<const qfloat16*> ( image.constScanLine ( 0 ) )[ 4 * x + channel ] );
}
QRgba64 rgba ( const QImage& image, int x )
{
    return reinterpret_cast<const QRgba64*> ( image.constScanLine ( 0 ) )[ x ];
}
} // namespace
class Test final : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
    QString       file ( int i ) const
    {
        return dir.filePath ( QString ( "step-%1.avif" ).arg ( i ) );
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( dir.isValid () );
        qApp->setApplicationDisplayName ( "AstraView" );
        qApp->addLibraryPath ( QCoreApplication::applicationDirPath () + "/.." );
        styleApp ();
        for ( int index = 0; const auto& sample : fixtures )
        {
            QFile f ( file ( index++ ) );
            QVERIFY ( f.open ( QIODevice::WriteOnly ) );
            const auto bytes = QByteArray::fromBase64 ( sample.base64 );
            QCOMPARE ( f.write ( bytes ), bytes.size () );
        }
    }
    void neutralSteps_data ()
    {
        QTest::addColumn<int> ( "index" );
        QTest::newRow ( "PQ 10" ) << 0;
        QTest::newRow ( "PQ 12" ) << 1;
        QTest::newRow ( "HLG 10" ) << 2;
        QTest::newRow ( "HLG 12" ) << 3;
    }
    void neutralSteps ()
    {
        QFETCH ( int, index );
        const auto& sample = fixtures[ index ];
        Entry       entry;
        entry.path = file ( index );
        auto photo = readPhoto ( entry );
        QVERIFY2 ( !photo.image.isNull (), qPrintable ( photo.error ) );
        const auto& raw = photo.hdrSource;
        QVERIFY ( supported ( raw ) );
        QCOMPARE ( raw.format (), QImage::Format_RGBA64 );
        QCOMPARE ( raw.text ( "AvifSourceDepth" ).toInt (), sample.bits );
        QCOMPARE ( raw.colorSpace ().primaries (), QColorSpace::Primaries::Bt2020 );
        QCOMPARE (
            raw.colorSpace ().transferFunction (),
            sample.pq ? QColorSpace::TransferFunction::St2084 : QColorSpace::TransferFunction::Hlg
        );
        QCOMPARE ( photo.image.format (), QImage::Format_RGBA64 );
        QCOMPARE ( photo.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QCOMPARE ( raw.size (), QSize ( 16, 2 ) );
        const auto frame = convert ( raw, {}, Output::ScRgb );
        QCOMPARE ( frame.format (), QImage::Format_RGBA16FPx4 );
        QCOMPARE ( frame.colorSpace (), QColorSpace ( QColorSpace::SRgbLinear ) );
        for ( int i = 0; i < 16; ++i )
        {
            const auto code  = qRound ( double ( sample.codes[ i ] ) * 65535. / ( ( 1 << sample.bits ) - 1 ) );
            auto       pixel = rgba ( raw, i );
            QVERIFY ( std::abs ( int ( pixel.red () ) - code ) <= 1 );
            QCOMPARE ( pixel.red (), pixel.green () );
            QCOMPARE ( pixel.red (), pixel.blue () );
            if ( i )
                QVERIFY ( rgba ( photo.image, i ).red () > rgba ( photo.image, i - 1 ).red () );
        }
        QCOMPARE ( component ( frame, 0 ), 0.f );
        if ( sample.pq )
        {
            QVERIFY ( std::abs ( component ( frame, 8 ) - 1.f ) < .01f );
            QVERIFY ( std::abs ( component ( frame, 9 ) * 80.f - 100.f ) < .5f );
            QVERIFY ( std::abs ( component ( frame, 13 ) * 80.f - 1000.f ) < 5.f );
            QCOMPARE ( component ( frame, 15 ), 125.f );
        }
        else
        {
            QVERIFY ( std::abs ( component ( frame, 8 ) * 80.f - 50.7f ) < .3f );
            QVERIFY ( std::abs ( component ( frame, 11 ) * 80.f - 203.f ) < 1.f );
            QCOMPARE ( component ( frame, 15 ), 12.5f );
        }
        const auto thumb = readPhoto ( entry, false, 8 );
        QCOMPARE ( thumb.image.width (), 8 );
        QCOMPARE ( thumb.image.colorSpace (), QColorSpace ( QColorSpace::SRgb ) );
        QVERIFY ( thumb.hdrSource.isNull () );
        auto brighter = convert ( raw, { 203, 10 } );
        auto darker   = convert ( raw, { 300, 0 } );
        QVERIFY ( rgba ( brighter, 9 ).red () > rgba ( photo.image, 9 ).red () );
        QVERIFY ( rgba ( darker, 9 ).red () < rgba ( photo.image, 9 ).red () );
        const auto path  = dir.filePath ( QString ( "sdr-%1.png" ).arg ( index ) );
        auto       error = saveImage ( brighter, path, "png", 100 );
        QVERIFY2 ( error.isEmpty (), qPrintable ( error ) );
        const QImage saved ( path );
        QCOMPARE ( saved.depth (), 64 );
        for ( int i = 0; i < 16; ++i )
            QCOMPARE ( rgba ( saved, i ).red (), rgba ( brighter, i ).red () );
        auto stop = std::atomic_bool ( true );
        QVERIFY ( convert ( raw, {}, Output::ScRgb, &stop ).isNull () );
        QVERIFY ( convert ( photo.image ).isNull () );
    }
    void primariesAndAlpha ()
    {
        using P = QColorSpace::Primaries;
        QImage raw ( 2, 1, QImage::Format_RGBA64 );
        auto   values = reinterpret_cast<QRgba64*> ( raw.bits () );
        values[ 0 ]   = QRgba64::fromRgba64 ( 65535, 0, 0, 65535 );
        values[ 1 ]   = QRgba64::fromRgba64 ( 65535, 0, 0, 32768 );
        for ( auto primaries : { P::Bt2020, P::DciP3D65, P::SRgb } )
        {
            raw.setColorSpace ( QColorSpace ( primaries, QColorSpace::TransferFunction::St2084 ) );
            auto  frame = convert ( raw, {}, Output::ScRgb );
            float red   = primaries == P::Bt2020 ? 1.66049f : primaries == P::DciP3D65 ? 1.22494f : 1.f;
            QVERIFY ( std::abs ( component ( frame, 0 ) / 125.f - red ) < .001f );
            if ( primaries != P::SRgb )
                QVERIFY ( component ( frame, 0, 1 ) < 0 && component ( frame, 0, 2 ) < 0 );
            QCOMPARE ( component ( frame, 1, 3 ), 1.f );
            QVERIFY ( std::abs ( component ( frame, 0 ) * .5f - component ( frame, 1 ) ) < .1f );
            auto mapped = convert ( raw );
            QCOMPARE ( rgba ( mapped, 1 ).alpha (), quint16 ( 32768 ) );
            QCOMPARE ( rgba ( mapped, 0 ).red (), rgba ( mapped, 1 ).red () );
        }
    }
    void nativeBuffer ()
    {
        if ( qApp->platformName () != "windows" )
            QSKIP ( "A native Windows surface is required." );
        QWidget host;
        auto    surface = new QWindow;
        surface->setSurfaceType ( QSurface::Direct3DSurface );
        auto container = QWidget::createWindowContainer ( surface, &host );
        container->setGeometry ( 10, 10, 240, 160 );
        host.winId ();
        container->winId ();
        auto display = displayFor ( surface->winId () );
        qInfo () << "DXGI display detected" << display.known << "Windows HDR active" << display.active
                 << "bits per color" << display.bits << "peak" << display.peak;
        QImage frame ( 240, 160, QImage::Format_RGBA16FPx4 );
        for ( int y = 0; y < frame.height (); ++y )
        {
            auto row = reinterpret_cast<qfloat16*> ( frame.scanLine ( y ) );
            for ( int x = 0; x < frame.width (); ++x )
            {
                row[ x * 4 ]     = qfloat16 ( x * .5f );
                row[ x * 4 + 1 ] = qfloat16 ( y * .125f );
                row[ x * 4 + 2 ] = qfloat16 ( -.25f );
                row[ x * 4 + 3 ] = qfloat16 ( 1.f );
            }
        }
        Presenter displayPath;
        QString   error;
        QImage    copy;
        QVERIFY2 ( displayPath.present ( surface->winId (), frame, error, &copy ), qPrintable ( error ) );
        QCOMPARE ( copy.format (), frame.format () );
        QCOMPARE ( copy.size (), frame.size () );
        for ( int y = 0; y < frame.height (); ++y )
            QCOMPARE (
                QByteArrayView ( reinterpret_cast<const char*> ( copy.constScanLine ( y ) ), copy.bytesPerLine () ),
                QByteArrayView ( reinterpret_cast<const char*> ( frame.constScanLine ( y ) ), frame.bytesPerLine () )
            );
        qInfo () << "D3D11 FP16 readback equals source; test range" << component ( copy, 0, 2 )
                 << component ( copy, 239 );
        QVERIFY2 ( displayPath.present ( surface->winId (), frame, error ), qPrintable ( error ) );
        QVERIFY ( !displayPath.present ( surface->winId (), QImage ( 40, 40, QImage::Format_ARGB32 ), error ) );
    }
    void editor ()
    {
        Window window ( dir.filePath ( "view.ini" ) );
        window.show ();
        window.activateWindow ();
        auto sample = qEnvironmentVariable ( "ASTRA_VIEW_HDR_FIXTURE" );
        if ( !sample.isEmpty () )
        {
            QVERIFY ( QFile::copy ( sample, dir.filePath ( "photo.avif" ) ) );
            sample = dir.filePath ( "photo.avif" );
        }
        window.open ( { sample.isEmpty () ? file ( 0 ) : sample } );
        QTRY_VERIFY ( window.loaded () );
        auto       canvas  = window.surface ();
        const auto initial = canvas->displayed ();
        QCOMPARE ( initial.format (), QImage::Format_RGBA64 );
        for ( int pass = 0; pass < 3; ++pass )
        {
            window.activateWindow ();
            canvas->setFocus ();
            QTRY_VERIFY ( window.isActiveWindow () );
            bool   controls = false, done = false;
            QTimer driver, timeout;
            timeout.setSingleShot ( true );
            connect (
                &timeout,
                &QTimer::timeout,
                &driver,
                [ & ]
                {
                    done = false;
                    if ( auto dlg = qApp->activeModalWidget () )
                        dlg->close ();
                }
            );
            connect (
                &driver,
                &QTimer::timeout,
                &driver,
                [ & ]
                {
                    auto dlg = qApp->activeModalWidget ();
                    if ( !dlg || done )
                        return;
                    auto native   = dlg->findChild<QCheckBox*> ( "hdrNative" );
                    auto exposure = dlg->findChild<QSlider*> ( "hdrExposure" );
                    auto white    = dlg->findChild<QSlider*> ( "hdrWhite" );
                    auto apply    = dlg->findChild<QPushButton*> ( "hdrApply" );
                    auto reset    = dlg->findChild<QPushButton*> ( "hdrReset" );
                    if ( !( native && exposure && white && apply && reset ) )
                    {
                        dlg->close ();
                        return;
                    }
                    if ( native->isChecked () )
                        QTest::mouseClick ( native, Qt::LeftButton );
                    controls = native->isEnabled () == displayFor ( dlg->winId () ).active && white->isEnabled ();
                    controls &= exposure->value () == ( pass ? 7 : 0 ) && white->value () == ( pass ? 215 : 203 );
                    if ( !pass )
                    {
                        auto path = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
                        if ( !path.isEmpty () )
                        {
                            QDir ().mkpath ( path );
                            controls &= dlg->grab ().save ( QDir ( path ).filePath ( "hdr-dialog.png" ) );
                        }
                        exposure->setValue ( 7 );
                        white->setValue ( 215 );
                    }
                    else
                    {
                        QTest::mouseClick ( reset, Qt::LeftButton );
                        controls &= exposure->value () == 0 && white->value () == 203;
                    }
                    done = true;
                    if ( pass == 1 )
                        QTest::keyClick ( dlg, Qt::Key_Escape );
                    else
                        QTest::mouseClick ( apply, Qt::LeftButton );
                }
            );
            driver.start ( 200 );
            timeout.start ( 12000 );
            QTest::keyClick ( canvas, Qt::Key_H, Qt::AltModifier );
            timeout.stop ();
            driver.stop ();
            QVERIFY ( done );
            QVERIFY ( controls );
            QCOMPARE ( canvas->displayed ().size (), initial.size () );
            if ( pass < 2 )
                QVERIFY ( canvas->displayed () != initial );
            else
                QCOMPARE ( canvas->displayed (), initial );
        }
        window.close ();
    }
};
} // namespace view::hdr
QTEST_MAIN ( view::hdr::Test )
#include "test_hdr.moc"
