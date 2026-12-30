// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "hdrdialog.h"

#include "design.h"
#include "gainmap.h"
#include "hdrdisplay.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QtConcurrent/QtConcurrentRun>
#include <QTimer>
#include <QWindow>

namespace view::hdr
{
namespace
{
class Preview final : public QWidget
{
    QImage sdr;
#ifdef Q_OS_WIN
    QWindow*  surface = nullptr;
    Presenter presenter;
#endif
    QWidget* container = nullptr;
    QRect    fitted () const
    {
        auto  size = sdr.size ().scaled ( contentsRect ().size (), Qt::KeepAspectRatio ).expandedTo ( { 1, 1 } );
        QRect area ( QPoint (), size );
        area.moveCenter ( contentsRect ().center () );
        return area;
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( Qt::NoPen );
        p.setBrush ( Qt::black );
        p.drawRoundedRect ( rect (), 9, 9 );
        if ( container && container->isVisible () )
            return;
        p.setRenderHint ( QPainter::SmoothPixmapTransform );
        p.drawImage ( fitted (), sdr );
    }
    void resizeEvent ( QResizeEvent* ) override
    {
        if ( container )
            container->setGeometry ( fitted () );
    }

public:
    explicit Preview ( const QImage& current )
        : sdr ( current )
    {
        setObjectName ( "hdrImage" );
        setContentsMargins ( 8, 8, 8, 8 );
        setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
    }
    void standard ( const QImage& image )
    {
#ifdef Q_OS_WIN
        if ( container )
        {
            presenter.reset ();
            container->hide ();
        }
#endif
        sdr = image;
        update ();
    }
#ifdef Q_OS_WIN
    WId screenWindow ( WId parent ) const
    {
        return container && container->isVisible () ? surface->winId () : parent;
    }
    bool native ( const QImage& frame, QString& error )
    {
        if ( !surface )
        {
            surface = new QWindow;
            surface->setSurfaceType ( QSurface::Direct3DSurface );
            container = QWidget::createWindowContainer ( surface, this );
            container->setFocusPolicy ( Qt::NoFocus );
        }
        container->setGeometry ( fitted () );
        container->show ();
        if ( !displayFor ( surface->winId () ).active )
        {
            error = "图片所在的屏幕尚未开启 HDR。";
            return false;
        }
        return presenter.present ( surface->winId (), frame, error );
    }
#endif
};

class Editor final : public QDialog
{
    QImage       source, mapped;
    GainMap      gain;
    Mapping      applied;
    Preview*     preview;
    QVBoxLayout* fields = nullptr;
    QLabel *     output, *screenInfo, *message, *exposureValue, *whiteValue;
    Switch *     native = nullptr, *useGain = nullptr;
    QSlider *    exposure, *white;
    QPushButton *apply, *reset;
    QTimer       debounce, monitorTimer;
    Display      monitor;
    Cancel       pending;
    bool         saving = false;

    void resizeEvent ( QResizeEvent* event ) override
    {
        // Reserve space for the three monitor readings when the desktop
        // has little logical height, including after a display change.
        if ( fields )
        {
            const auto gap = height () < 550 ? 8 : 12;
            if ( fields->spacing () != gap )
                fields->setSpacing ( gap );
        }
        QDialog::resizeEvent ( event );
    }

    bool processing () const
    {
        return !useGain || useGain->isChecked ();
    }
    bool usingNative () const
    {
        return native && native->isChecked ();
    }
    Mapping values () const
    {
        if ( !processing () )
            return {};
        return { white->value (), exposure->value (), gain.valid () };
    }
    void stop ()
    {
        debounce.stop ();
        if ( pending )
            pending->store ( true, std::memory_order_relaxed );
    }
#ifdef Q_OS_WIN
    void syncScreen ( bool first = false )
    {
        if ( saving )
            return;
        auto current = displayFor ( preview->screenWindow ( winId () ) );
        if ( !first && current.monitor == monitor.monitor && current.known == monitor.known
             && current.active == monitor.active && current.bits == monitor.bits && current.peak == monitor.peak
             && current.sdrWhite == monitor.sdrWhite )
            return;
        monitor   = current;
        auto text = monitor.known ? QString ( "Windows HDR %1  ·  %2 位 / 通道" )
                                        .arg ( monitor.active ? "已开启" : "已关闭" )
                                        .arg ( monitor.bits )
                                  : QString ( "无法读取显示器的 HDR 状态" );
        if ( monitor.active && monitor.peak > 0 )
            text += QString ( "\n峰值亮度  %1 nits" ).arg ( qRound ( monitor.peak ) );
        if ( gain.valid () && monitor.active )
            text += monitor.sdrWhite > 0 ? QString ( "\n系统 SDR 白点  %1 nits" ).arg ( qRound ( monitor.sdrWhite ) )
                                         : "\nSDR 白点按 203 nits 预览";
        screenInfo->setText ( text );
        const QSignalBlocker guard ( native );
        native->setEnabled ( monitor.active );
        native->setChecked ( monitor.active && ( first || native->isChecked () ) );
        preview->standard ( mapped );
        schedule ();
    }
#endif
    void schedule ()
    {
        stop ();
        exposureValue->setText (
            QString ( "%1%2 EV" ).arg ( exposure->value () > 0 ? "+" : "" ).arg ( exposure->value () * .1, 0, 'f', 1 )
        );
        whiteValue->setText ( QString ( "%1 nits" ).arg ( white->value () ) );
        if ( native )
        {
            native->setEnabled ( monitor.active && processing () );
            if ( !processing () )
            {
                const QSignalBlocker guard ( native );
                native->setChecked ( false );
            }
        }
        exposure->setEnabled ( processing () );
        exposureValue->setEnabled ( processing () );
        white->setEnabled ( processing () && !usingNative () );
        whiteValue->setEnabled ( white->isEnabled () );
        if ( usingNative () )
        {
            message->setText ( "原生预览使用 scRGB。参考白仅影响应用到主窗口的 SDR 画面。" );
        }
        else
        {
            preview->standard ( mapped );
            output->setText (
                !processing ()  ? "原始 SDR 底图"
                : gain.valid () ? "增益图合成  ·  SDR 预览"
                                : "SDR 预览  ·  sRGB"
            );
            if ( !processing () )
            {
                message->setText ( "当前显示原始 SDR 底图。\n开启增益图可还原高光并调节曝光。" );
                render ( false );
                return;
            }
            if ( gain.valid () )
                message->setText ( "高光已映射到 SDR 显示范围。\n应用后可另存为 SDR 图片。" );
            else
                message->setText ( "调低参考白可提亮画面。\n应用后仅影响当前显示与另存为。" );
        }
        debounce.start ();
    }
    void setSaving ( bool active )
    {
        saving = active;
        exposure->setEnabled ( !active && processing () );
        white->setEnabled ( !active && processing () && !usingNative () );
        if ( native )
            native->setEnabled ( !active && monitor.active && processing () );
        if ( useGain )
            useGain->setEnabled ( !active );
        apply->setEnabled ( !active );
        reset->setEnabled ( !active );
        apply->setText ( active ? "正在处理…" : "应用到当前图片" );
    }
    void render ( bool commit )
    {
        stop ();
        const auto settings = values ();
        const auto target   = ( !commit && usingNative () ) ? Output::ScRgb : Output::Sdr;
        if ( !processing () )
        {
            mapped  = gain.sdr;
            applied = {};
            if ( commit )
                accept ();
            else
                preview->standard ( mapped );
            return;
        }
        if ( target == Output::Sdr && settings.referenceWhite == applied.referenceWhite
             && settings.exposureTenths == applied.exposureTenths && settings.useGainMap == applied.useGainMap )
        {
            if ( commit )
                accept ();
            return;
        }
        if ( commit )
            setSaving ( true );
        else if ( gain.valid () && !applied.useGainMap )
            output->setText ( "正在合成增益图…" );
        pending   = std::make_shared<std::atomic_bool> ( false );
        auto task = new QFutureWatcher<QImage> ( this );
        connect (
            task,
            &QFutureWatcherBase::finished,
            this,
            [ this, task, token = pending, settings, target, commit ]
            {
                task->deleteLater ();
                if ( cancelled ( token ) )
                    return;
                auto result = task->result ();
                if ( result.isNull () )
                {
                    if ( commit )
                        setSaving ( false );
                    if ( target == Output::ScRgb )
                        native->setChecked ( false );
                    if ( gain.valid () && !applied.useGainMap )
                        output->setText ( "原始 SDR 底图" );
                    message->setText ( "内存不足，无法处理这张图片。" );
                    return;
                }
#ifdef Q_OS_WIN
                if ( target == Output::ScRgb )
                {
                    QString error;
                    if ( !preview->native ( result, error ) )
                    {
                        native->setChecked ( false );
                        message->setText ( error + " 已切换至 SDR 预览。" );
                    }
                    else
                        output->setText ( "原生 HDR  ·  scRGB" );
                    return;
                }
#endif
                applied = settings;
                mapped  = std::move ( result );
                if ( commit )
                    accept ();
                else
                {
                    if ( gain.valid () )
                        output->setText ( "增益图合成  ·  SDR 预览" );
                    preview->standard ( mapped );
                }
            }
        );
        task->setFuture (
            QtConcurrent::run (
                [ image = source, map = gain, display = monitor, settings, target, token = pending ]
                {
                    if ( map.valid () )
                        return compose ( map, settings, target, token.get (), display.sdrWhite, display.peak );
                    return convert ( image, settings, target, token.get () );
                }
            )
        );
    }

public:
    Editor ( QWidget* parent, QImage encoded, const QImage& current, Mapping initial, const GainMap& gainMap )
        : QDialog ( parent )
        , source ( std::move ( encoded ) )
        , mapped ( current )
        , gain ( gainMap )
        , applied ( initial )
    {
        setObjectName ( "hdrEditor" );
        setWindowTitle ( "HDR 设置" );
        setWindowFlag ( Qt::WindowMaximizeButtonHint );
        auto root = new QHBoxLayout ( this );
        root->setContentsMargins ( 18, 18, 18, 18 );
        root->setSpacing ( 22 );
        auto left = new QVBoxLayout;
        left->setSpacing ( 11 );
        auto bar = new QHBoxLayout;
        output   = label ( "SDR 预览  ·  sRGB", "font-weight:600;color:palette(link);" );
        output->setObjectName ( "hdrOutput" );
        bar->addWidget ( output );
        bar->addStretch ();
        bar->addWidget (
            label ( QString ( "%1 × %2" ).arg ( source.width () ).arg ( source.height () ), "color:palette(shadow);" )
        );
        left->addLayout ( bar );
        preview = new Preview ( current );
        left->addWidget ( preview, 1 );
        root->addLayout ( left, 1 );

        auto side = new QWidget;
        side->setFixedWidth ( 280 );
        fields = new QVBoxLayout ( side );
        fields->setContentsMargins ( 0, 0, 0, 0 );
        fields->setSpacing ( 12 );
        root->addWidget ( side );
        fields->addWidget ( label ( gain.valid () ? gain.title () : "HDR 图像", "font-size:18px;font-weight:600;" ) );
        if ( gain.valid () )
        {
            auto details = label ( gain.description (), "color:palette(shadow);font-size:13px;" );
            details->setObjectName ( "hdrGainInfo" );
            details->setWordWrap ( true );
            fields->addWidget ( details );
            auto row     = new QHBoxLayout;
            auto caption = label ( "合成增益图", "font-weight:600;" );
            caption->setToolTip ( QString ( "显示亮度范围从 %1 到 %2 EV 时逐步应用增益图。" )
                    .arg ( gain.capacityMin, 0, 'f', 2 )
                    .arg ( gain.capacityMax, 0, 'f', 2 ) );
            useGain = new Switch ( true );
            useGain->setObjectName ( "hdrGain" );
            useGain->setAccessibleName ( "合成增益图" );
            row->addWidget ( caption );
            row->addStretch ();
            row->addWidget ( useGain );
            fields->addLayout ( row );
        }
        else
            fields->addWidget ( label ( description ( source ), "color:palette(shadow);" ) );
        auto cll = source.text ( "AvifMaxCLL" ), fall = source.text ( "AvifMaxFALL" );
        if ( !cll.isEmpty () )
        {
            auto peaks = label (
                "MaxCLL  " + cll + " nits" + ( fall.isEmpty () ? QString () : "    MaxFALL  " + fall + " nits" ),
                "color:palette(shadow);font-size:12px;"
            );
            peaks->setToolTip ( "MaxCLL 是像素峰值亮度，MaxFALL 是最大帧平均亮度。两者均来自图片元数据。" );
            fields->addWidget ( peaks );
        }
        fields->addWidget ( divider ( true ) );
#ifdef Q_OS_WIN
        auto nativeRow = new QHBoxLayout;
        nativeRow->addWidget ( label ( "原生 HDR 预览", "font-weight:600;" ) );
        nativeRow->addStretch ();
        native = new Switch ( false );
        native->setAccessibleName ( "原生 HDR 预览" );
        native->setObjectName ( "hdrNative" );
        nativeRow->addWidget ( native );
        fields->addLayout ( nativeRow );
        screenInfo = label ( "", "color:palette(shadow);font-size:13px;" );
        screenInfo->setObjectName ( "hdrDisplayInfo" );
        screenInfo->setWordWrap ( true );
        fields->addWidget ( screenInfo );
        fields->addWidget ( divider ( true ) );
#endif

        auto slider = [ & ] ( QString name, QString id, int low, int high, int initial, QLabel*& value )
        {
            auto row = new QHBoxLayout;
            row->addWidget ( label ( name ) );
            row->addStretch ();
            value = label ( "", "font-weight:600;color:palette(link);" );
            row->addWidget ( value );
            fields->addLayout ( row );
            auto item = new QSlider ( Qt::Horizontal );
            item->setObjectName ( id );
            item->setAccessibleName ( name );
            item->setMinimumHeight ( 21 );
            item->setRange ( low, high );
            item->setValue ( initial );
            fields->addWidget ( item );
            return item;
        };
        exposure = slider ( "曝光", "hdrExposure", -30, 30, initial.exposureTenths, exposureValue );
        white    = slider ( "SDR 参考白", "hdrWhite", 80, 400, initial.referenceWhite, whiteValue );
        message  = label ( "", "font-size:13px;color:palette(shadow);" );
        message->setWordWrap ( true );
        message->setMinimumHeight ( 53 );
        fields->addWidget ( message );
        fields->addStretch ();
        auto buttons = new QHBoxLayout;
        reset        = new QPushButton ( "恢复默认" );
        reset->setObjectName ( "hdrReset" );
        auto close = new QPushButton ( "取消" );
        buttons->addWidget ( reset );
        buttons->addWidget ( close );
        fields->addLayout ( buttons );
        apply = new QPushButton ( "应用到当前图片" );
        apply->setProperty ( "primary", true );
        apply->setObjectName ( "hdrApply" );
        apply->setDefault ( true );
        fields->addWidget ( apply );
        apply->setToolTip ( "应用到当前图片的 SDR 显示与另存为，不会改动原图。" );
        connect (
            reset,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                exposure->setValue ( 0 );
                white->setValue ( 203 );
                if ( useGain )
                    useGain->setChecked ( false );
            }
        );
        connect ( close, &QPushButton::clicked, this, &QDialog::reject );
        connect (
            apply,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                render ( true );
            }
        );
        connect (
            exposure,
            &QSlider::valueChanged,
            this,
            [ this ]
            {
                schedule ();
            }
        );
        connect (
            white,
            &QSlider::valueChanged,
            this,
            [ this ]
            {
                schedule ();
            }
        );
        if ( native )
            connect (
                native,
                &QCheckBox::toggled,
                this,
                [ this ]
                {
                    schedule ();
                }
            );
        if ( useGain )
            connect (
                useGain,
                &QCheckBox::toggled,
                this,
                [ this ]
                {
                    schedule ();
                }
            );
        debounce.setInterval ( 60 );
        debounce.setSingleShot ( true );
        connect (
            &debounce,
            &QTimer::timeout,
            this,
            [ this ]
            {
                render ( false );
            }
        );
        setMinimumSize ( 680, 500 );
        resize ( QSize ( 1040, 656 ).boundedTo ( parent->screen ()->availableSize () - QSize ( 40, 88 ) ) );
        darkTitleBar ( this );
#ifdef Q_OS_WIN
        connect (
            windowHandle (),
            &QWindow::screenChanged,
            this,
            [ this ]
            {
                syncScreen ();
            }
        );
        connect (
            &monitorTimer,
            &QTimer::timeout,
            this,
            [ this ]
            {
                syncScreen ();
            }
        );
        monitorTimer.start ( 1500 );
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                syncScreen ( true );
            }
        );
#else
        schedule ();
#endif
    }
    ~Editor () override
    {
        stop ();
    }
    QImage run ( Mapping& settings )
    {
        if ( exec () != QDialog::Accepted )
            return {};
        settings = applied;
        return mapped;
    }
};
} // namespace
QImage edit ( QWidget* parent, QImage source, const QImage& current, Mapping& settings, const GainMap& gain )
{
    Editor editor ( parent, std::move ( source ), current, settings, gain );
    return editor.run ( settings );
}
} // namespace view::hdr
