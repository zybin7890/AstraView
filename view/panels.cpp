#include "panels.h"

#include "design.h"

#include <cmath>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace view
{
InfoOverlay::InfoOverlay ( QWidget* parent )
    : QWidget ( parent )
{
    setObjectName ( "exifOverlay" );
    setAttribute ( Qt::WA_TranslucentBackground );
    setFont (
        []
        {
            auto f = qApp->font ();
            f.setPixelSize ( 14 );
            f.setWeight ( QFont::Medium );
            return f;
        }()
    );
    auto add = [ this ] ( Glyph glyph, const QString& id, const QString& tip, int x )
    {
        auto b = tool ( glyph, id, tip, 30 );
        b->setParent ( this );
        b->move ( x + 10, 8 );
        b->setIconSize ( QSize ( 17, 17 ) );
        return b;
    };
    connect ( add ( Glyph::Close, "exifClose", "关闭", 0 ), &QToolButton::clicked, this, &InfoOverlay::dismiss );
    connect (
        add ( Glyph::Copy, "exifCopy", "复制图片 / EXIF 信息", 43 ),
        &QToolButton::clicked,
        this,
        &InfoOverlay::copy
    );
    connect (
        add ( Glyph::Text, "exifDetails", "显示元数据", 84 ),
        &QToolButton::clicked,
        this,
        &InfoOverlay::details
    );
    promptButton = new QPushButton ( "生成提示词", this );
    promptButton->setObjectName ( "exifPrompts" );
    promptButton->setToolTip ( "查看生成提示词" );
    promptButton->setGeometry ( 132, 8, 103, 30 );
    promptButton->setCursor ( Qt::PointingHandCursor );
    promptButton->setStyleSheet ( "QPushButton{font-size:13px;color:palette(link);padding:0 8px;}" );
    connect ( promptButton, &QPushButton::clicked, this, &InfoOverlay::prompts );
    promptButton->hide ();
}
void InfoOverlay::updateData ( const Entry& entry, const Photo& photo, int index, int total )
{
    auto size  = photo.image.size ();
    auto space = photo.image.isGrayscale ()     ? QString ( "Gray" )
               : photo.image.hasAlphaChannel () ? QString ( "RGBA" )
                                                : QString ( "RGB" );
    auto bits  = photo.image.depth () >= 64 ? 16 : 8;
    auto bytes = displaySize ( entry.bytes );
    lines = {
        QString ( "文件名: %1 [%2/%3]" ).arg ( entry.label () ).arg ( index + 1 ).arg ( total ),
        QString ( "图片大小: %1" ).arg ( bytes ),
        QString ( "修改日期: %1" ).arg ( entry.modified.toString ( "yyyy/M/d HH:mm:ss" ) ),
        QString ( "图片信息: %1 × %2   %3   %4 %5 位" )
            .arg ( size.width () )
            .arg ( size.height () )
            .arg ( photo.format, space )
            .arg ( bits )
    };
    for ( const auto& item : photo.meta )
        lines.append ( item.first + ": " + item.second );
    const bool generated = !photo.prompts.empty ();
    promptButton->setVisible ( generated );
    if ( generated )
        lines.append ( "生成信息: " + photo.prompts.source );
    int width = 286;
    for ( const auto& line : std::as_const ( lines ) )
    {
        auto split = line.indexOf ( ": " );
        auto keyWidth = qMax ( 68, fontMetrics ().horizontalAdvance ( line.left ( split ) ) + 8 );
        width = qMax ( width, keyWidth + fontMetrics ().horizontalAdvance ( line.mid ( split + 2 ) ) + 32 );
    }
    resize ( qMin ( width, qMin ( 430, parentWidget ()->width () - 28 ) ), 58 + 24 * int ( lines.size () ) );
    setAccessibleName ( lines.join ( "\n" ) );
    update ();
}
void InfoOverlay::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::TextAntialiasing );
    QColor surface = colors ().panel;
    surface.setAlpha ( 249 );
    p.setPen ( colors ().outline );
    p.setBrush ( surface );
    p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 12, 12 );
    p.drawLine ( 14, 45, width () - 14, 45 );
    for ( int i = 0; i < lines.size (); ++i )
    {
        const auto& text = lines[ i ];
        const auto split = text.indexOf ( ": " );
        const auto key = text.left ( split );
        const int labelWidth = qMin ( width () / 3, qMax ( 68, fontMetrics ().horizontalAdvance ( key ) + 8 ) );
        const QRect row ( 15, 48 + i * 24, width () - 30, 24 );
        p.setPen ( colors ().muted );
        p.drawText ( row, Qt::AlignVCenter, fontMetrics ().elidedText ( key, Qt::ElideRight, labelWidth - 5 ) );
        p.setPen ( colors ().text );
        const auto value = row.adjusted ( labelWidth, 0, 0, 0 );
        p.drawText ( value, Qt::AlignVCenter, fontMetrics ().elidedText ( text.mid ( split + 2 ), Qt::ElideMiddle, value.width () ) );
    }
}
class Histogram final : public QWidget
{
    AvHistogram bins{};

public:
    explicit Histogram ( QWidget* parent = nullptr )
        : QWidget ( parent )
    {
        setAccessibleName ( "RGB 直方图" );
        setToolTip ( "RGB 直方图 · 横轴从暗部到亮部" );
        setFixedHeight ( 84 );
    }
    void set ( const QImage& image )
    {
        bins = histogram ( image );
        update ();
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( "#101318" ) );
        p.drawRoundedRect ( rect (), 6, 6 );
        p.setPen ( QPen ( QColor ( "#262d36" ), 1 ) );
        for ( int x = 1; x <= 3; ++x )
            p.drawLine ( x * width () / 4, 6, x * width () / 4, height () - 6 );
        p.drawLine ( 6, height () / 2, width () - 6, height () / 2 );
        double peak = 1;
        for ( auto& ch : bins.bins )
            for ( auto n : ch )
                peak = std::max ( peak, std::sqrt ( double ( n ) ) );
        const QColor colors[]{
            QColor ( 243, 72, 79, 142 ),
            QColor ( 62, 226, 160, 142 ),
            QColor ( 80, 143, 252, 147 )
        };
        p.setCompositionMode ( QPainter::CompositionMode_Plus );
        for ( int c = 0; c < 3; ++c )
        {
            QPainterPath plot;
            plot.moveTo ( 5, height () - 5 );
            for ( int i = 0; i < 256; ++i )
            {
                plot.lineTo (
                    5 + ( width () - 10 ) * i / 255.,
                    height () - 5 - std::sqrt ( double ( bins.bins[ c ][ i ] ) ) / peak * ( height () - 11 )
                );
            }
            plot.lineTo ( width () - 5, height () - 5 );
            p.fillPath ( plot, colors[ c ] );
        }
    }
};
namespace
{
QWidget* scrollPanel ( QWidget* content )
{
    auto area = new QScrollArea;
    area->setWidgetResizable ( true );
    area->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    area->setWidget ( content );
    return area;
}
QLabel* section ( const QString& text )
{
    return label ( text, "font-weight:600; color:palette(text); padding-top:4px;" );
}
} // namespace
Panel::Panel ( QWidget* parent )
    : QWidget ( parent )
{
    setObjectName ( "inspector" );
    setAttribute ( Qt::WA_StyledBackground );
    setStyleSheet ( "#inspector{background:palette(window);border-left:1px solid palette(mid);}" );
    setFixedWidth ( 288 );
    auto l = new QVBoxLayout ( this );
    l->setContentsMargins ( 0, 7, 0, 0 );
    l->setSpacing ( 6 );
    auto heading = new QHBoxLayout;
    heading->setContentsMargins ( 17, 0, 12, 0 );
    title      = label ( "图像信息", "font-size:16px;font-weight:600;" );
    auto close = tool ( Glyph::Close, "panelClose", "关闭面板", 31 );
    connect ( close, &QToolButton::clicked, this, &Panel::dismiss );
    heading->addWidget ( title );
    heading->addStretch ();
    heading->addWidget ( close );
    l->addLayout ( heading );
    l->addWidget ( divider ( true ) );
    stack = new QStackedWidget;
    stack->addWidget ( scrollPanel ( buildInfo () ) );
    stack->addWidget ( scrollPanel ( buildEffects () ) );
    l->addWidget ( stack, 1 );
}
QWidget* Panel::buildInfo ()
{
    auto widget = new QWidget;
    auto l      = new QVBoxLayout ( widget );
    l->setContentsMargins ( 16, 8, 16, 17 );
    l->setSpacing ( 12 );
    name = label ( "", "font-size:15px;font-weight:600;color:palette(text)" );
    name->setTextInteractionFlags ( Qt::TextSelectableByMouse );
    name->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
    levels = new Histogram;
    l->addWidget ( name );
    l->addWidget ( levels );
    rows = new QVBoxLayout;
    rows->setSpacing ( 9 );
    l->addLayout ( rows );
    auto copy = new QPushButton ( icon ( Glyph::Copy ), "复制图片信息" );
    copy->setObjectName ( "copyDetails" );
    copy->setCursor ( Qt::PointingHandCursor );
    connect ( copy, &QPushButton::clicked, this, &Panel::copy );
    l->addSpacing ( 3 );
    l->addWidget ( copy );
    l->addStretch ();
    return widget;
}
QWidget* Panel::buildEffects ()
{
    auto widget = new QWidget;
    auto l      = new QVBoxLayout ( widget );
    l->setContentsMargins ( 16, 8, 16, 17 );
    l->setSpacing ( 9 );
    l->addWidget ( label ( "调整只影响预览，另存后生效。", "font-size:12px; color:palette(shadow)" ) );
    l->addWidget ( section ( "明暗与色彩" ) );
    const QStringList names{ "亮度", "对比度", "饱和度", "伽玛" };
    const QStringList ids{ "brightness", "contrast", "saturation", "gamma" };
    for ( int i = 0; i < 4; ++i )
    {
        auto row     = new QHBoxLayout;
        auto caption = label ( names[ i ] );
        caption->setFixedWidth ( 48 );
        auto s = sliders[ i ] = new QSlider ( Qt::Horizontal );
        s->setRange ( i == 3 ? 20 : -100, i == 3 ? 300 : 100 );
        s->setMinimumHeight ( 24 );
        s->setAccessibleName ( names[ i ] );
        s->setObjectName ( ids[ i ] );
        auto v = values[ i ] = label ( "0", "color:palette(shadow)" );
        v->setAlignment ( Qt::AlignRight | Qt::AlignVCenter );
        v->setFixedWidth ( 38 );
        connect (
            s,
            &QSlider::valueChanged,
            this,
            [ this ]
            {
                edited ();
            }
        );
        row->addWidget ( caption );
        row->addWidget ( s, 1 );
        row->addWidget ( v );
        l->addLayout ( row );
    }
    channel = new Combo;
    channel->setObjectName ( "channel" );
    channel->setAccessibleName ( "显示通道" );
    channel->addItems ( { "全部通道 · RGB", "红色通道 · R", "绿色通道 · G", "蓝色通道 · B", "透明度 · A" } );
    connect (
        channel,
        &QComboBox::currentIndexChanged,
        this,
        [ this ]
        {
            edited ();
        }
    );
    l->addWidget ( channel );
    l->addSpacing ( 4 );
    l->addWidget ( divider ( true ) );
    l->addWidget ( section ( "图像效果" ) );
    const QStringList flagsText{ "灰度", "负片", "棕褐色", "水平翻转", "垂直翻转" };
    auto              opts = new QGridLayout;
    opts->setVerticalSpacing ( 10 );
    for ( int i = 0; i < 5; ++i )
    {
        auto checkbox = flags[ i ] = new QCheckBox ( flagsText[ i ] );
        checkbox->setObjectName ( QString ( "effect%1" ).arg ( i ) );
        checkbox->setCursor ( Qt::PointingHandCursor );
        connect (
            checkbox,
            &QCheckBox::toggled,
            this,
            [ this ]
            {
                edited ();
            }
        );
        opts->addWidget ( checkbox, i / 2, i % 2 );
    }
    l->addLayout ( opts );
    l->addSpacing ( 6 );
    l->addWidget ( divider ( true ) );
    l->addSpacing ( 3 );
    auto buttons = new QHBoxLayout;
    auto select  = new QPushButton ( icon ( Glyph::Crop ), "裁剪" );
    select->setObjectName ( "startCrop" );
    auto reset = new QPushButton ( icon ( Glyph::Reset ), "重置" );
    reset->setObjectName ( "resetEffects" );
    for ( auto b : { select, reset } )
    {
        b->setCursor ( Qt::PointingHandCursor );
        buttons->addWidget ( b );
    }
    connect ( select, &QPushButton::clicked, this, &Panel::crop );
    connect ( reset, &QPushButton::clicked, this, &Panel::reset );
    l->addLayout ( buttons );
    auto save = new QPushButton ( icon ( Glyph::Save, Qt::white ), "另存为…" );
    save->setObjectName ( "saveCopy" );
    save->setProperty ( "primary", true );
    save->setCursor ( Qt::PointingHandCursor );
    connect ( save, &QPushButton::clicked, this, &Panel::save );
    l->addWidget ( save );
    l->addStretch ();
    setEffects ( {} );
    return widget;
}
void Panel::select ( int page )
{
    stack->setCurrentIndex ( page );
    title->setText ( page ? "调整图像" : "图像信息" );
}
int Panel::page () const
{
    return stack->currentIndex ();
}
void Panel::edited ()
{
    auto& tone = effects.tone;
    if ( !syncing )
    {
        tone.light      = sliders[ 0 ]->value ();
        tone.contrast   = sliders[ 1 ]->value ();
        tone.saturation = sliders[ 2 ]->value ();
        tone.gamma      = sliders[ 3 ]->value ();
        tone.channel    = channel->currentIndex ();
        tone.grayscale  = flags[ 0 ]->isChecked ();
        tone.negative   = flags[ 1 ]->isChecked ();
        tone.sepia      = flags[ 2 ]->isChecked ();
        effects.mirror  = flags[ 3 ]->isChecked ();
        effects.flip    = flags[ 4 ]->isChecked ();
    }
    for ( int i = 0; i < 3; ++i )
        values[ i ]->setText ( QString::number ( sliders[ i ]->value () ) );
    values[ 3 ]->setText ( QString::number ( sliders[ 3 ]->value () / 100., 'f', 2 ) );
    if ( !syncing )
        emit modify ( effects );
}
void Panel::setEffects ( const Effects& value )
{
    syncing        = true;
    effects        = value;
    auto tone      = value.tone;
    int  numbers[] = { tone.light, tone.contrast, tone.saturation, tone.gamma };
    bool checked[] = { bool ( tone.grayscale ), bool ( tone.negative ), bool ( tone.sepia ), value.mirror, value.flip };
    for ( int i = 0; i < 4; ++i )
        sliders[ i ]->setValue ( numbers[ i ] );
    channel->setCurrentIndex ( tone.channel );
    for ( int i = 0; i < 5; ++i )
        flags[ i ]->setChecked ( checked[ i ] );
    edited ();
    syncing = false;
}
void Panel::setInfo ( const Entry& entry, const Photo& photo, const QImage& image )
{
    name->setText ( name->fontMetrics ().elidedText ( entry.label (), Qt::ElideMiddle, 249 ) );
    name->setToolTip ( entry.location () );
    levels->set ( image );
    summary = entry.location () + "\n";
    while ( auto item = rows->takeAt ( 0 ) )
    {
        delete item->widget ();
        delete item;
    }
    const auto size = photo.image.size ();
    auto       row  = [ & ] ( const QString& caption, const QString& value )
    {
        if ( value.isEmpty () )
            return;
        auto widget = new QWidget;
        auto l      = new QHBoxLayout ( widget );
        l->setContentsMargins ( 0, 0, 0, 0 );
        l->setSpacing ( 7 );
        auto tag = label ( caption, "color:palette(shadow); font-size:13px;" );
        tag->setFixedWidth ( 65 );
        auto text = label ( value, "color:palette(text); font-size:13px;" );
        text->setTextInteractionFlags ( Qt::TextSelectableByMouse );
        text->setAlignment ( Qt::AlignRight | Qt::AlignVCenter );
        text->setToolTip ( value );
        text->setText ( text->fontMetrics ().elidedText ( value, Qt::ElideMiddle, 173 ) );
        text->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
        l->addWidget ( tag );
        l->addWidget ( text, 1 );
        rows->addWidget ( widget );
        summary += caption + "    " + value + "\n";
    };
    rows->addWidget ( section ( "文件" ) );
    row ( "格式", photo.format );
    row ( "像素", QString ( "%1 × %2" ).arg ( size.width () ).arg ( size.height () ) );
    row ( "大小", displaySize ( entry.bytes ) );
    row ( "位深", QString ( "%1 位 / 像素" ).arg ( photo.image.depth () ) );
    row ( "色彩空间", photo.profile.isEmpty () ? "未标记" : photo.profile );
    row ( "修改时间", entry.modified.toString ( "yyyy-MM-dd HH:mm:ss" ) );
    if ( photo.frames > 1 )
        row ( photo.animated ? "动画" : "页数", QString::number ( photo.frames ) + ( photo.animated ? " 帧" : " 页" ) );
    if ( entry.inArchive () )
        row ( "压缩包", QFileInfo ( entry.path ).fileName () );
    row ( "位置", entry.location () );
    if ( !photo.prompts.empty () )
    {
        rows->addWidget ( section ( "生成信息" ) );
        row ( "来源", photo.prompts.source );
        auto prompts = new QPushButton ( icon ( Glyph::Text ), "查看生成提示词" );
        prompts->setObjectName ( "viewPrompts" );
        prompts->setCursor ( Qt::PointingHandCursor );
        connect ( prompts, &QPushButton::clicked, this, &Panel::prompts );
        rows->addWidget ( prompts );
    }
    if ( !photo.meta.isEmpty () )
    {
        rows->addWidget ( section ( "拍摄信息" ) );
        for ( const auto& field : photo.meta )
            row ( field.first, field.second );
    }
}
} // namespace view
