// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "hdrdialog.h"
#include "hdrdisplay.h"
#include "design.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>

namespace view::hdr {
namespace {
class Preview final : public QWidget {
    QImage sdr;
    QWindow *surface=nullptr;
    QWidget *container=nullptr;
    Presenter presenter;
    QRect fitted() const {
        auto size=sdr.size().scaled(contentsRect().size(),Qt::KeepAspectRatio).expandedTo({1,1});
        QRect area(QPoint(),size);area.moveCenter(contentsRect().center());return area;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);p.setBrush(Qt::black);
        p.drawRoundedRect(rect(),9,9);
        if(container && container->isVisible())return;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(fitted(),sdr);
    }
    void resizeEvent(QResizeEvent *) override {if(container)container->setGeometry(fitted());}
public:
    explicit Preview(const QImage &current):sdr(current) {
        setObjectName("hdrImage");setContentsMargins(8,8,8,8);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    WId screenWindow(WId parent) const {
        return container && container->isVisible()?surface->winId():parent;
    }
    void standard(const QImage &image) {
        if(container) {presenter.reset();container->hide();}
        sdr=image;update();
    }
    bool native(const QImage &frame,QString &error) {
        if(!surface) {
            surface=new QWindow;
            surface->setSurfaceType(QSurface::Direct3DSurface);
            container=QWidget::createWindowContainer(surface,this);
            container->setFocusPolicy(Qt::NoFocus);
        }
        container->setGeometry(fitted());container->show();
        if(!displayFor(surface->winId()).active) {
            error="图片所在的屏幕尚未开启 HDR。";
            return false;
        }
        return presenter.present(surface->winId(),frame,error);
    }
};

class Editor final : public QDialog {
    QImage source,mapped;
    Mapping applied;
    Preview *preview;
    QLabel *output,*screenInfo,*message,*exposureValue,*whiteValue;
    Switch *native;
    QSlider *exposure,*white;
    QPushButton *apply,*reset;
    QTimer debounce,monitorTimer;
    Display monitor;
    Cancel pending;
    bool saving=false;

    Mapping values() const {return {white->value(),exposure->value()};}
    void stop() {
        debounce.stop();
        if(pending)pending->store(true,std::memory_order_relaxed);
    }
    void syncScreen(bool first=false) {
        if(saving)return;
        auto current=displayFor(preview->screenWindow(winId()));
        if(!first && current.monitor==monitor.monitor && current.known==monitor.known &&
           current.active==monitor.active && current.bits==monitor.bits && current.peak==monitor.peak)return;
        monitor=current;
        auto text=monitor.known?QString("Windows HDR %1  ·  %2 位 / 通道")
                     .arg(monitor.active?"已开启":"已关闭").arg(monitor.bits):QString("无法读取显示器的 HDR 状态");
        if(monitor.active && monitor.peak>0)text+=QString("\n峰值亮度  %1 nits").arg(qRound(monitor.peak));
        screenInfo->setText(text);
        const QSignalBlocker guard(native);
        native->setEnabled(monitor.active);
        native->setChecked(monitor.active && (first || native->isChecked()));
        preview->standard(mapped);
        schedule();
    }
    void schedule() {
        stop();
        exposureValue->setText(QString("%1%2 EV").arg(exposure->value()>0?"+":"").arg(exposure->value()*.1,0,'f',1));
        whiteValue->setText(QString("%1 nits").arg(white->value()));
        white->setEnabled(!native->isChecked());
        whiteValue->setEnabled(white->isEnabled());
        if(native->isChecked()) {
            message->setText("原生预览使用 scRGB。参考白仅影响应用到主窗口的 SDR 画面。");
        } else {
            preview->standard(mapped);
            output->setText("SDR 预览  ·  sRGB");
            message->setText("调低参考白可提亮画面。\n应用后仅影响当前显示与另存为。");
        }
        debounce.start();
    }
    void setSaving(bool active) {
        saving=active;
        exposure->setEnabled(!active);white->setEnabled(!active && !native->isChecked());
        native->setEnabled(!active && monitor.active);apply->setEnabled(!active);reset->setEnabled(!active);
        apply->setText(active?"正在处理…":"应用到当前图片");
    }
    void render(bool commit) {
        stop();
        const auto settings=values();
        const auto target=(!commit && native->isChecked())?Output::ScRgb:Output::Sdr;
        if(target==Output::Sdr && settings.referenceWhite==applied.referenceWhite &&
           settings.exposureTenths==applied.exposureTenths) {
            if(commit)accept();
            return;
        }
        if(commit)setSaving(true);
        pending=std::make_shared<std::atomic_bool>(false);
        auto task=new QFutureWatcher<QImage>(this);
        connect(task,&QFutureWatcherBase::finished,this,[this,task,token=pending,settings,target,commit] {
            task->deleteLater();
            if(cancelled(token))return;
            auto result=task->result();
            if(result.isNull()) {
                if(commit)setSaving(false);
                if(target==Output::ScRgb)native->setChecked(false);
                message->setText("内存不足，无法处理这张图片。");
                return;
            }
            if(target==Output::ScRgb) {
                QString error;
                if(!preview->native(result,error)) {
                    native->setChecked(false);
                    message->setText(error+" 已切换至 SDR 预览。");
                } else output->setText("原生 HDR  ·  scRGB");
                return;
            }
            applied=settings;
            mapped=std::move(result);
            if(commit)accept();
            else preview->standard(mapped);
        });
        task->setFuture(QtConcurrent::run([image=source,settings,target,token=pending]{
            return convert(image,settings,target,token.get());
        }));
    }
public:
    Editor(QWidget *parent,QImage encoded,const QImage &current,Mapping initial)
        :QDialog(parent),source(std::move(encoded)),mapped(current),applied(initial) {
        setObjectName("hdrEditor");setWindowTitle("HDR 设置");
        setWindowFlag(Qt::WindowMaximizeButtonHint);
        auto root=new QHBoxLayout(this);root->setContentsMargins(18,18,18,18);root->setSpacing(22);
        auto left=new QVBoxLayout;
        left->setSpacing(11);
        auto bar=new QHBoxLayout;
        output=label("SDR 预览  ·  sRGB","font-weight:600;color:#a9d7ff;");
        output->setObjectName("hdrOutput");
        bar->addWidget(output);bar->addStretch();
        bar->addWidget(label(QString("%1 × %2").arg(source.width()).arg(source.height()),"color:#b5bdc8;"));
        left->addLayout(bar);
        preview=new Preview(current);
        left->addWidget(preview,1);
        root->addLayout(left,1);

        auto side=new QWidget;side->setFixedWidth(280);
        auto fields=new QVBoxLayout(side);fields->setContentsMargins(0,0,0,0);fields->setSpacing(12);
        root->addWidget(side);
        fields->addWidget(label("HDR 图像","font-size:18px;font-weight:600;"));
        fields->addWidget(label(description(source),"color:#b9c6d2;"));
        auto cll=source.text("AvifMaxCLL"),fall=source.text("AvifMaxFALL");
        if(!cll.isEmpty()) {
            auto peaks=label("MaxCLL  "+cll+" nits"+(fall.isEmpty()?QString():"    MaxFALL  "+fall+" nits"),
                             "color:#b9c6d2;font-size:12px;");
            peaks->setToolTip("MaxCLL 是像素峰值亮度，MaxFALL 是最大帧平均亮度。两者均来自图片元数据。");
            fields->addWidget(peaks);
        }
        fields->addWidget(divider(true));
        auto nativeRow=new QHBoxLayout;
        nativeRow->addWidget(label("原生 HDR 预览","font-weight:600;"));
        nativeRow->addStretch();
        native=new Switch(false);
        native->setAccessibleName("原生 HDR 预览");native->setObjectName("hdrNative");
        nativeRow->addWidget(native);fields->addLayout(nativeRow);
        screenInfo=label("","color:#b5bdc8;font-size:13px;");screenInfo->setWordWrap(true);
        fields->addWidget(screenInfo);fields->addWidget(divider(true));

        auto slider=[&](QString name,QString id,int low,int high,int initial,QLabel *&value) {
            auto row=new QHBoxLayout;
            row->addWidget(label(name));row->addStretch();
            value=label("","font-weight:600;color:#a9d7ff;");
            row->addWidget(value);fields->addLayout(row);
            auto item=new QSlider(Qt::Horizontal);
            item->setObjectName(id);item->setAccessibleName(name);
            item->setMinimumHeight(21);item->setRange(low,high);item->setValue(initial);
            fields->addWidget(item);return item;
        };
        exposure=slider("曝光","hdrExposure",-30,30,initial.exposureTenths,exposureValue);
        white=slider("SDR 参考白","hdrWhite",80,400,initial.referenceWhite,whiteValue);
        message=label("","font-size:13px;color:#b5bdc8;");
        message->setWordWrap(true);message->setMinimumHeight(53);fields->addWidget(message);
        fields->addStretch();
        auto buttons=new QHBoxLayout;
        reset=new QPushButton("恢复默认");reset->setObjectName("hdrReset");
        auto close=new QPushButton("取消");
        buttons->addWidget(reset);buttons->addWidget(close);fields->addLayout(buttons);
        apply=new QPushButton("应用到当前图片");apply->setProperty("primary",true);
        apply->setObjectName("hdrApply");apply->setDefault(true);fields->addWidget(apply);
        apply->setToolTip("应用到当前图片的 SDR 显示与另存为，不会改动原图。");
        connect(reset,&QPushButton::clicked,this,[this]{exposure->setValue(0);white->setValue(203);});
        connect(close,&QPushButton::clicked,this,&QDialog::reject);
        connect(apply,&QPushButton::clicked,this,[this]{render(true);});
        connect(exposure,&QSlider::valueChanged,this,[this]{schedule();});
        connect(white,&QSlider::valueChanged,this,[this]{schedule();});
        connect(native,&QCheckBox::toggled,this,[this]{schedule();});
        debounce.setInterval(60);debounce.setSingleShot(true);
        connect(&debounce,&QTimer::timeout,this,[this]{render(false);});
        setMinimumSize(680,500);
        resize(QSize(1040,656).boundedTo(parent->screen()->availableSize()-QSize(40,88)));
        darkTitleBar(this);
        connect(windowHandle(),&QWindow::screenChanged,this,[this]{syncScreen();});
        connect(&monitorTimer,&QTimer::timeout,this,[this]{syncScreen();});
        monitorTimer.start(1500);
        QTimer::singleShot(0,this,[this]{syncScreen(true);});
    }
    ~Editor() override {stop();}
    QImage run(Mapping &settings) {
        if(exec()!=QDialog::Accepted)return {};
        settings=applied;
        return mapped;
    }
};
}
QImage edit(QWidget *parent,QImage source,const QImage &current,Mapping &settings) {
    Editor editor(parent,std::move(source),current,settings);
    return editor.run(settings);
}
} // namespace view::hdr
