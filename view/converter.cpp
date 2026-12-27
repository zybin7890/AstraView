#include "converter.h"

#include "design.h"

#include <algorithm>
#include <cmath>
#include <QActionGroup>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyleOptionFrame>
#include <QtConcurrentRun>
#include <QTextDocument>
#include <QThread>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace view
{
namespace
{
enum class Destination
{
    Custom,
    Original,
    Subfolder,
    Pictures
};
const QList<QSize> defaultSizes =
    { { 640, 480 }, { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1080, 1080 }, { 1080, 1920 } };
QString sizeLabel ( QSize size )
{
    return QString ( "%1 × %2" ).arg ( size.width () ).arg ( size.height () );
}
QString transferSize ( qint64 bytes )
{
    return QLocale::c ().formattedDataSize ( bytes, bytes >= 1024 * 1024 ? 2 : 1, QLocale::DataSizeTraditionalFormat );
}
QStringList droppedFiles ( const QMimeData* mime )
{
    QStringList paths;
    for ( const auto& url : mime->urls () )
    {
        if ( !url.isLocalFile () )
            continue;
        const auto file = url.toLocalFile ();
        if ( ( supported ( file ) || archiveFile ( file ) ) && QFileInfo ( file ).isFile () )
            paths.append ( file );
    }
    return paths;
}
QPushButton* button ( const QString& text, const QString& id )
{
    auto b = new QPushButton ( text );
    b->setObjectName ( id );
    b->setCursor ( Qt::PointingHandCursor );
    b->setAutoDefault ( false );
    return b;
}
QToolButton* optionButton ( Glyph glyph, const QString& name, const QString& tip )
{
    auto control = tool ( glyph, name, tip, 22 );
    control->setIconSize ( { 16, 16 } );
    auto menu = new QMenu ( control );
    menu->setObjectName ( name + "Menu" );
    control->setMenu ( menu );
    control->setPopupMode ( QToolButton::InstantPopup );
    return control;
}
void menuHeading ( QMenu* menu, const QString& title )
{
    auto heading = new QWidgetAction ( menu );
    heading->setDefaultWidget ( label ( title, "color:#a8c8e0;font-size:12px;font-weight:600;padding:5px 10px;" ) );
    heading->setEnabled ( false );
    menu->addAction ( heading );
}
QActionGroup* choices ( QMenu* menu, const QString& title, const QList<QPair<QString, int>>& items )
{
    menuHeading ( menu, title );
    auto group = new QActionGroup ( menu );
    for ( const auto& [ name, value ] : items )
    {
        auto action = menu->addAction ( name );
        action->setData ( value );
        action->setCheckable ( true );
        group->addAction ( action );
    }
    group->actions ().first ()->setChecked ( true );
    return group;
}
QSpinBox* pixels ( const QString& name, const QString& code, int size )
{
    auto field = new Stepper;
    field->setAccessibleName ( name );
    field->setRange ( 1, 65535 );
    field->setValue ( size );
    field->setPrefix ( code + "   " );
    field->setFixedHeight ( 28 );
    return field;
}
// Keep the actual path in the line edit for copying, accessibility and tooltips.
class OutputPath final : public QLineEdit
{
protected:
    void paintEvent ( QPaintEvent* event ) override
    {
        QStyleOptionFrame frame;
        initStyleOption ( &frame );
        const auto area =
            style ()->subElementRect ( QStyle::SE_LineEditContents, &frame, this ).adjusted ( 2, 0, -2, 0 );
        if ( hasFocus () || hasSelectedText () || fontMetrics ().horizontalAdvance ( text () ) <= area.width () )
            return QLineEdit::paintEvent ( event );
        QPainter painter ( this );
        style ()->drawPrimitive ( QStyle::PE_PanelLineEdit, &frame, &painter, this );
        painter.setPen ( palette ().color ( QPalette::Text ) );
        painter.drawText (
            area,
            Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
            fontMetrics ().elidedText ( text (), Qt::ElideMiddle, area.width () )
        );
    }
};
QVBoxLayout* group ( QVBoxLayout* layout, const QString& title, QPushButton* jump = nullptr )
{
    QWidget* h = jump;
    if ( jump )
        jump->setText ( title );
    else
        h = label ( title, "font-size:12px;color:white;font-weight:600;padding-left:6px;" );
    h->setFixedHeight ( 20 );
    layout->addWidget ( h );
    auto box = new QFrame;
    box->setObjectName ( "convertOptions" );
    auto l = new QVBoxLayout ( box );
    l->setContentsMargins ( 12, 5, 12, 5 );
    l->setSpacing ( 2 );
    layout->addWidget ( box );
    return l;
}
} // namespace
class PreviewCanvas final : public QWidget
{
    Preview      content;
    QString      source;
    QPixmap      pattern;
    QFrame*      description;
    QLabel *     title, *details, *zoomText;
    QHBoxLayout *heading, *fitRow;
    QWidget*     bottom;
    QCheckBox*   fit;
    double       zoom = 1;
    QPointF      offset, down;
    bool         dragging = false, compact = false;
    QRectF       imageArea () const
    {
        const int top = compact ? description->geometry ().bottom () + 7 : 0;
        return QRectF ( 0, top, width (), qMax ( 1, height () - top ) );
    }
    double scale () const
    {
        if ( !fit->isChecked () || content.pixels.isEmpty () )
            return zoom;
        const auto area = imageArea ();
        return qMin ( area.width () / content.pixels.width (), area.height () / content.pixels.height () );
    }
    void describe ()
    {
        const auto dimensions = QString ( "%1 × %2" ).arg ( content.pixels.width () ).arg ( content.pixels.height () );
        const auto bytes      = content.bytes < 0 ? QString ( "转换后可见" ) : transferSize ( content.bytes );
        QString    text       = content.error;
        if ( text.isEmpty () && content.image.isNull () )
            text = "正在生成预览…";
        const auto fm              = details->fontMetrics ();
        const auto descriptionText = [ & ] ( const QString& name )
        {
            return QString ( "像素大小：%1\n文件名\n  %2\n文件大小：%3" ).arg ( dimensions, name, bytes );
        };
        const auto full = text.isEmpty () ? descriptionText ( content.filename ) : text;
        setAccessibleDescription ( full );
        details->setToolTip ( Qt::convertFromPlainText ( full ) );
        title->setText ( compact && text.isEmpty () ? "预览   " + dimensions : "预览" );
        if ( compact )
        {
            const int space = description->width () - 24;
            if ( text.isEmpty () )
            {
                const auto suffix = "    " + bytes;
                text = fm.elidedText ( content.filename, Qt::ElideMiddle, space - fm.horizontalAdvance ( suffix ) )
                     + suffix;
            }
            else
                text = fm.elidedText ( text.simplified (), Qt::ElideRight, space );
            details->setTextFormat ( Qt::PlainText );
            details->setText ( text );
        }
        else
        {
            const auto name = fm.elidedText ( content.filename, Qt::ElideMiddle, 260 );
            if ( text.isEmpty () )
                text = descriptionText ( name );
            details->setTextFormat ( Qt::RichText );
            details->setText (
                "<div style='line-height:20px;white-space:pre-wrap'>" + text.toHtmlEscaped ().replace ( "\n", "<br>" )
                + "</div>"
            );
        }
    }
    void place ()
    {
        auto size = QSizeF ( content.pixels ) * scale ();
        // Leave part of the image in reach, even after resizing the dialog.
        const auto bound = [] ( double value, double viewport, double extent )
        {
            const double limit = ( viewport + extent ) * .5 - qMin ( 32., extent );
            return qBound ( -limit, value, limit );
        };
        if ( !content.image.isNull () )
        {
            const auto area = imageArea ();
            offset          = {
                bound ( offset.x (), area.width (), size.width () ),
                bound ( offset.y (), area.height (), size.height () )
            };
        }
        const int percent = qRound ( scale () * 100 );
        zoomText->setText (
            percent == 100 || content.image.isNull () ? QString () : QString ( "%1%" ).arg ( percent )
        );
        update ();
    }

public:
    explicit PreviewCanvas ( QWidget* parent = nullptr )
        : QWidget ( parent )
        , pattern ( 12, 10 )
    {
        setObjectName ( "convertPreview" );
        setAccessibleName ( "转换预览" );
        setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
        setMinimumSize ( 200, 145 );
        pattern.fill ( QColor ( "#393939" ) );
        QPainter p ( &pattern );
        p.fillRect ( 0, 0, 6, 5, QColor ( "#313131" ) );
        p.fillRect ( 6, 5, 6, 5, QColor ( "#313131" ) );
        description = new QFrame ( this );
        description->setObjectName ( "previewDetails" );
        description->setStyleSheet (
            "#previewDetails{border:1px solid #676767; background:#2c2c2c; border-radius:12px;}"
        );
        auto l = new QVBoxLayout ( description );
        l->setContentsMargins ( 7, 8, 7, 9 );
        l->setSpacing ( 6 );
        heading = new QHBoxLayout;
        heading->setSpacing ( 10 );
        title = label ( "预览", "font-size:12px;font-weight:600;" );
        heading->addWidget ( title );
        heading->addStretch ();
        zoomText = label ( "", "font-size:12px;color:#c5c5c5;" );
        zoomText->setObjectName ( "previewZoom" );
        heading->addWidget ( zoomText );
        l->addLayout ( heading );
        auto body = new QVBoxLayout;
        body->setSpacing ( 2 );
        auto line = divider ( true );
        line->setStyleSheet ( "background:#888888" );
        body->addWidget ( line );
        details = label ( "正在生成预览…", "font-size:12px;color:#fff;" );
        details->setTextFormat ( Qt::RichText );
        details->setAlignment ( Qt::AlignTop | Qt::AlignLeft );
        details->setTextInteractionFlags ( Qt::TextSelectableByMouse );
        details->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Expanding );
        body->addWidget ( details, 1 );
        l->addLayout ( body, 1 );
        bottom = divider ( true );
        bottom->setStyleSheet ( "background:#888888" );
        l->addWidget ( bottom );
        fitRow = new QHBoxLayout;
        fitRow->addStretch ();
        fit = new QCheckBox ( "适合窗口大小" );
        fit->setObjectName ( "previewFit" );
        fit->setCursor ( Qt::PointingHandCursor );
        fitRow->addWidget ( fit );
        l->addLayout ( fitRow );
        connect (
            fit,
            &QCheckBox::toggled,
            this,
            [ this ]
            {
                offset = {};
                zoom   = 1;
                place ();
            }
        );
    }
    void populate ( const Preview& data, const QString& key = {} )
    {
        if ( source != key || data.pixels != content.pixels )
        {
            offset = {};
            zoom   = 1;
        }
        source  = key;
        content = data;
        describe ();
        place ();
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.drawTiledPixmap ( rect (), pattern );
        if ( content.image.isNull () )
            return;
        p.setRenderHint ( QPainter::SmoothPixmapTransform );
        QSizeF     output   = QSizeF ( content.pixels ) * scale ();
        const auto viewport = imageArea ();
        p.setClipRect ( viewport );
        QRectF area ( QPointF ( 0, 0 ), output );
        area.moveCenter ( viewport.center () + offset );
        p.drawImage ( area, content.image );
    }
    void resizeEvent ( QResizeEvent* ) override
    {
        // When the floating card would cover much of the photo, keep the
        // same details in a separate strip above the usable preview.
        const bool small = width () < 960 || height () < 510;
        if ( compact != small )
        {
            compact = small;
            ( compact ? fitRow : heading )->removeWidget ( fit );
            ( compact ? heading : fitRow )->addWidget ( fit );
            bottom->setVisible ( !compact );
            description->layout ()->setSpacing ( compact ? 4 : 6 );
        }
        const int w = compact ? width () - 16 : 298;
        description->setGeometry ( width () - w - ( compact ? 8 : 7 ), 6, w, compact ? 66 : 198 );
        describe ();
        place ();
    }
    void mousePressEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton && !content.image.isNull () )
        {
            dragging = true;
            down     = e->position ();
            setCursor ( Qt::ClosedHandCursor );
        }
    }
    void mouseMoveEvent ( QMouseEvent* e ) override
    {
        if ( dragging )
        {
            offset += e->position () - down;
            down = e->position ();
            place ();
        }
    }
    void mouseReleaseEvent ( QMouseEvent* ) override
    {
        dragging = false;
        unsetCursor ();
    }
    void mouseDoubleClickEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton )
            fit->toggle ();
    }
    void wheelEvent ( QWheelEvent* e ) override
    {
        if ( content.image.isNull () || !e->angleDelta ().y () )
        {
            e->ignore ();
            return;
        }
        const auto     before = scale ();
        const auto     target = qBound ( .001, before * std::pow ( 1.15, e->angleDelta ().y () / 120. ), 32. );
        auto           point  = e->position () - imageArea ().center ();
        QSignalBlocker guard ( fit );
        fit->setChecked ( false );
        offset = point - ( point - offset ) * ( target / before );
        zoom   = target;
        place ();
        e->accept ();
    }
};
Converter::Converter (
    QWidget*            owner,
    const QList<Entry>& items,
    int                 current,
    const Effects&      value,
    bool                manage,
    QSettings*          settings
)
    : QDialog ( owner )
    , effects ( value )
    , color ( manage )
{
    setObjectName ( "converter" );
    setWindowTitle ( "图片转换" );
    setAcceptDrops ( true );
    setWindowFlags ( Qt::Dialog | Qt::WindowTitleHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint );
    setMinimumSize ( 655, 345 );
    resize ( QSize ( 1488, 865 ).boundedTo ( screen ()->availableGeometry ().size () - QSize ( 18, 65 ) ) );
    darkTitleBar ( this );
    setStyleSheet ( R"(
        #converter {background:#252525;}
        QLabel,QCheckBox,QRadioButton {font-size:12px;color:#f5f5f5;}
        #sidebar {background:#252525;border-right:1px solid #464646;}
        #form {background:#252525;}
        #convertOptions {background:#2c2c2c;border-radius:10px;}
        QTreeWidget {background:#1a1a1a; color:#eee;border:1px solid #555;border-radius:6px; font-size:12px;outline:none;}
        QTreeWidget::item {height:20px;padding:0 3px;}
        QTreeWidget::item:selected {background:#333;color:white;}
        QHeaderView::section {background:#212121;border:0;border-bottom:1px solid #444;border-right:1px solid #444;color:#ccc;padding:1px 3px;font-size:12px;}
        QLineEdit,QSpinBox,QComboBox {background:#353535;border:1px solid #3c3c3c;border-radius:6px;padding:3px 7px;min-height:18px;font-size:12px;color:white;}
        QLineEdit:focus,QSpinBox:focus,QComboBox:focus {border-color:#278fe7;}
        QSpinBox:disabled,QComboBox:disabled {color:#888;}
        QCheckBox::indicator,QRadioButton::indicator {width:13px;height:13px;}
        QCheckBox,QRadioButton{spacing:7px;}
        QCheckBox:disabled {color:#999;}
        QScrollArea{background:#252525;}
        QScrollBar:vertical {width:8px;}
        QScrollBar::handle:vertical {background:#626262;border-radius:3px;}
        QPushButton {font-size:12px; background:#353535; border:none; border-radius:6px;padding:4px 10px; min-height:14px;}
        QPushButton:hover {background:#444;}
        QPushButton:focus {border:1px solid #58a9e7;}
        QPushButton#jumpToOutput {background:transparent;text-align:left;padding:0 0 0 6px;color:white;font-weight:600;}
        QPushButton#jumpToOutput:hover {background:#353535;}
        QPushButton#convertStart {background:#0077d4;color:white;}
        QPushButton#convertStart:hover {background:#1389eb;}
        QPushButton#convertStart, QPushButton#closeConverter, QPushButton#showOutput {min-height:30px;padding:4px 11px;}
        QToolButton {background:transparent;border:none;border-radius:5px;padding:0;}
        QToolButton:hover, QToolButton:pressed {background:#424242;}
        QToolButton:focus {border:1px solid #729bc0;}
        QPushButton:disabled {background:#2a2a2a;color:#777;}
    )" );
    auto layout = new QHBoxLayout ( this );
    layout->setContentsMargins ( 0, 0, 0, 0 );
    layout->setSpacing ( 0 );
    inputs = new QWidget;
    inputs->setObjectName ( "sidebar" );
    inputs->setFixedWidth ( 351 );
    auto left = new QVBoxLayout ( inputs );
    left->setContentsMargins ( 9, 7, 0, 0 );
    left->setSpacing ( 6 );
    layout->addWidget ( inputs );
    auto title = new QHBoxLayout;
    title->addWidget ( label ( "文件列表", "font-size:13px;color:white;" ) );
    title->addStretch ();
    count = label ( "", "font-size:12px;color:#bcbcbc;" );
    title->addWidget ( count );
    title->addSpacing ( 12 );
    left->addLayout ( title );
    auto listRow = new QHBoxLayout;
    listRow->setContentsMargins ( 0, 3, 8, 0 );
    list = new QTreeWidget;
    list->setObjectName ( "files" );
    list->setHeaderLabels ( { "文件", "尺寸" } );
    list->setRootIsDecorated ( false );
    list->setUniformRowHeights ( true );
    list->setMinimumHeight ( 95 );
    list->setMaximumHeight ( 200 );
    list->setSizePolicy ( QSizePolicy::Preferred, QSizePolicy::Expanding );
    list->setSelectionMode ( QAbstractItemView::ExtendedSelection );
    list->header ()->setStretchLastSection ( false );
    list->header ()->setSectionResizeMode ( 0, QHeaderView::Stretch );
    list->setColumnWidth ( 1, 112 );
    list->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    list->setTextElideMode ( Qt::ElideMiddle );
    list->setAccessibleName ( "勾选要转换的图片" );
    list->setToolTip ( "可将图片或压缩包拖到窗口中。按 Delete 从列表移除选中项。" );
    listRow->addWidget ( list );
    left->addLayout ( listRow, 3 );
    auto select = new QHBoxLayout;
    select->setContentsMargins ( 0, 0, 8, 3 );
    select->setSpacing ( 5 );
    auto all       = button ( "全选", "all" );
    auto off       = button ( "全不选", "none" );
    auto remove    = button ( "", "remove" );
    auto addButton = button ( "", "browse" );
    remove->setIcon ( icon ( Glyph::Minus ) );
    addButton->setIcon ( icon ( Glyph::Plus ) );
    remove->setAccessibleName ( "从列表移除选中项" );
    remove->setToolTip ( remove->accessibleName () );
    addButton->setAccessibleName ( "添加图片或压缩包" );
    addButton->setToolTip ( addButton->accessibleName () );
    for ( auto b : { remove, addButton } )
    {
        b->setFixedSize ( 21, 21 );
        b->setIconSize ( { 17, 17 } );
        b->setStyleSheet ( "padding:0;min-height:21px;" );
    }
    select->addWidget ( all );
    select->addWidget ( off );
    select->addStretch ();
    select->addWidget ( remove );
    select->addWidget ( addButton );
    left->addLayout ( select );
    left->addWidget ( label ( "转换设置", "font-size:13px;color:white;padding:3px 0 4px;" ) );
    auto area = new QScrollArea;
    area->setWidgetResizable ( true );
    area->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    auto form = new QWidget;
    form->setObjectName ( "form" );
    auto fields = new QVBoxLayout ( form );
    fields->setContentsMargins ( 0, 0, 4, 18 );
    fields->setSpacing ( 5 );
    area->setWidget ( form );
    left->addWidget ( area, 8 );
    auto angle = group ( fields, "旋转" );
    angle->setContentsMargins ( 10, 3, 10, 3 );
    rotation = new QButtonGroup ( this );
    const QStringList angles{ "不旋转", "逆时针旋转 90°", "顺时针旋转 90°", "旋转 180°", "根据 EXIF 信息自动旋转" };
    for ( int i = 0; i < angles.size (); ++i )
    {
        auto radio = new QRadioButton ( angles[ i ] );
        radio->setObjectName ( "rotation" + QString::number ( i ) );
        radio->setFixedHeight ( 26 );
        radio->setCursor ( Qt::PointingHandCursor );
        angle->addWidget ( radio );
        rotation->addButton ( radio, i );
        radio->setChecked ( i == 4 );
    }
    fields->addSpacing ( 13 );
    auto size = group ( fields, "裁剪" );
    size->setContentsMargins ( 12, 16, 10, 16 );
    size->setSpacing ( 9 );
    resizeMode = new Combo;
    resizeMode->setObjectName ( "resizeMode" );
    resizeMode->addItems ( { "不裁剪", "保持原比例", "适合宽度", "适合高度", "居中裁剪", "拉伸", "添加白色填充" } );
    resizeMode->setCurrentIndex ( 1 );
    auto resizeRow = new QHBoxLayout;
    resizeRow->setSpacing ( 3 );
    resizeRow->addWidget ( resizeMode, 1 );
    resizeSettings = optionButton ( Glyph::Sliders, "resizeSettings", "插值算法和锐化" );
    sampling       = choices (
        resizeSettings->menu (),
        "插值算法",
        { { "平滑缩放", 0 }, { "双三次插值", 1 }, { "Lanczos 插值", 2 }, { "最近邻（像素画）", 3 } }
    );
    sharpness = choices (
        resizeSettings->menu (),
        "锐化强度",
        { { "不锐化", 0 }, { "轻微 · 15%", 15 }, { "标准 · 30%", 30 }, { "强烈 · 60%", 60 } }
    );
    resizeRow->addWidget ( resizeSettings );
    size->addLayout ( resizeRow );
    widthField  = pixels ( "宽度", "W", 640 );
    heightField = pixels ( "高度", "H", 480 );
    widthField->setObjectName ( "width" );
    heightField->setObjectName ( "height" );
    auto sizeFields = new QHBoxLayout;
    sizeFields->setSpacing ( 4 );
    sizeFields->addWidget ( widthField, 1 );
    sizeFields->addWidget ( heightField, 1 );
    sizes = optionButton ( Glyph::Down, "sizes", "常用尺寸和交换宽高" );
    sizeFields->addWidget ( sizes );
    size->addLayout ( sizeFields );
    setupSizes ( settings );
    enlarge = new QCheckBox ( "按指定尺寸放大小图像" );
    size->addWidget ( enlarge );
    fields->addSpacing ( 9 );
    auto encoding = group ( fields, "格式设置" );
    encoding->setContentsMargins ( 12, 10, 12, 16 );
    encoding->setSpacing ( 8 );
    format = new Combo;
    format->setObjectName ( "format" );
    format->addItem ( "自动", QString ( "auto" ) );
    for ( auto f : writeFormats () )
        format->addItem ( f == "jpg" ? "JPEG" : f.toUpper (), f );
    quality = new Stepper;
    quality->setObjectName ( "quality" );
    quality->setRange ( 1, 100 );
    quality->setValue ( 80 );
    threads = new Combo;
    threads->setObjectName ( "threads" );
    threads->addItems ( { "自动", "1", "2", "3", "4" } );
    formatSettings  = optionButton ( Glyph::Sliders, "formatSettings", "PNG 和 JPEG 编码选项" );
    auto formatMenu = formatSettings->menu ();
    compression =
        choices ( formatMenu, "PNG 无损压缩", { { "默认", -1 }, { "快速", 20 }, { "平衡", 60 }, { "高压缩", 100 } } );
    menuHeading ( formatMenu, "JPEG 编码" );
    progressive = formatMenu->addAction ( "渐进式显示" );
    progressive->setCheckable ( true );
    optimize = formatMenu->addAction ( "优化编码表" );
    optimize->setCheckable ( true );
    auto option = [ & ] ( QString text, QWidget* widget )
    {
        auto row = new QHBoxLayout;
        auto l   = label ( text + "：" );
        l->setFixedWidth ( 79 );
        widget->setAccessibleName ( text );
        row->addWidget ( l );
        row->addWidget ( widget );
        widget->setFixedWidth ( 121 );
        if ( widget == format )
            row->addWidget ( formatSettings );
        row->addStretch ();
        encoding->addLayout ( row );
    };
    format->addItem ( "浮点 TIFF 原值", QString ( "tiff32f" ) );
    option ( "格式", format );
    option ( "品质", quality );
    option ( "多核", threads );
    auto* floatHint = label ( "仅限浮点 DNG 和未压缩的 32 位浮点 TIFF。\n保留原始数值与方向标记，忽略编辑。" );
    floatHint->setWordWrap ( true );
    floatHint->hide ();
    encoding->addWidget ( floatHint );
    connect (
        format,
        &QComboBox::currentIndexChanged,
        floatHint,
        [ this, floatHint ]
        {
            floatHint->setVisible ( format->currentData ().toString () == "tiff32f" );
        }
    );
    preserveExif = new QCheckBox ( "复制 EXIF 信息" );
    preserveExif->setChecked ( true );
    preserveExif->setToolTip ( "JPEG 和 PNG 保留可用 EXIF，包括源图片可能包含的拍摄位置。" );
    auto keep = new QHBoxLayout;
    keep->addSpacing ( 86 );
    keep->addWidget ( preserveExif );
    encoding->addLayout ( keep );
    adjust = new QCheckBox ( "应用当前图像效果和旋转" );
    adjust->setVisible ( value.active () );
    adjust->setChecked ( value.active () );
    encoding->addWidget ( adjust );
    fields->addSpacing ( 9 );
    auto jump = new QPushButton;
    jump->setObjectName ( "jumpToOutput" );
    jump->setToolTip ( "转到保存位置和文件名设置" );
    jump->setCursor ( Qt::PointingHandCursor );
    jump->setAutoDefault ( false );
    auto output = group ( fields, "输出文件夹", jump );
    output->setSpacing ( 7 );
    output->setContentsMargins ( 10, 10, 10, 10 );
    location = new Combo;
    location->setObjectName ( "destinationMode" );
    location->setAccessibleName ( "保存位置" );
    location->addItems ( { "指定文件夹", "每张原图所在的文件夹", "每张原图旁的子文件夹", "系统图片文件夹" } );
    location->setToolTip ( "压缩包内的图片使用压缩包所在目录。剪贴板图片使用系统图片文件夹。" );
    output->addWidget ( location );
    connect (
        jump,
        &QPushButton::clicked,
        this,
        [ this, area, jump ]
        {
            location->setFocus ( Qt::ShortcutFocusReason );
            area->verticalScrollBar ()->setValue ( jump->y () - 4 );
        }
    );
    auto pathRow = new QHBoxLayout;
    folder       = new QLineEdit;
    folder->setObjectName ( "destination" );
    folder->setAccessibleName ( "输出文件夹" );
    auto choose = button ( "浏览…", "chooseDirectory" );
    pathRow->addWidget ( folder, 1 );
    pathRow->addWidget ( choose );
    output->addLayout ( pathRow );
    subfolder = new QLineEdit ( "AstraView" );
    subfolder->setObjectName ( "outputSubfolder" );
    subfolder->setAccessibleName ( "子文件夹名" );
    subfolder->setPlaceholderText ( "输入一个子文件夹名" );
    subfolder->setMaxLength ( 120 );
    subfolder->hide ();
    output->addWidget ( subfolder );
    output->addWidget ( label ( "文件名前缀" ) );
    prefix = new QLineEdit ( "AstraView_" );
    prefix->setObjectName ( "prefix" );
    prefix->setAccessibleName ( "文件名前缀" );
    prefix->setPlaceholderText ( "不加前缀" );
    prefix->setMaxLength ( 64 );
    output->addWidget ( prefix );
    output->addWidget ( label ( "保存位置预览" ) );
    outputTarget = new OutputPath;
    outputTarget->setObjectName ( "outputPreview" );
    outputTarget->setAccessibleName ( "保存位置预览" );
    outputTarget->setReadOnly ( true );
    output->addWidget ( outputTarget );
    auto hint = label ( "同名自动编号，保留原文件。动画导出首帧。", "font-size:12px;color:#bdbdbd" );
    hint->setWordWrap ( true );
    output->addWidget ( hint );
    fields->addStretch ();
    auto right = new QVBoxLayout;
    right->setContentsMargins ( 0, 0, 0, 0 );
    right->setSpacing ( 0 );
    preview = new PreviewCanvas;
    right->addWidget ( preview, 1 );
    bar = new QProgressBar;
    bar->setTextVisible ( false );
    bar->setFixedHeight ( 4 );
    bar->setValue ( 0 );
    bar->hide ();
    right->addWidget ( bar );
    errors = new QPlainTextEdit;
    errors->setReadOnly ( true );
    errors->setMaximumHeight ( 90 );
    errors->hide ();
    right->addWidget ( errors );
    footer = new QBoxLayout ( QBoxLayout::LeftToRight );
    footer->setContentsMargins ( 12, 10, 12, 12 );
    footer->setSpacing ( 8 );
    summary = label ( "", "color:#c7c7c7" );
    summary->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
    summary->setTextFormat ( Qt::PlainText );
    summary->setObjectName ( "conversionStatus" );
    start = button ( "开始", "convertStart" );
    open  = button ( "打开输出文件夹", "showOutput" );
    open->hide ();
    auto cancel = button ( "关闭", "closeConverter" );
    for ( auto b : { start, cancel, open } )
    {
        b->setMinimumSize ( 50, 38 );
    }
    auto buttons = new QHBoxLayout;
    buttons->setSpacing ( 8 );
    buttons->addStretch ();
    buttons->addWidget ( open );
    buttons->addWidget ( cancel );
    buttons->addWidget ( start );
    footer->addWidget ( summary, 1 );
    footer->addLayout ( buttons );
    right->addLayout ( footer );
    layout->addLayout ( right, 1 );
    int i = 0;
    for ( auto& e : items )
        add ( e, i++ == current );
    if ( current >= 0 && current < items.size () )
        list->setCurrentItem ( list->topLevelItem ( current ) );
    QString base = items.isEmpty () || items.first ().clipboard ()
                     ? QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation )
                     : QFileInfo ( items.first ().path ).absolutePath ();
    if ( base.isEmpty () )
        base = QDir::homePath ();
    folder->setText ( QDir::toNativeSeparators ( QDir ( base ).absoluteFilePath ( "AstraView" ) ) );
    auto toggle = [ this ] ( bool checked )
    {
        QSignalBlocker guard ( list );
        for ( int n = 0; n < list->topLevelItemCount (); ++n )
            list->topLevelItem ( n )->setCheckState ( 0, checked ? Qt::Checked : Qt::Unchecked );
        recount ();
    };
    connect (
        all,
        &QPushButton::clicked,
        this,
        [ toggle ]
        {
            toggle ( true );
        }
    );
    connect (
        off,
        &QPushButton::clicked,
        this,
        [ toggle ]
        {
            toggle ( false );
        }
    );
    connect (
        remove,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            QSignalBlocker guard ( list );
            for ( int i = int ( entries.size () - 1 ); i >= 0; --i )
                if ( list->topLevelItem ( i )->isSelected () )
                {
                    delete list->takeTopLevelItem ( i );
                    entries.removeAt ( i );
                }
            if ( !list->currentItem () && !entries.isEmpty () )
                list->setCurrentItem ( list->topLevelItem ( 0 ) );
            recount ();
            queuePreview ();
        }
    );
    auto erase = new QShortcut ( QKeySequence::Delete, list );
    erase->setContext ( Qt::WidgetWithChildrenShortcut );
    connect ( erase, &QShortcut::activated, remove, &QPushButton::click );
    connect (
        addButton,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            addFiles ( QFileDialog::getOpenFileNames ( this, "添加要转换的图片", {}, dialogFilter () ) );
        }
    );
    connect (
        choose,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            auto dir = QFileDialog::getExistingDirectory ( this, "输出文件夹", folder->text () );
            if ( !dir.isEmpty () )
                folder->setText ( QDir::toNativeSeparators ( dir ) );
        }
    );
    connect (
        location,
        &QComboBox::currentIndexChanged,
        this,
        [ this, choose ] ( int index )
        {
            const auto mode = Destination ( index );
            folder->setVisible ( mode == Destination::Custom );
            choose->setVisible ( mode == Destination::Custom );
            subfolder->setVisible ( mode == Destination::Subfolder );
            updateOutput ();
        }
    );
    for ( auto field : { folder, subfolder } )
        connect ( field, &QLineEdit::textChanged, this, &Converter::updateOutput );
    connect ( list, &QTreeWidget::itemChanged, this, &Converter::recount );
    connect ( list, &QTreeWidget::currentItemChanged, this, &Converter::queuePreview );
    connect ( resizeMode, &QComboBox::currentIndexChanged, this, &Converter::updateFields );
    connect ( format, &QComboBox::currentIndexChanged, this, &Converter::updateFields );
    connect ( resizeSettings->menu (), &QMenu::triggered, this, &Converter::updateFields );
    connect ( formatMenu, &QMenu::triggered, this, &Converter::queuePreview );
    for ( auto n : { widthField, heightField, quality } )
        connect ( n, &QSpinBox::valueChanged, this, &Converter::queuePreview );
    for ( auto flag : { enlarge, preserveExif, adjust } )
        connect ( flag, &QCheckBox::toggled, this, &Converter::queuePreview );
    connect ( rotation, &QButtonGroup::idClicked, this, &Converter::queuePreview );
    connect ( prefix, &QLineEdit::textChanged, this, &Converter::queuePreview );
    connect ( cancel, &QPushButton::clicked, this, &Converter::reject );
    connect (
        open,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            if ( savedFolders.size () == 1 )
                QDesktopServices::openUrl ( QUrl::fromLocalFile ( *savedFolders.constBegin () ) );
        }
    );
    connect (
        start,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            if ( !running )
                begin ();
            else
            {
                token->store ( true );
                start->setEnabled ( false );
                summary->setText ( "正在停止…" );
            }
        }
    );
    delay.setSingleShot ( true );
    delay.setInterval ( 95 );
    connect ( &delay, &QTimer::timeout, this, &Converter::renderPreview );
    recount ();
    updateFields ();
}
Converter::~Converter ()
{
    if ( token )
        token->store ( true );
    if ( previewToken )
        previewToken->store ( true );
}
void Converter::setupSizes ( QSettings* settings )
{
    auto menu = sizes->menu ();
    auto swap = menu->addAction ( "交换宽高" );
    connect (
        swap,
        &QAction::triggered,
        this,
        [ this ]
        {
            const auto previous = widthField->value ();
            widthField->setValue ( heightField->value () );
            heightField->setValue ( previous );
        }
    );
    menu->addSeparator ();
    auto end  = menu->addSeparator ();
    auto edit = menu->addAction ( "编辑预设…" );
    edit->setObjectName ( "editPresets" );
    const auto fill = [ menu, end ] ( const QList<QSize>& values )
    {
        for ( auto action : menu->actions () )
            if ( action->data ().isValid () )
                delete action;
        for ( const auto size : values )
        {
            auto action = new QAction ( sizeLabel ( size ), menu );
            action->setData ( size );
            menu->insertAction ( end, action );
        }
    };
    const QString key = "converter/presetSizes";
    QList<QSize>  presets;
    if ( settings )
    {
        const auto stored = settings->value ( key ).toList ();
        for ( const auto& value : stored )
        {
            const auto size = value.toSize ();
            if ( !size.isEmpty () && size.width () <= 65535 && size.height () <= 65535 && !presets.contains ( size ) )
                presets.append ( size );
        }
    }
    fill ( presets.isEmpty () ? defaultSizes : presets );
    connect (
        menu,
        &QMenu::triggered,
        this,
        [ this ] ( QAction* action )
        {
            const auto size = action->data ().toSize ();
            if ( size.isEmpty () )
                return;
            widthField->setValue ( size.width () );
            heightField->setValue ( size.height () );
        }
    );
    connect (
        edit,
        &QAction::triggered,
        this,
        [ this, settings, key, fill ]
        {
            const auto result = editPresets ();
            if ( result.isEmpty () )
                return;
            fill ( result );
            if ( !settings )
                return;
            if ( result == defaultSizes )
                settings->remove ( key );
            else
            {
                QVariantList stored;
                for ( auto size : result )
                    stored.append ( size );
                settings->setValue ( key, stored );
            }
            settings->sync ();
        }
    );
}
QList<QSize> Converter::editPresets ()
{
    auto    menu = sizes->menu ();
    QDialog dialog ( this );
    dialog.setObjectName ( "presetDialog" );
    dialog.setWindowTitle ( "编辑尺寸预设" );
    dialog.setWindowFlag ( Qt::WindowContextHelpButtonHint, false );
    dialog.resize ( QSize ( 396, 436 ).boundedTo ( screen ()->availableGeometry ().size () - QSize ( 22, 68 ) ) );
    dialog.setStyleSheet ( R"(
            #presetDialog { background:#252525; }
            QListWidget { border:1px solid #414141;background:#1c1c1c;border-radius:8px;outline:none; }
            QListWidget::item { padding:6px 10px; }
            QListWidget::item:hover { background:#303030; }
            QListWidget::item:selected { background:#244d73; color:white; }
            QPushButton { padding:6px 14px;min-height:18px; }
            QPushButton#presetSave { background:#0078d4; }
            QPushButton#presetSave:hover { background:#168aea; }
        )" );
    auto body = new QVBoxLayout ( &dialog );
    body->setContentsMargins ( 16, 14, 16, 14 );
    body->setSpacing ( 10 );
    body->addWidget ( label ( "常用尺寸", "font-size:15px;color:white;font-weight:600" ) );
    auto hint = label ( "选择一行可修改宽高，拖动可排序。", "color:#bebebe" );
    hint->setWordWrap ( true );
    body->addWidget ( hint );
    auto list = new QListWidget;
    list->setObjectName ( "presetList" );
    list->setAccessibleName ( "常用尺寸" );
    list->setDragDropMode ( QAbstractItemView::InternalMove );
    list->setDefaultDropAction ( Qt::MoveAction );
    body->addWidget ( list, 1 );
    auto row    = new QHBoxLayout;
    auto width  = pixels ( "预设宽度", "W", widthField->value () );
    auto height = pixels ( "预设高度", "H", heightField->value () );
    width->setObjectName ( "presetWidth" );
    height->setObjectName ( "presetHeight" );
    row->addWidget ( width, 1 );
    row->addWidget ( height, 1 );
    auto add    = button ( "添加", "presetAdd" );
    auto remove = button ( "删除", "presetRemove" );
    row->addWidget ( add );
    row->addWidget ( remove );
    body->addLayout ( row );
    auto footer = new QHBoxLayout;
    auto reset  = button ( "重置", "presetReset" );
    auto cancel = button ( "取消", "presetCancel" );
    auto accept = button ( "确定", "presetSave" );
    footer->addWidget ( reset );
    footer->addStretch ();
    footer->addWidget ( cancel );
    footer->addWidget ( accept );
    body->addLayout ( footer );
    auto insert = [ list ] ( QSize size )
    {
        auto item = new QListWidgetItem ( sizeLabel ( size ), list );
        item->setData ( Qt::UserRole, size );
        return item;
    };
    for ( auto action : menu->actions () )
        if ( action->data ().isValid () )
            insert ( action->data ().toSize () );
    auto select = [ = ] ( QListWidgetItem* item )
    {
        remove->setEnabled ( list->count () > 1 );
        if ( !item )
            return;
        const auto           size = item->data ( Qt::UserRole ).toSize ();
        const QSignalBlocker bw ( width ), bh ( height );
        width->setValue ( size.width () );
        height->setValue ( size.height () );
    };
    connect ( list, &QListWidget::currentItemChanged, &dialog, select );
    list->setCurrentRow ( 0 );
    for ( auto field : { width, height } )
        connect (
            field,
            &QSpinBox::valueChanged,
            &dialog,
            [ = ]
            {
                if ( auto item = list->currentItem () )
                {
                    const QSize size ( width->value (), height->value () );
                    item->setData ( Qt::UserRole, size );
                    item->setText ( sizeLabel ( size ) );
                }
            }
        );
    connect (
        add,
        &QPushButton::clicked,
        &dialog,
        [ =, this ]
        {
            auto item = insert ( QSize ( widthField->value (), heightField->value () ) );
            list->setCurrentItem ( item );
            list->scrollToItem ( item );
            width->setFocus ();
            width->selectAll ();
        }
    );
    connect (
        remove,
        &QPushButton::clicked,
        &dialog,
        [ = ]
        {
            if ( list->count () > 1 )
                delete list->takeItem ( list->currentRow () );
            select ( list->currentItem () );
        }
    );
    connect (
        reset,
        &QPushButton::clicked,
        &dialog,
        [ = ]
        {
            list->clear ();
            for ( auto size : defaultSizes )
                insert ( size );
            list->setCurrentRow ( 0 );
        }
    );
    connect ( cancel, &QPushButton::clicked, &dialog, &QDialog::reject );
    connect ( accept, &QPushButton::clicked, &dialog, &QDialog::accept );
    if ( dialog.exec () != QDialog::Accepted )
        return {};
    QList<QSize> result;
    for ( int i = 0; i < list->count (); ++i )
    {
        const auto size = list->item ( i )->data ( Qt::UserRole ).toSize ();
        if ( !result.contains ( size ) )
            result.append ( size );
    }
    return result;
}
void Converter::resizeEvent ( QResizeEvent* event )
{
    if ( footer )
        footer->setDirection ( width () - inputs->width () < 545 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight );
    QDialog::resizeEvent ( event );
}
void Converter::add ( const Entry& e, bool checked )
{
    entries.append ( e );
    auto item = new QTreeWidgetItem ( list, { e.label (), transferSize ( e.bytes ) } );
    item->setCheckState ( 0, checked ? Qt::Checked : Qt::Unchecked );
    item->setToolTip ( 0, e.location () );
}
void Converter::dragEnterEvent ( QDragEnterEvent* event )
{
    if ( !running && ( event->possibleActions () & Qt::CopyAction ) && !droppedFiles ( event->mimeData () ).isEmpty () )
    {
        event->setDropAction ( Qt::CopyAction );
        event->accept ();
    }
}
void Converter::dropEvent ( QDropEvent* event )
{
    if ( running || !( event->possibleActions () & Qt::CopyAction ) )
        return;
    const auto paths = droppedFiles ( event->mimeData () );
    if ( paths.isEmpty () )
        return;
    event->setDropAction ( Qt::CopyAction );
    event->accept ();
    addFiles ( paths );
}
void Converter::addFiles ( const QStringList& files )
{
    if ( files.isEmpty () || running )
        return;
    QSignalBlocker      guard ( list );
    QHash<QString, int> index;
    for ( int i = 0; i < entries.size (); ++i )
        index.insert ( entries[ i ].key (), i );
    auto include = [ & ] ( const Entry& entry )
    {
        auto key = entry.key ();
        if ( index.contains ( key ) )
            list->topLevelItem ( index.value ( key ) )->setCheckState ( 0, Qt::Checked );
        else
        {
            index.insert ( key, int ( entries.size () ) );
            add ( entry, true );
        }
    };
    for ( auto& path : files )
    {
        if ( archiveFile ( path ) )
        {
            auto      set = scan ( { path } );
            Passwords passwords;
            while ( !set.lockedArchive.isEmpty () )
            {
                auto locked         = set.lockedArchive;
                passwords[ locked ] = passwordPrompt ( this, locked, bool ( passwords.value ( locked ) ) );
                set                 = scan ( { path }, false, {}, passwords );
            }
            for ( auto& e : std::as_const ( set.entries ) )
                include ( e );
            if ( set.entries.isEmpty () )
                QMessageBox::information ( this, "无法添加", set.error );
        }
        else
        {
            QFileInfo file ( path );
            include ( { file.absoluteFilePath (), {}, file.size (), file.lastModified (), {} } );
        }
    }
    if ( !list->currentItem () && !entries.isEmpty () )
        list->setCurrentItem ( list->topLevelItem ( 0 ) );
    recount ();
    queuePreview ();
}
void Converter::recount ()
{
    int n = 0;
    for ( int i = 0; i < list->topLevelItemCount (); ++i )
        if ( list->topLevelItem ( i )->checkState ( 0 ) == Qt::Checked )
            ++n;
    count->setText ( QString ( "已选 %1 / %2" ).arg ( n ).arg ( entries.size () ) );
    hasSelection = n > 0;
    updateOutput ();
    count->setVisible ( entries.size () > 1 );
    for ( auto name : { "all", "none" } )
        findChild<QPushButton*> ( name )->setVisible ( entries.size () > 1 );
    summary->clear ();
    summary->hide ();
}
QString Converter::outputFolder ( const Entry& entry ) const
{
    const auto mode = Destination ( location->currentIndex () );
    if ( mode == Destination::Custom )
        return QDir::fromNativeSeparators ( folder->text ().trimmed () );
    // Never interpret an archive member name as a destination on disk.
    const auto base = mode == Destination::Pictures || entry.clipboard ()
                        ? QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation )
                        : QFileInfo ( entry.path ).absolutePath ();
    if ( mode != Destination::Subfolder || base.isEmpty () )
        return base;
    const auto name = subfolder->text ();
    if ( name.isEmpty () || validatedStem ( name ) != name )
        return {};
    return QDir ( base ).filePath ( name );
}
void Converter::updateOutput ()
{
    if ( running )
        return;
    auto       index = list->indexOfTopLevelItem ( list->currentItem () );
    const auto path  = index >= 0 && index < entries.size () ? outputFolder ( entries.at ( index ) ) : QString ();
    const bool valid = !path.isEmpty () && QDir::isAbsolutePath ( path );
    start->setEnabled ( hasSelection && valid );
    QString text;
    if ( index < 0 )
        text = "请先添加图片";
    else if ( !valid )
        text = Destination ( location->currentIndex () ) == Destination::Subfolder ? "请输入一个有效的子文件夹名"
                                                                                   : "请指定完整的文件夹路径";
    else
        text = QDir::toNativeSeparators ( QDir ( path ).filePath ( previewName ) );
    outputTarget->setText ( text );
    outputTarget->setToolTip ( Qt::convertFromPlainText ( text ) );
    outputTarget->setStyleSheet ( valid || index < 0 ? "color:#dfdfdf" : "color:#ffb197" );
}
void Converter::updateFields ()
{
    const bool original = format->currentData ().toString () == "tiff32f";
    adjust->setEnabled ( !original );
    resizeMode->setEnabled ( !original );
    for ( auto* button : rotation->buttons () )
        button->setEnabled ( !original );
    const auto resize = original ? Resize::Original : Resize ( resizeMode->currentIndex () );
    widthField->setEnabled ( resize != Resize::Original && resize != Resize::Height );
    heightField->setEnabled ( resize != Resize::Original && resize != Resize::Width );
    enlarge->setEnabled ( resize != Resize::Original );
    resizeSettings->setEnabled ( resize != Resize::Original );
    sizes->setEnabled ( resize != Resize::Original );
    sharpness->setEnabled ( sampling->checkedAction ()->data ().toInt () != 3 );
    const auto f = format->currentData ().toString ();
    formatSettings->setEnabled ( f == "auto" || f == "png" || f == "jpg" );
    compression->setEnabled ( f == "auto" || f == "png" );
    progressive->setEnabled ( f == "auto" || f == "jpg" );
    optimize->setEnabled ( f == "auto" || f == "jpg" );
    quality->setEnabled ( !original && f != "png" && f != "bmp" );
    preserveExif->setEnabled ( f == "auto" || f == "jpg" || f == "png" );
    queuePreview ();
}
Conversion Converter::values () const
{
    Conversion o;
    o.effects     = adjust->isChecked () ? effects : Effects{};
    o.manageColor = color;
    o.format      = format->currentData ().toString ().toLatin1 ();
    o.quality     = quality->value ();
    o.sampling    = sampling->checkedAction ()->data ().toInt ();
    o.sharpness   = sharpness->isEnabled () ? sharpness->checkedAction ()->data ().toInt () : 0;
    o.encoding = { compression->checkedAction ()->data ().toInt (), progressive->isChecked (), optimize->isChecked () };
    o.size     = { widthField->value (), heightField->value () };
    o.resize   = Resize ( resizeMode->currentIndex () );
    o.prefix   = prefix->text ();
    o.enlarge  = enlarge->isChecked ();
    const int turns[] = { 0, -1, 1, 2, 0 };
    o.rotate          = turns[ qBound ( 0, rotation->checkedId (), 4 ) ];
    o.autoRotate      = rotation->checkedId () == 4;
    o.preserveExif    = preserveExif->isChecked ();
    return o;
}
void Converter::queuePreview ()
{
    if ( running )
        return;
    if ( previewToken )
        previewToken->store ( true );
    previewName.clear ();
    updateOutput ();
    delay.start ();
}
void Converter::renderPreview ()
{
    int index = list->indexOfTopLevelItem ( list->currentItem () );
    if ( index < 0 || index >= entries.size () )
    {
        preview->populate ( { {}, {}, "", "请添加图片" } );
        return;
    }
    previewToken = std::make_shared<std::atomic_bool> ( false );
    auto watcher = new QFutureWatcher<Preview> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, watcher, cancel = previewToken, key = entries.at ( index ).key () ]
        {
            watcher->deleteLater ();
            if ( !cancelled ( cancel ) )
            {
                const auto result = watcher->result ();
                previewName       = result.filename;
                updateOutput ();
                preview->populate ( result, key );
            }
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            [ entry = entries.at ( index ), o = values (), cancel = previewToken ]
            {
                return previewOne ( entry, o, cancel );
            }
        )
    );
}
void Converter::begin ()
{
    options = values ();
    savedFolders.clear ();
    if ( auto menu = open->menu () )
    {
        open->setMenu ( nullptr );
        menu->deleteLater ();
    }
    delay.stop ();
    if ( previewToken )
        previewToken->store ( true );
    token    = std::make_shared<std::atomic_bool> ( false );
    progress = succeeded = launched = 0;
    parallel = threads->currentIndex () ? threads->currentIndex () : qBound ( 1, QThread::idealThreadCount () / 3, 3 );
    todo.clear ();
    for ( int n = 0; n < list->topLevelItemCount (); ++n )
        if ( list->topLevelItem ( n )->checkState ( 0 ) == Qt::Checked )
            todo.append ( n );
    bar->show ();
    bar->setRange ( 0, int ( todo.size () ) );
    bar->setValue ( 0 );
    running = true;
    inputs->setEnabled ( false );
    summary->show ();
    errors->clear ();
    errors->hide ();
    open->hide ();
    start->setText ( "停止" );
    next ();
}
void Converter::next ()
{
    if ( launched == progress && ( launched >= todo.size () || cancelled ( token ) ) )
    {
        finish ();
        return;
    }
    while ( launched - progress < parallel && launched < todo.size () && !cancelled ( token ) )
    {
        const int n     = todo.at ( launched++ );
        auto      entry = entries.at ( n );
        list->scrollToItem ( list->topLevelItem ( n ) );
        list->setCurrentItem ( list->topLevelItem ( n ) );
        summary->setText (
            QString ( "正在转换 %1 / %2   %3" ).arg ( launched ).arg ( todo.size () ).arg ( entry.label () )
        );
        auto watcher = new QFutureWatcher<Converted> ( this );
        connect (
            watcher,
            &QFutureWatcherBase::finished,
            this,
            [ this, watcher, entry, n ]
            {
                auto result = watcher->result ();
                watcher->deleteLater ();
                if ( result.error.isEmpty () )
                {
                    savedFolders.insert ( QFileInfo ( result.path ).absolutePath () );
                    QSignalBlocker block ( list );
                    list->topLevelItem ( n )->setToolTip (
                        0,
                        Qt::convertFromPlainText (
                            entry.location () + "\n已保存到 " + QDir::toNativeSeparators ( result.path )
                        )
                    );
                    ++succeeded;
                }
                else if ( !cancelled ( token ) )
                    errors->appendPlainText ( entry.label () + "  ·  " + result.error );
                bar->setValue ( ++progress );
                next ();
            }
        );
        auto task        = options;
        task.destination = outputFolder ( entry );
        watcher->setFuture (
            QtConcurrent::run (
                [ entry, task, cancel = token ]
                {
                    if ( cancelled ( cancel ) )
                        return Converted{ {}, "已取消" };
                    if ( task.destination.isEmpty () || !QDir::isAbsolutePath ( task.destination )
                         || !QDir ().mkpath ( task.destination ) )
                        return Converted{ {}, "无法创建输出文件夹 " + QDir::toNativeSeparators ( task.destination ) };
                    return convertOne ( entry, task, cancel );
                }
            )
        );
    }
}
void Converter::finish ()
{
    running = false;
    summary->setText (
        cancelled ( token )
            ? QString ( "已停止   已保存 %1 张" ).arg ( succeeded )
            : QString ( "转换完成   已保存 %1 张，失败 %2 张" ).arg ( succeeded ).arg ( progress - succeeded )
    );
    inputs->setEnabled ( true );
    start->setText ( "重新开始" );
    start->setEnabled ( true );
    if ( savedFolders.size () > 1 )
    {
        auto menu  = new QMenu ( open );
        auto paths = savedFolders.values ();
        std::sort ( paths.begin (), paths.end () );
        for ( const auto& path : paths )
        {
            const auto name   = QDir::toNativeSeparators ( path );
            auto       action = menu->addAction (
                menu->fontMetrics ().elidedText ( name, Qt::ElideMiddle, 450 ).replace ( "&", "&&" )
            );
            action->setToolTip ( Qt::convertFromPlainText ( name ) );
            action->setData ( path );
        }
        menu->setToolTipsVisible ( true );
        connect (
            menu,
            &QMenu::triggered,
            this,
            [] ( QAction* action )
            {
                QDesktopServices::openUrl ( QUrl::fromLocalFile ( action->data ().toString () ) );
            }
        );
        open->setMenu ( menu );
    }
    open->setVisible ( succeeded > 0 );
    errors->setVisible ( !errors->toPlainText ().isEmpty () );
    queuePreview ();
}
void Converter::reject ()
{
    if ( running )
    {
        token->store ( true );
        start->setEnabled ( false );
        summary->setText ( "正在停止…" );
        return;
    }
    QDialog::reject ();
}
} // namespace view
