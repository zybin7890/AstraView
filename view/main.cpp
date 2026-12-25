#include "window.h"
#include "design.h"
#ifdef ASTRA_HAS_SHELL
#include "astra_shell.h"
#endif
#include <QApplication>
#include <QImageReader>
#include <QIcon>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTimer>
#ifdef Q_OS_LINUX
#include <cstdio>
#endif

int main(int argc,char **argv) {
#ifdef Q_OS_LINUX
    if(argc==2 && qstrcmp(argv[1],"--version")==0) {
        std::puts("AstraView " ASTRA_VIEW_VERSION);
        return 0;
    }
#endif
    QApplication app(argc,argv);
    app.setOrganizationName("AstraSuite");
    app.setApplicationName("AstraView");
    app.setApplicationVersion(ASTRA_VIEW_VERSION);
    app.setApplicationDisplayName("AstraView");
#ifdef Q_OS_LINUX
    app.setDesktopFileName("astraview");
#endif
#ifdef ASTRA_HAS_SHELL
    if (argc==2 && app.arguments().at(1)=="--remove-shell")
        return AstraShell::removeIfOwned()?0:1;
#endif
    QApplication::setWindowIcon(QIcon(":/astra/app.png"));
    QImageReader::setAllocationLimit(512);
    view::styleApp();
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)+"/view.ini";
    const auto single=QSettings(config,QSettings::IniFormat).value("singleInstance",false).toBool();
    const auto address="AstraView-"+QString::number(qHash(config,0),16);
    QLocalServer server;
    if(single) {
        QLocalSocket existing;
        existing.connectToServer(address);
        if(existing.waitForConnected(350)) {
            QJsonArray files;
            for(const auto &f:app.arguments().mid(1))files.append(QFileInfo(f).absoluteFilePath());
            existing.write(QJsonDocument(files).toJson(QJsonDocument::Compact));
            existing.write("\n",1);
            existing.flush();
            if(existing.bytesToWrite()==0 || existing.waitForBytesWritten(1000))return 0;
        }
        server.setSocketOptions(QLocalServer::UserAccessOption);
#ifdef Q_OS_UNIX
        if(existing.error()==QLocalSocket::ConnectionRefusedError) QLocalServer::removeServer(address);
#endif
        server.listen(address);
    }
    view::Window window(config);
    QObject::connect(&server,&QLocalServer::newConnection,&window,[&]{
        while(auto peer=server.nextPendingConnection()) {
            peer->setReadBufferSize(1024*1024);
            auto receive=[peer,&window]{
                if(!peer->canReadLine()) return;
                const auto doc=QJsonDocument::fromJson(peer->readLine());
                peer->disconnectFromServer();
                if(!doc.isArray())return;
                QStringList paths;
                for(const auto &item:doc.array()) if(QDir::isAbsolutePath(item.toString()))paths.append(item.toString());
                if(window.isMinimized())window.showNormal();
                window.raise();window.activateWindow();
                if(!paths.isEmpty())window.open(paths);
            };
            QObject::connect(peer,&QLocalSocket::readyRead,&window,receive);
            QObject::connect(peer,&QLocalSocket::disconnected,peer,&QObject::deleteLater);
            QTimer::singleShot(3000,peer,&QObject::deleteLater);
            receive();
        }
    });
    window.show();
    if (argc > 1) window.open(app.arguments().mid(1));
    return app.exec();
}
