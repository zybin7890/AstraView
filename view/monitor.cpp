// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
// clang-format off
#include "monitor.h"
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QScreen>
#include <QWindow>
#include <windows.h>
// clang-format on

namespace view
{
QString monitorProfilePath ( WId id )
{
    if ( !id )
        return {};
    auto           monitor = MonitorFromWindow ( reinterpret_cast<HWND> ( id ), MONITOR_DEFAULTTONEAREST );
    MONITORINFOEXW info{};
    info.cbSize = sizeof ( info );
    if ( !GetMonitorInfoW ( monitor, &info ) )
        return {};
    auto dc = CreateDCW ( info.szDevice, info.szDevice, nullptr, nullptr );
    if ( !dc )
        return {};
    DWORD count = 0;
    GetICMProfileW ( dc, &count, nullptr );
    QString path;
    if ( count && count <= 32768 )
    {
        std::wstring buffer ( count, L'\0' );
        if ( GetICMProfileW ( dc, &count, buffer.data () ) )
            path = QString::fromWCharArray ( buffer.c_str () );
    }
    DeleteDC ( dc );
    return path;
}

MonitorProfile::MonitorProfile ( QWidget* window, std::function<QString ( WId )> lookup )
    : QObject ( window )
    , host ( window )
    , resolve ( std::move ( lookup ) )
{
    // Profile associations can change without a Qt screen change or a broadcast.
    poll.setInterval ( 4000 );
    connect ( &poll, &QTimer::timeout, this, &MonitorProfile::refresh );
    reload.setSingleShot ( true );
    reload.setInterval ( 120 );
    connect (
        &reload,
        &QTimer::timeout,
        this,
        [ this ]
        {
            profiles.clear ();
            refresh ();
        }
    );
    host->installEventFilter ( this );
}

void MonitorProfile::setEnabled ( bool on )
{
    enabled = on;
    if ( enabled && host->isVisible () )
        poll.start ();
    else
        poll.stop ();
    refresh ();
}

void MonitorProfile::configurationChanged ()
{
    if ( enabled )
        reload.start ();
}

bool MonitorProfile::eventFilter ( QObject* object, QEvent* event )
{
    if ( object == host )
    {
        if ( event->type () == QEvent::Show )
        {
            disconnect ( screen );
            if ( auto handle = host->windowHandle () )
                screen = connect ( handle, &QWindow::screenChanged, this, &MonitorProfile::refresh );
            setEnabled ( enabled );
        }
        else if ( event->type () == QEvent::Hide )
        {
            poll.stop ();
        }
        else if ( event->type () == QEvent::WindowActivate )
        {
            refresh ();
        }
    }
    return false;
}

void MonitorProfile::refresh ()
{
    QColorSpace target;
    if ( enabled )
    {
        if ( !host->isVisible () || host->isMinimized () || !host->windowHandle () )
            return;
        target = load ( resolve ( host->windowHandle ()->winId () ) );
    }
    if ( target == current )
        return;
    current = target;
    emit targetChanged ( current );
}

QColorSpace MonitorProfile::load ( const QString& path )
{
    if ( path.isEmpty () )
        return QColorSpace::SRgb;
    const QFileInfo info ( path );
    const auto      size = info.size ();
    if ( !info.isFile () || size < 128 || size > 16 * 1024 * 1024 )
        return QColorSpace::SRgb;
    const auto modified = info.lastModified ();
    if ( auto item = profiles.object ( path ); item && item->size == size && item->modified == modified )
        return item->color;
    QFile file ( path );
    if ( !file.open ( QIODevice::ReadOnly ) )
        return QColorSpace::SRgb;
    auto bytes = file.read ( size );
    if ( bytes.size () != size )
        return QColorSpace::SRgb;
    QColorSpace target = QColorSpace::SRgb;
    if ( bytes.mid ( 16, 4 ) == "RGB " && bytes.mid ( 36, 4 ) == "acsp" )
    {
        auto profile = QColorSpace::fromIccProfile ( bytes );
#if QT_VERSION >= QT_VERSION_CHECK( 6, 8, 0 )
        if ( profile.isValidTarget () && profile.colorModel () == QColorSpace::ColorModel::Rgb )
#else
        if ( profile.isValid () )
#endif
            target = profile;
    }
    profiles.insert ( path, new Profile{ modified, size, target }, ( size + 1023 ) / 1024 );
    return target;
}
} // namespace view
