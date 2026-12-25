#include "window.h"
#include "converter.h"
#include "design.h"
#include "filmstrip.h"
#include "panels.h"
#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QColorSpace>
#include <QDataStream>
#include <QDialog>
#include <QFile>
#include <QImageReader>
#include <QInputDialog>
#include <QRandomGenerator>
#include <QRadioButton>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMovie>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QtEndian>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace view {
namespace {
QString nativeTitle(QWidget *widget) {
#ifdef Q_OS_WIN
    if(qApp->platformName()=="windows") {
        wchar_t title[512]{};
        const auto n=GetWindowTextW(reinterpret_cast<HWND>(widget->winId()),title,512);
        if(n>0)return QString::fromWCharArray(title,n);
    }
#endif
    return widget->windowTitle();
}
void fixture(const QString &path,QColor c,QSize size={360,540}) {
    QImage img(size,QImage::Format_RGB32);
    img.fill(c);
    QPainter p(&img);
    p.fillRect(0,0,qMax(1,size.width()/3),qMax(1,size.height()/3),QColor(23,71,111));
    p.end();
    QVERIFY2(img.save(path),qPrintable(path));
}
void snapshot(QWidget *widget,const QString &file) {
    auto directory=qEnvironmentVariable("ASTRA_VIEW_SHOTS");
    if(directory.isEmpty() || !widget) return;
    QDir().mkpath(directory);
    auto screen=widget->grab().toImage();
    if(screen.devicePixelRatio()>1.)screen=screen.scaled(widget->size(),Qt::KeepAspectRatio,Qt::SmoothTransformation);
    QVERIFY(screen.save(QDir(directory).filePath(file+".png")));
}
QByteArray gifData() {
    return QByteArray::fromHex("47494638396102000200800000ff00000000ff"
        "21ff0b4e45545343415045322e300301000000"
        "21f904000c0000002c0000000002000200000202845100"
        "21f904000c0000002c00000000020002000002028c53003b");
}
Entry fromPath(const QString &path) {
    QFileInfo f(path);
    return {f.absoluteFilePath(),{},f.size(),f.lastModified(),{}};
}
}
class WorkflowTest final : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    QString gallery, first, second, last, archive;
private slots:
    void initTestCase() {
        QVERIFY(dir.isValid());
        qApp->setApplicationDisplayName("AstraView");
#ifdef ASTRA_VIEW_HDR
        qApp->addLibraryPath(QCoreApplication::applicationDirPath()+"/..");
#endif
        styleApp();
        QImageReader::setAllocationLimit(512);
        auto logo=qEnvironmentVariable("ASTRA_VIEW_ICON");
        if(!logo.isEmpty())qApp->setWindowIcon(QIcon(logo));
        gallery=dir.filePath("图册");
        QVERIFY(QDir().mkpath(gallery));
        first=gallery+"/画面 1.png";second=gallery+"/画面 2.png";last=gallery+"/画面 10.png";
        fixture(last,QColor("#26af8f"));fixture(first,QColor("#cf7926"));fixture(second,QColor("#5b55c9"));
        archive=dir.filePath("封面 [夜].cbz");
    }
    void collectionAndColor() {
        auto c=scan({second});sortEntries(c.entries,Sort::Name,false);
        QCOMPARE(c.entries.size(),3);
        QCOMPARE(c.entries.first().path,first);QCOMPARE(c.entries[1].path,second);QCOMPARE(c.entries.last().path,last);
        QCOMPARE(c.currentIndex(),1);
        sortEntries(c.entries,Sort::Name,true);
        QCOMPARE(c.entries.first().path,last);QCOMPARE(c.currentIndex(),1);
        auto p=readPhoto(c.entries[1]);QVERIFY2(!p.image.isNull(),qPrintable(p.error));
        QCOMPARE(p.image.size(),QSize(360,540));
        auto thumb=readPhoto(c.entries[1],true,80);QCOMPARE(thumb.image.height(),80);
        auto h=histogram(p.image);
        QCOMPARE(h.bins[0][23],uint32_t(120*180));
        QCOMPARE(h.bins[2][201],uint32_t(360*540-120*180));
        auto token=std::make_shared<std::atomic_bool>(true);
        QVERIFY(scan({gallery},false,token).cancelled);
        QVERIFY(readPhoto(c.entries[1],true,0,token).image.isNull());
        auto file=dir.filePath("损坏的.png");
        QFile f(file);QVERIFY(f.open(QIODevice::WriteOnly));f.write("bad image");f.close();
        QVERIFY(!readPhoto(fromPath(file)).error.isEmpty());
        QVERIFY(scan({dir.filePath("missing")}).entries.isEmpty());
    }
    void exifReader() {
        auto tiff=QByteArray::fromHex("49492a000800000001000f010200060000001a00000000000000");
        tiff.append("Astra",6);
        auto result=readExif(tiff);
        QCOMPARE(result.size(),1);QCOMPARE(result[0].second,QStringLiteral("Astra"));
        auto jpeg=QByteArray::fromHex("ffd8ffe10028");jpeg.append("Exif\0\0",6);jpeg+=tiff;
        QCOMPARE(readExif(jpeg),result);
        for(auto fmt:{"PNG","JPEG"}) {
            QBuffer data;QVERIFY(data.open(QIODevice::WriteOnly));
            QVERIFY(QImage(first).save(&data,fmt));
            auto payload=mergeExif(data.data(),tiff,QSize(360,540));
            QCOMPARE(readExif(payload),result);
            QCOMPARE(QImage::fromData(payload).size(),QSize(360,540));
            QCOMPARE(exifPayload(payload),tiff);
        }
        for(int n=0;n<tiff.size();++n) QVERIFY(readExif(tiff.left(n)).isEmpty());
        tiff[18]=char(255);tiff[19]=char(255);
        QVERIFY(readExif(tiff).isEmpty());
    }
    void effectsAndResize() {
        auto img=QImage(second);auto before=img;
        Effects e;e.turns=1;
        auto rot=view::apply(img,e);
        QCOMPARE(rot.size(),QSize(540,360));QCOMPARE(rot.pixelColor(539,0),img.pixelColor(0,0));
        e.mirror=true;e.tone.negative=1;
        auto inverted=view::apply(img,e);
        QCOMPARE(inverted.pixelColor(0,0),QColor(232,184,144));
        QCOMPARE(img,before);
        e={};e.tone.grayscale=1;
        auto gray=view::apply(img,e).pixelColor(100,100);
        QCOMPARE(gray.red(),gray.green());QCOMPARE(gray.green(),gray.blue());
        QImage alpha(2,1,QImage::Format_RGBA8888);alpha.fill(QColor(21,32,87,71));
        e={};e.tone.channel=4;
        QCOMPARE(view::apply(alpha,e).pixelColor(0,0),QColor(71,71,71,255));
        Conversion o;o.size=QSize(100,100);o.resize=Resize::Inside;
        QCOMPARE(resizeTo(img,o).size(),QSize(67,100));
        o.resize=Resize::Pad;auto padded=resizeTo(img,o);QCOMPARE(padded.size(),QSize(100,100));QCOMPARE(padded.pixelColor(0,0),QColor(Qt::white));
        o.resize=Resize::Fill;QCOMPARE(resizeTo(img,o).size(),QSize(100,100));
        o.resize=Resize::Stretch;QCOMPARE(resizeTo(img,o).size(),QSize(100,100));
        o.resize=Resize::Width;QCOMPARE(resizeTo(img,o).size(),QSize(100,150));
        o.size=QSize(65535,65535);o.enlarge=true;QVERIFY(resizeTo(img,o).isNull());
    }
    void safeBatch() {
        Conversion options;
        options.destination=dir.filePath("导出");
        QVERIFY(QDir().mkpath(options.destination));
        options.format="jpg";options.prefix="../file\\";
        options.resize=Resize::Width;options.size=QSize(80,100);options.rotate=1;
        auto a=convertOne(fromPath(second),options);QVERIFY2(a.error.isEmpty(),qPrintable(a.error));
        auto preview=previewOne(fromPath(second),options);
        QCOMPARE(preview.bytes,QFileInfo(a.path).size());
        QCOMPARE(preview.image.size(),QSize(80,53));
        QCOMPARE(preview.filename,QFileInfo(a.path).fileName());
        auto b=convertOne(fromPath(second),options);QVERIFY2(b.error.isEmpty(),qPrintable(b.error));
        QVERIFY(a.path!=b.path);
        QCOMPARE(QFileInfo(a.path).absolutePath(),options.destination);
        QCOMPARE(QFileInfo(b.path).absolutePath(),options.destination);
        auto img=QImage(a.path);QCOMPARE(img.size(),QSize(80,53));
        QVERIFY(img.pixelColor(0,0).blue()>160);
        QCOMPARE(QImage(second).size(),QSize(360,540));
        auto token=std::make_shared<std::atomic_bool>(true);
        QVERIFY(convertOne(fromPath(second),options,token).path.isEmpty());
        QCOMPARE(QDir(options.destination).entryList(QDir::Files).size(),2);
        options.format="../png";QVERIFY(convertOne(fromPath(second),options).path.isEmpty());
    }
    void interpolation() {
        QImage flat(260,179,QImage::Format_RGBA8888);
        flat.fill(QColor(110,185,239,255));
        for(int method=0;method<3;++method) {
            auto scaled=resamplePhoto(flat,QSize(59,57),method,20);
            QVERIFY(!scaled.isNull());QCOMPARE(scaled.size(),QSize(59,57));
            auto center=scaled.pixelColor(28,28);
            QVERIFY(qAbs(center.red()-110)<=2 && qAbs(center.blue()-239)<=2);
            auto large=resamplePhoto(flat,QSize(589,303),method,0);
            QCOMPARE(large.size(),QSize(589,303));
            QVERIFY(qAbs(large.pixelColor(0,0).green()-185)<=2);
        }
        flat.setPixelColor(3,3,QColor(145,183,200,255));
        auto weak=resamplePhoto(flat,flat.size(),1,15);
        auto strong=resamplePhoto(flat,flat.size(),1,60);
        QVERIFY(weak.pixelColor(3,3).red()>flat.pixelColor(3,3).red());
        QVERIFY(weak.pixelColor(3,3).red()<strong.pixelColor(3,3).red());
    }
    void archiveRoundtrip() {
        if(codecPath().isEmpty())QSKIP("7-Zip not installed");
        QProcess p;p.setWorkingDirectory(gallery);
        p.start(codecPath(),{"a","-tzip",archive,"*.png"});QVERIFY(p.waitForFinished(10000));QCOMPARE(p.exitCode(),0);
        auto c=scan({archive});QCOMPARE(c.entries.size(),3);
        sortEntries(c.entries,Sort::Name,false);
        QCOMPARE(c.entries[0].member,QString("画面 1.png"));
        auto page=readPhoto(c.entries[1]);
        QVERIFY2(!page.image.isNull(),qPrintable(page.error));QCOMPARE(page.image,QImage(second));
        c.entries[0].bytes+=1;
        QVERIFY(readPhoto(c.entries[0]).image.isNull());
        QString cfg=dir.filePath("archive.ini");
        {
            Window w(cfg);w.show();w.open({archive});
            QTRY_VERIFY(w.loaded());w.navigate(2);QTRY_VERIFY(w.loaded());QCOMPARE(w.pageIndex(),2);w.close();
        }
        Window again(cfg);again.show();again.open({archive});
        QTRY_VERIFY(again.loaded());QCOMPARE(again.pageIndex(),2);
        again.close();
    }
    void encryptedArchives() {
        if(codecPath().isEmpty())QSKIP("7-Zip not installed");
        for(const auto &fmt:{QString("zip"),QString("7z")}) {
            const auto target=dir.filePath("密码."+fmt);
            auto password=QString::number(QRandomGenerator::system()->generate64(),16);
            // 7-Zip's AES ZIP writer restricts new passwords to ASCII.
            if(fmt=="7z")password+="密";
            QProcess writer;
            writer.setWorkingDirectory(gallery);
            writer.start(codecPath(),{"a","-t"+fmt,"-sccUTF-8","-bd","-p",fmt=="7z"?"-mhe=on":"-mem=AES256",target,QFileInfo(first).fileName()});
            QVERIFY(writer.waitForStarted(5000));
            writer.write((password+"\n").toUtf8().repeated(2));writer.closeWriteChannel();
            QVERIFY(writer.waitForFinished(10000));QCOMPARE(writer.exitCode(),0);
            auto locked=scan({target});QCOMPARE(locked.lockedArchive,target);QVERIFY(locked.entries.isEmpty());
            auto skipped=scan({target},false,{},{{target,Secret{}}});
            QVERIFY(skipped.lockedArchive.isEmpty());QVERIFY(skipped.entries.isEmpty());
            auto answer=std::make_shared<ArchivePassword>(password);
            auto unlocked=scan({target},false,{},{{target,answer}});
            QVERIFY2(unlocked.lockedArchive.isEmpty(),qPrintable(unlocked.error));QCOMPARE(unlocked.entries.size(),1);
            auto photo=readPhoto(unlocked.entries[0]);
            QVERIFY2(!photo.image.isNull(),qPrintable(photo.error));
            QCOMPARE(photo.image,QImage(first));
            auto config=dir.filePath("encrypted-"+fmt+".ini");
            Window w(config);w.show();
            QTimer reply;
            connect(&reply,&QTimer::timeout,&w,[&] {
                auto dialog=qobject_cast<QInputDialog *>(qApp->activeModalWidget());
                if(!dialog || dialog->objectName()!="archivePassword")return;
                dialog->setTextValue(password);dialog->accept();reply.stop();
            });
            reply.start(60);w.open({target});QTRY_VERIFY_WITH_TIMEOUT(w.loaded(),6000);
            QCOMPARE(w.surface()->displayed(),QImage(first));
            w.addBookmark(false);
            QCOMPARE(w.favorites.size(),1);
            QVERIFY(!w.favorites.first().contains(QFileInfo(first).fileName()));
            w.close();
            QFile settings(config);QVERIFY(settings.open(QIODevice::ReadOnly));
            auto bytes=settings.readAll();
            QVERIFY(!bytes.contains(password.toUtf8()));
            QVERIFY(!bytes.contains(QFileInfo(first).fileName().toUtf8()));
        }
    }
    void liveControls() {
        Window w(dir.filePath("controls.ini"));w.resize(840,640);w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.open({first});QTRY_VERIFY(w.loaded());QCOMPARE(w.pageIndex(),0);
        auto c=w.surface();
        w.activateWindow();c->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QTest::keyClick(c,Qt::Key_Right);QTRY_VERIFY(w.loaded() && w.pageIndex()==1);
        QCOMPARE(w.fileLabel(),QFileInfo(second).fileName());
        QTest::keyClick(c,Qt::Key_End);QTRY_VERIFY(w.loaded() && w.pageIndex()==2);
        QTest::keyClick(c,Qt::Key_Home);QTRY_VERIFY(w.loaded() && w.pageIndex()==0);
        QTest::keyClick(c,Qt::Key_0);QTRY_VERIFY(qAbs(c->zoom()-1.)<.002);
        QTest::keyClick(c,Qt::Key_8);QTRY_COMPARE(c->mode(),Mode::Width);
        auto ratio=c->zoom();
        QTest::keyClick(c,Qt::Key_Equal);QTRY_VERIFY(c->zoom()>ratio*1.19);
        auto previous=c->position();
        QTest::mousePress(c,Qt::LeftButton,Qt::NoModifier,QPoint(370,330));
        QTest::mouseMove(c,QPoint(320,270));
        QTest::mouseRelease(c,Qt::LeftButton,Qt::NoModifier,QPoint(320,270));
        QVERIFY(c->position()!=previous);
        QTest::keyClick(c,Qt::Key_9);
        QTest::keyClick(c,Qt::Key_Right,Qt::AltModifier);QTRY_COMPARE(c->displayed().size(),QSize(540,360));
        QTest::keyClick(c,Qt::Key_Up,Qt::AltModifier);QTRY_COMPARE(c->displayed().size(),QSize(360,540));
        QTest::keyClick(c,Qt::Key_I,Qt::ControlModifier);
        QTRY_COMPARE(c->displayed().pixelColor(0,0),QColor(232,184,144));
        QTest::keyClick(c,Qt::Key_R,Qt::ControlModifier);QTRY_COMPARE(c->displayed().pixelColor(0,0),QColor(23,71,111));
        QTest::keyClick(c,Qt::Key_Tab);QTRY_VERIFY(w.exif->isVisible());
        QTest::keyClick(c,Qt::Key_Tab);QTRY_VERIFY(!w.exif->isVisible());
        QTest::keyClick(c,Qt::Key_C);QVERIFY(c->cropping());
        auto pos=c->rect().center();
        QTest::mousePress(c,Qt::LeftButton,Qt::NoModifier,pos-QPoint(10,10));
        QTest::mouseMove(c,pos+QPoint(40,50));
        QTest::mouseRelease(c,Qt::LeftButton,Qt::NoModifier,pos+QPoint(40,50));
        QVERIFY(!c->selection().isEmpty());
        QTest::keyClick(c,Qt::Key_Escape);QVERIFY(!c->cropping());
        QTest::keyClick(c,Qt::Key_T);QTRY_VERIFY(w.strip->isVisible());
        w.popBar(false,true);
        QVERIFY(!w.strip->geometry().intersects(w.bottom->geometry()));
        QTest::qWait(150);snapshot(&w,"10-strip");
        QTest::keyClick(c,Qt::Key_7);QTRY_VERIFY(w.loaded());QCOMPARE(w.shownCount,1);
        QTest::keyClick(c,Qt::Key_Right);QTRY_VERIFY(w.loaded()&&w.pageIndex()==1);
        QCOMPARE(w.shownCount,2);
        QTest::keyClick(c,Qt::Key_6);QTRY_VERIFY(w.loaded());QCOMPARE(c->mode(),Mode::PairRtl);
        QTest::keyClick(c,Qt::Key_5);QTRY_VERIFY(w.loaded());QCOMPARE(c->mode(),Mode::Scroll);
        QTest::keyClick(c,Qt::Key_Home);QTRY_VERIFY(w.loaded()&&w.pageIndex()==0);
        for(int i=0;i<6 && w.pageIndex()==0;++i)QTest::keyClick(c,Qt::Key_PageDown);
        QTRY_VERIFY(w.loaded()&&w.pageIndex()>0);
        QTest::mouseClick(c,Qt::MiddleButton);
        QTRY_VERIFY(w.loaded() && w.prefs.mode==Mode::Actual && c->mode()==Mode::Actual);
        QTest::mouseClick(c,Qt::MiddleButton);
        QTRY_VERIFY(w.loaded() && w.prefs.mode==Mode::Fit && c->mode()==Mode::Fit);
        QTest::keyClick(c,Qt::Key_9);QTRY_VERIFY(w.loaded());
        QTest::keyClick(c,Qt::Key_F11);QTRY_VERIFY(w.isFullScreen());
        w.activateWindow();c->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QTest::keyClick(c,Qt::Key_Escape);QTRY_VERIFY(!w.isFullScreen());
        w.navigate(0); QTRY_VERIFY(w.loaded());
        w.activateWindow();c->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QTest::keyClick(c,Qt::Key_1,Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(w.pageIndex()!=0,3200);
        QTest::keyClick(c,Qt::Key_0,Qt::ControlModifier);QVERIFY(!w.slideTimer.isActive());
        w.close();
    }
    void layeredDocuments() {
        for(int compression=0;compression<4;++compression) {
            const bool large=compression&1;
            const int depth=compression==3?16:8;
            const auto path=dir.filePath(QString("合成图-%1.%2").arg(compression).arg(large?"psb":"psd"));
            QByteArray document;QDataStream stream(&document,QIODevice::WriteOnly);
            stream.writeRawData("8BPS",4);
            stream<<quint16(large?2:1)<<quint32(0)<<quint16(0)<<quint16(3)
                  <<quint32(2)<<quint32(3)<<quint16(depth)<<quint16(3)<<quint32(0)<<quint32(0);
            if(large)stream<<quint64(0);else stream<<quint32(0);
            stream<<quint16(compression);
            QByteArray pixels;
            for(int channel=0;channel<3;++channel)for(int y=0;y<2;++y) {
                int previous=0;
                if(compression==1) {
                    if(large)stream<<quint32(4);else stream<<quint16(4);
                    pixels.append(char(2));
                }
                for(int x=0;x<3;++x) {
                    int v=10+channel*60+y*12+x*8;
                    if(depth==16) {
                        quint16 value=quint16((v-previous)*257);
                        pixels.append(char(value>>8));pixels.append(char(value&255));
                    } else pixels.append(char(v));
                    previous=v;
                }
            }
            document.append(compression>1?qCompress(pixels).mid(4):pixels);
            auto write=[&](const QByteArray &bytes) {
                QFile f(path);
                return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size();
            };
            QVERIFY(write(document));
            auto data=readPhoto(fromPath(path));
            QVERIFY2(!data.image.isNull(),qPrintable(data.error));
            QCOMPARE(data.format,large?"PSB":"PSD");
            QCOMPARE(data.image.size(),QSize(3,2));
            QCOMPARE(data.image.pixelColor(2,1),QColor(38,98,158));
            auto thumb=readPhoto(fromPath(path),true,1);
            QCOMPARE(thumb.image.size(),QSize(1,1));
            QVERIFY(write(document.chopped(2)));
            QVERIFY(readPhoto(fromPath(path)).image.isNull());
        }
    }
    void clipCanvas() {
        // Two SQLite pages, CanvasPreview(Id INTEGER PRIMARY KEY, ImageData BLOB).
        // The single row has a 512-byte placeholder for a generated PNG preview.
        auto db=qUncompress(QByteArray::fromBase64(
            "AAAIAHjaCw70ySxJVUjLL8pNLFEwZmBhYGRkcFBQYIAAJgYEYARiFjQ+UYAXpJh5CgMQjYJRMAoIgCxGdnF1dcZG4ZLEpJxU58S8ssTigKLUsszUchQOk3OQq2OIq0KIo5OPqwKKlIKGZ4qCp1+Iq7trkEJAkKevY1CkgrdrpI6CZ25ieqpLYkmigpOPv5MmOG8y/mQAolEwkkALCyMLQwfPaECMbAAA8xwsKQ=="));
        QCOMPARE(db.size(),2048);
        QImage picture(11,9,QImage::Format_RGB32);picture.fill(QColor("#59b7c3"));
        QByteArray png;QBuffer image(&png);QVERIFY(image.open(QIODevice::WriteOnly));
        QVERIFY(picture.save(&image,"PNG"));image.close();QVERIFY(png.size()<512);
        db.replace(db.size()-512,png.size(),png);
        auto path=dir.filePath("画布.clip");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.writeRawData("CSFCHUNK",8);
        stream<<quint64(76+db.size())<<quint64(24);
        stream.writeRawData("CHNKHead",8);stream<<quint64(4)<<quint32(1);
        stream.writeRawData("CHNKSQLi",8);stream<<quint64(db.size());file.write(db);
        stream.writeRawData("CHNKFoot",8);stream<<quint64(0);file.close();
        auto preview=readPhoto(fromPath(path));
        QVERIFY2(!preview.image.isNull(),qPrintable(preview.error));
        QCOMPARE(preview.format,"CLIP");QCOMPARE(preview.image,picture);
        auto sibling=dir.filePath("画布.jpg");
        fixture(sibling,Qt::red,QSize(56,40));
        Window w(dir.filePath("groups.ini"));
        w.show();
        w.actions["artGroup2"]->trigger();w.open({path});
        QTRY_VERIFY(w.loaded() && w.fileLabel()=="画布.jpg");
        QCOMPARE(w.surface()->displayed().size(),QSize(56,40));
        w.actions["artGroup1"]->trigger();
        QTRY_VERIFY(w.loaded() && w.fileLabel()=="画布.clip");
        QCOMPARE(w.surface()->displayed(),picture);
        w.close();
        QVERIFY(file.open(QIODevice::WriteOnly));file.write("CSFCHUNK");file.close();
        QVERIFY(readPhoto(fromPath(path)).image.isNull());
    }
    void multiPage() {
        if(!imageExtensions().contains("tiff"))QSKIP("Qt TIFF plugin unavailable");
        auto path=dir.filePath("两页文档.tiff");
        QFile f(path);QVERIFY(f.open(QIODevice::WriteOnly));
        QDataStream stream(&f);stream.setByteOrder(QDataStream::LittleEndian);
        stream<<quint16(0x4949)<<quint16(42)<<quint32(8);
        auto tag=[&](int key,int type,int value) {
            stream<<quint16(key)<<quint16(type)<<quint32(1)<<quint32(value);
        };
        for(int i=0;i<2;++i) {
            stream<<quint16(9);
            tag(256,4,1);tag(257,4,1);tag(258,3,8);tag(259,3,1);tag(262,3,1);
            tag(273,4,236+i);tag(277,3,1);tag(278,4,1);tag(279,4,1);
            stream<<quint32(i?0:122);
        }
        stream<<quint8(201)<<quint8(54);f.close();
        auto entry=fromPath(path);
        auto image=readPhoto(entry);
        QVERIFY2(!image.image.isNull(),qPrintable(image.error));
        QCOMPARE(image.frames,2);QVERIFY(!image.animated);
        QCOMPARE(image.image.pixelColor(0,0).red(),201);
        Window w(dir.filePath("multipage.ini"));w.show();w.open({path});
        QTRY_VERIFY(w.loaded() && w.animBar->isVisible());
        w.activateWindow();w.surface()->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QVERIFY(w.playFrame->isHidden());
        QTest::keyClick(w.surface(),Qt::Key_Period);
        QTRY_VERIFY(w.loaded() && w.photo.page==1);
        QCOMPARE(w.surface()->displayed().pixelColor(0,0).red(),54);
        QCOMPARE(w.frameSlider->value(),1);
        w.frameSlider->setValue(0);
        QTRY_VERIFY(w.loaded() && w.photo.page==0);
        QCOMPARE(w.surface()->displayed().pixelColor(0,0).red(),201);
        w.close();
    }
#ifdef ASTRA_VIEW_HDR
    void avifFrames() {
        const auto path=QFINDTESTDATA("avif/motion.avif");
        QVERIFY(!path.isEmpty());
        QVERIFY(imageExtensions().contains("avifs"));
        QVERIFY(QMovie::supportedFormats().contains("avif"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray bytes=file.readAll();
        QBuffer stream(&bytes);QVERIFY(stream.open(QIODevice::ReadOnly));
        QImageReader r(&stream);
        QVERIFY(r.canRead());QVERIFY(r.supportsAnimation());
        QCOMPARE(r.imageCount(),3);QCOMPARE(r.size(),QSize(96,64));
        QCOMPARE(r.loopCount(),-1);
        QCOMPARE(r.currentImageNumber(),-1);
        constexpr int delays[]={180,320,240};
        for(int i=0;i<3;++i) {
            QVERIFY(r.canRead());
            const auto image=r.read();
            QCOMPARE(image.size(),QSize(96,64));
            const auto color=image.pixelColor(48,32);
            const int rgb[]={color.red(),color.green(),color.blue()};
            QVERIFY(rgb[i]>220);QCOMPARE(color.alpha(),64*(i+1));
            QCOMPARE(r.currentImageNumber(),i);
            QCOMPARE(r.nextImageDelay(),delays[i]);
        }
        QVERIFY(!r.canRead());QVERIFY(r.read().isNull());
        QVERIFY(!r.jumpToImage(-1));QVERIFY(!r.jumpToImage(3));
        QVERIFY(r.jumpToImage(0));QVERIFY(r.read().pixelColor(48,32).red()>220);
        QVERIFY(r.jumpToNextImage());QVERIFY(r.read().pixelColor(48,32).green()>220);
        QVERIFY(r.jumpToImage(2));QVERIFY(r.read().pixelColor(48,32).blue()>220);
        QVERIFY(!r.jumpToNextImage());
        const auto thumb=readPhoto(fromPath(path),true,48);
        QCOMPARE(thumb.image.size(),QSize(48,32));QVERIFY(!thumb.animated);
        QVERIFY(thumb.image.pixelColor(24,16).red()>220);
        QCOMPARE(thumb.image.pixelColor(24,16).alpha(),64);

        const auto single=QFINDTESTDATA("avif/still.avif");
        QImageReader still(single);
        QVERIFY(still.canRead());QCOMPARE(still.imageCount(),1);
        QVERIFY(!still.supportsAnimation());
        QCOMPARE(still.read().pixelColor(48,32).alpha(),64);
        QVERIFY(!still.canRead());QVERIFY(!readPhoto(fromPath(single)).animated);
        // Same AV1 tracks with a still poster as primary brand and one playthrough.
        auto once=bytes;
        once.replace(8,4,"avif");
        once.replace(QByteArray("elst\1\0\0\1",8),QByteArray("elst\1\0\0\0",8));
        QBuffer limited(&once);QVERIFY(limited.open(QIODevice::ReadOnly));
        QImageReader singlePass(&limited);
        QCOMPARE(singlePass.imageCount(),3);QCOMPARE(singlePass.loopCount(),0);
        QVERIFY(singlePass.jumpToImage(1));QVERIFY(singlePass.read().pixelColor(48,32).green()>220);

        bytes.chop(32);
        QBuffer truncated(&bytes);QVERIFY(truncated.open(QIODevice::ReadOnly));
        QImageReader damaged(&truncated,"avif");
        QVERIFY(!damaged.jumpToImage(2) || damaged.read().isNull());
    }
    void avifUncached() {
        QFile f(QFINDTESTDATA("avif/motion.avif"));QVERIFY(f.open(QIODevice::ReadOnly));
        QBuffer input;input.setData(f.readAll());QVERIFY(input.open(QIODevice::ReadOnly));
        QMovie movie(&input);
        movie.setCacheMode(QMovie::CacheNone);
        movie.start();movie.setPaused(true);
        QCOMPARE(movie.frameCount(),3);
        QVERIFY(movie.jumpToFrame(2));QVERIFY(movie.currentImage().pixelColor(48,32).blue()>220);
        QVERIFY(movie.jumpToFrame(1));QVERIFY(movie.currentImage().pixelColor(48,32).green()>220);
        movie.setPaused(false);
        QTRY_COMPARE(movie.currentFrameNumber(),0);
        QVERIFY(movie.currentImage().pixelColor(48,32).red()>220);
    }
    void avifPlayback() {
        const auto path=dir.filePath("animated.avifs");
        QVERIFY(QFile::copy(QFINDTESTDATA("avif/motion.avif"),path));
        auto data=readPhoto(fromPath(path));
        QVERIFY(data.animated);QCOMPARE(data.frames,3);
        Window w(dir.filePath("avif.ini"));
        w.show();w.open({path});QTRY_VERIFY(w.loaded() && w.movie);
        w.activateWindow();w.surface()->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QTRY_COMPARE(w.movie->currentFrameNumber(),1);
        QTest::keyClick(w.surface(),Qt::Key_P);
        QCOMPARE(w.movie->state(),QMovie::Paused);
        QCOMPARE(w.frameSlider->value(),1);
        QVERIFY(w.surface()->displayed().pixelColor(48,32).green()>220);
        snapshot(&w,"avif-paused");
        QTest::keyClick(w.surface(),Qt::Key_Comma);
        QCOMPARE(w.movie->currentFrameNumber(),0);
        QVERIFY(w.surface()->displayed().pixelColor(48,32).red()>220);
        QTest::keyClick(w.surface(),Qt::Key_Comma);
        QCOMPARE(w.movie->currentFrameNumber(),2);
        QVERIFY(w.surface()->displayed().pixelColor(48,32).blue()>220);
        QTest::keyClick(w.surface(),Qt::Key_Period);
        QCOMPARE(w.movie->currentFrameNumber(),0);
        w.frameSlider->setValue(2);QCOMPARE(w.movie->currentFrameNumber(),2);
        QCOMPARE(w.movie->state(),QMovie::Paused);
        QTest::keyClick(w.surface(),Qt::Key_P);
        QCOMPARE(w.movie->state(),QMovie::Running);
        QTRY_COMPARE(w.movie->currentFrameNumber(),0);
        w.close();
    }
    void avifHdrFrames() {
        const auto path=dir.filePath("animated-pq.avifs");
        QVERIFY(QFile::copy(QFINDTESTDATA("avif/pq.avif"),path));
        const auto photo=readPhoto(fromPath(path));
        QCOMPARE(photo.format,QString("AVIF"));QVERIFY(hdr::supported(photo.hdrSource));
        QImageReader reader(path);
        QCOMPARE(reader.imageCount(),3);QVERIFY(reader.supportsAnimation());
        QVERIFY(reader.jumpToImage(1));
        const auto raw=reader.read();
        QVERIFY(hdr::supported(raw));QCOMPARE(reader.nextImageDelay(),200);
        const auto expected=hdr::convert(raw);
        Window w(dir.filePath("avif-hdr.ini"));
        w.show();w.open({path});QTRY_VERIFY(w.loaded() && w.movie);
        w.seekFrame(1);
        QCOMPARE(w.movie->currentFrameNumber(),1);
        const auto actual=w.surface()->displayed();
        QCOMPARE(actual.colorSpace(),QColorSpace(QColorSpace::SRgb));
        QCOMPARE(actual,expected);
        w.seekFrame(2);w.seekFrame(0);
        QCOMPARE(w.surface()->displayed(),w.photo.image);
        w.toggleMovie();
        QTRY_COMPARE(w.movie->currentFrameNumber(),2);
        QTRY_COMPARE(w.movie->currentFrameNumber(),0);
        QCOMPARE(w.surface()->displayed(),w.photo.image);
        w.close();
    }
#endif
    void animation() {
        auto path=dir.filePath("two-frames.gif");
        QFile f(path);QVERIFY(f.open(QIODevice::WriteOnly));f.write(gifData());f.close();
        auto data=readPhoto(fromPath(path));QVERIFY(data.animated);QCOMPARE(data.frames,2);
        Window w(dir.filePath("animation.ini"));
        w.show();w.open({path});QTRY_VERIFY(w.loaded() && w.movie);
        w.activateWindow();w.surface()->setFocus();QTRY_VERIFY(w.isActiveWindow());
        QTRY_COMPARE(w.movie->currentFrameNumber(),1);
        QTest::keyClick(w.surface(),Qt::Key_P);QCOMPARE(w.movie->state(),QMovie::Paused);
        QTest::keyClick(w.surface(),Qt::Key_Comma);QCOMPARE(w.movie->currentFrameNumber(),0);
        QTest::keyClick(w.surface(),Qt::Key_Period);QCOMPARE(w.movie->currentFrameNumber(),1);
        w.close();
    }
    void staleResult() {
        Window w(dir.filePath("rapid.ini"));w.show();
        w.open({first});w.open({second});w.open({last});
        QTRY_VERIFY(w.loaded());QCOMPARE(w.pageIndex(),2);
        w.navigate(0);w.navigate(2);w.navigate(1);QTRY_VERIFY(w.loaded());
        QCOMPARE(w.surface()->displayed().pixelColor(300,300),QColor("#5b55c9"));
        w.openMemory(QImage(first));QTRY_VERIFY(w.loaded() && w.pageCount()==1);
        QCOMPARE(w.surface()->displayed(),QImage(first));
        w.closeFile();QVERIFY(!w.loaded());QCOMPARE(w.pageCount(),0);
        w.close();
    }
    void batchDialog() {
        auto source=scan({gallery});
        auto target=dir.filePath("交互导出");
        Converter d(nullptr,source.entries,0,Effects{},true);
        d.show();QVERIFY(QTest::qWaitForWindowExposed(&d));
        auto input=d.findChild<QLineEdit *>("destination");
        auto fmt=d.findChild<QComboBox *>("format");
        auto select=d.findChild<QPushButton *>("all");
        auto start=d.findChild<QPushButton *>("convertStart");
        QVERIFY(input&&fmt&&select&&start);
        input->setText(target);fmt->setCurrentIndex(fmt->findData("png"));
        QTest::mouseClick(select,Qt::LeftButton);QTest::mouseClick(start,Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(QDir(target).entryList({"*.png"},QDir::Files).size(),3,8000);
        QTRY_VERIFY(d.findChild<QPushButton *>("showOutput")->isVisible());
        d.close();
    }
    void visualWorkflows() {
        auto source=qEnvironmentVariable("ASTRA_VIEW_FIXTURE");
        if(source.isEmpty())source=second;
        Window w(dir.filePath("visual.ini"));
        w.resize(853,1035);w.show();QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.popBar(true,false);snapshot(&w,"01-home");
        w.open({source});QTRY_VERIFY(w.loaded());
        const auto title=nativeTitle(&w);
        QVERIFY2(title.contains(QFileInfo(source).fileName()) && title.count("AstraView")<=1,qPrintable(title));
        w.popBar(false,false);QTest::qWait(230);snapshot(&w,"02-image");
        QTest::keyClick(w.surface(),Qt::Key_Tab);QTRY_VERIFY(w.exif->isVisible());snapshot(&w,"03-info");
        QTest::keyClick(w.surface(),Qt::Key_Tab);
        w.popBar(true,false);QTest::qWait(150);snapshot(&w,"04-toolbar");
        auto picture=w.findChild<QToolButton *>("pictureButton");
        QVERIFY(picture);
        QTest::mouseClick(picture,Qt::LeftButton);
        QTRY_VERIFY(qApp->activePopupWidget()!=nullptr);
        auto popup=qApp->activePopupWidget();
        QCOMPARE(popup->objectName(),QString("picturePopup"));
        snapshot(popup,"04-picture");
        auto sharpen=popup->findChild<QRadioButton *>("filter2");
        auto soft=popup->findChild<QRadioButton *>("filter1");
        auto slider=popup->findChild<QSlider *>("sharpness");
        QVERIFY(sharpen && soft && slider);QVERIFY(!slider->isEnabled());
        QTest::mouseClick(sharpen,Qt::LeftButton,Qt::NoModifier,QPoint(18,15));
        QVERIFY(slider->isEnabled());
        QTest::keyClick(slider,Qt::Key_Right);
        QCOMPARE(w.prefs.canvas.sharpness,21);
        QTest::mouseClick(soft,Qt::LeftButton,Qt::NoModifier,QPoint(18,15));
        QVERIFY(!slider->isEnabled());
        auto fit=popup->findChild<QToolButton *>("selectMode0");QVERIFY(fit);
        QTest::mouseClick(fit,Qt::LeftButton);
        QTRY_VERIFY(!qApp->activePopupWidget());
        w.activateWindow();QTRY_VERIFY(w.isActiveWindow());
        w.fileMenu->popup(w.mapToGlobal(QPoint(1,55)));
        QTRY_VERIFY(w.fileMenu->isVisible());
        snapshot(w.fileMenu,"04-file");
        w.fileMenu->hide();
        w.activateWindow();w.surface()->setFocus();QTRY_VERIFY(w.isActiveWindow());
        w.popBar(false,true);QTest::qWait(150);snapshot(&w,"05-footer");
        bool checked=false;
        QTimer::singleShot(120,&w,[&]{
            auto dlg=qApp->activeModalWidget();
            if(!dlg)return;
            auto pages=dlg->findChild<QStackedWidget *>("settingsPages");
            auto apply=dlg->findChild<QPushButton *>("settingsApply");
            if(!pages || !apply){dlg->close();return;}
            snapshot(dlg,"06-settings");
            checked=pages->count()==11;
            for(int i=0;i<pages->count();++i) {
                auto b=dlg->findChild<QToolButton *>("settingsTab"+QString::number(i));
                if(!b){checked=false;break;}
                QTest::mouseClick(b,Qt::LeftButton);
                if(pages->currentIndex()!=i)checked=false;
                if(i==1||i==4)snapshot(dlg,"settings-"+QString::number(i));
            }
            QTest::mouseClick(apply,Qt::LeftButton);
        });
        QTest::keyClick(w.surface(),Qt::Key_F5);QVERIFY(checked);
        w.activateWindow();w.surface()->setFocus();
        QTRY_VERIFY(w.isActiveWindow());
        QString aboutTitle,converterTitle;
        QTimer::singleShot(130,&w,[&]{
            auto dlg=qApp->activeModalWidget();if(!dlg)return;
            aboutTitle=nativeTitle(dlg);dlg->close();
        });
        QTest::keyClick(w.surface(),Qt::Key_F1);
        QVERIFY2(aboutTitle.contains("关于") && aboutTitle.count("AstraView")<=1,qPrintable(aboutTitle));
        w.activateWindow();w.surface()->setFocus();QTRY_VERIFY(w.isActiveWindow());
        bool conversion=false;
        QTimer::singleShot(460,&w,[&]{
            auto dlg=qApp->activeModalWidget();
            if(!dlg)return;
            conversion=dlg->objectName()=="converter";
            converterTitle=nativeTitle(dlg);
            snapshot(dlg,"07-converter");dlg->close();
        });
        QTest::keyClick(w.surface(),Qt::Key_T,Qt::ControlModifier);QVERIFY(conversion);
        QVERIFY2(converterTitle.contains("图片转换") && converterTitle.count("AstraView")<=1,qPrintable(converterTitle));
        qInfo().noquote()<<title<<"|"<<aboutTitle<<"|"<<converterTitle;
        w.togglePanel(1);QVERIFY(w.panel->isVisible());snapshot(&w,"08-adjust");
        w.togglePanel(0);snapshot(&w,"09-detail");
        w.close();
    }
};
} // namespace view
QTEST_MAIN(view::WorkflowTest)
#include "test_view.moc"
