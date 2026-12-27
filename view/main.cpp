#include "../updates.h"
#include "design.h"
#include "window.h"
#ifdef ASTRA_HAS_SHELL
#include "astra_shell.h"
#endif
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>
#ifdef Q_OS_LINUX
#include <cstdio>
#endif
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <shellapi.h>
// clang-format on
#ifdef __MINGW32__
// A character outside the ANSI code page can become '?' before main.
// Avoid a wildcard search of that directory in the MinGW startup code.
extern "C"
{
    int _dowildcard = 0;
}
#endif
#endif

int main ( int argc, char** argv )
{
#ifdef Q_OS_LINUX
    if ( argc == 2 && qstrcmp ( argv[ 1 ], "--version" ) == 0 )
    {
        std::puts ( "AstraView " ASTRA_VIEW_VERSION );
        return 0;
    }
#endif
#ifdef Q_OS_WIN
    Q_UNUSED ( argv )
    // The wide command line is authoritative for both filenames and count.
    auto wide = CommandLineToArgvW ( GetCommandLineW (), &argc );
    if ( !wide )
        return 2;
    QStringList original;
    for ( int i = 0; i < argc; ++i )
        original.append ( QString::fromWCharArray ( wide[ i ] ) );
    LocalFree ( wide );
    const int         split = int ( original.indexOf ( "--", 1 ) );
    int               count = split < 0 ? argc : split;
    QList<QByteArray> words;
    QList<char*>      qtArgs;
    words.reserve ( count );
    qtArgs.reserve ( count + 1 );
    for ( int i = 0; i < count; ++i )
    {
        words.append ( original.at ( i ).toLocal8Bit () );
        qtArgs.append ( words.last ().data () );
    }
    qtArgs.append ( nullptr );
    QApplication app ( count, qtArgs.data () );
    // Qt removes its own switches by compacting argv. Match surviving
    // pointers by position, even if two ANSI filenames map to identical '?'s.
    QStringList files;
    for ( int i = 1, j = 1; i < count; ++i )
    {
        while ( j < words.size () && words.at ( j ).constData () != qtArgs.at ( i ) )
            ++j;
        if ( j == words.size () )
            return 2;
        files.append ( original.at ( j++ ) );
    }
    if ( split >= 0 )
        files.append ( original.mid ( split + 1 ) );
#else
    QApplication app ( argc, argv );
    const auto   files = app.arguments ().mid ( 1 );
#endif
    app.setOrganizationName ( "AstraSuite" );
    app.setApplicationName ( "AstraView" );
    app.setApplicationVersion ( ASTRA_VIEW_VERSION );
    app.setApplicationDisplayName ( "AstraView" );
#ifdef Q_OS_LINUX
    app.setDesktopFileName ( "astraview" );
#endif
#ifdef ASTRA_HAS_SHELL
    if ( split < 0 && files == QStringList{ "--remove-shell" } )
        return AstraShell::removeIfOwned () ? 0 : 1;
#endif
    QApplication::setWindowIcon ( QIcon ( ":/astra/app.png" ) );
    QImageReader::setAllocationLimit ( 512 );
    view::styleApp ();
    const auto& storage = view::appStorage ();
    const auto  single = QSettings ( storage.config, QSettings::IniFormat ).value ( "singleInstance", false ).toBool ();
    const auto& address = storage.instance;
    QLocalServer server;
    if ( single )
    {
        QLocalSocket existing;
        existing.connectToServer ( address );
        if ( existing.waitForConnected ( 350 ) )
        {
            QJsonArray paths;
            for ( const auto& f : files )
                paths.append ( QFileInfo ( f ).absoluteFilePath () );
            existing.write ( QJsonDocument ( paths ).toJson ( QJsonDocument::Compact ) );
            existing.write ( "\n", 1 );
            existing.flush ();
            if ( existing.bytesToWrite () == 0 || existing.waitForBytesWritten ( 1000 ) )
                return 0;
        }
        server.setSocketOptions ( QLocalServer::UserAccessOption );
#ifdef Q_OS_UNIX
        if ( existing.error () == QLocalSocket::ConnectionRefusedError )
            QLocalServer::removeServer ( address );
#endif
        server.listen ( address );
    }
    const bool   writable = storage.prepare ();
    view::Window window ( storage.config );
    QObject::connect (
        &server,
        &QLocalServer::newConnection,
        &window,
        [ & ]
        {
            while ( auto peer = server.nextPendingConnection () )
            {
                peer->setReadBufferSize ( 1024 * 1024 );
                auto receive = [ peer, &window ]
                {
                    if ( !peer->canReadLine () )
                        return;
                    const auto doc = QJsonDocument::fromJson ( peer->readLine () );
                    peer->disconnectFromServer ();
                    if ( !doc.isArray () )
                        return;
                    QStringList paths;
                    for ( const auto& item : doc.array () )
                        if ( QDir::isAbsolutePath ( item.toString () ) )
                            paths.append ( item.toString () );
                    if ( window.isMinimized () )
                        window.showNormal ();
                    window.raise ();
                    window.activateWindow ();
                    if ( !paths.isEmpty () )
                        window.open ( paths );
                };
                QObject::connect ( peer, &QLocalSocket::readyRead, &window, receive );
                QObject::connect ( peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater );
                QTimer::singleShot ( 3000, peer, &QObject::deleteLater );
                receive ();
            }
        }
    );
    window.show ();
    if ( writable )
        AstraUpdates::onLaunch ( &window, storage.config );
    else
        window.surface ()->notify ( "便携版 Data 无法写入，设置和历史可能无法保存", 8000 );
    if ( !files.isEmpty () )
        window.open ( files );
    return app.exec ();
}
