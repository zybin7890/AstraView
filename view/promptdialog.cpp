// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "window.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

namespace view
{
namespace
{
QString displayKey ( const QString& name )
{
    static const QHash<QString, QString> names{
        { "steps", "采样步数" },
        { "sampler", "采样器" },
        { "scheduler", "调度器" },
        { "schedule type", "调度器" },
        { "cfg scale", "CFG 强度" },
        { "scale", "CFG 强度" },
        { "seed", "种子" },
        { "size", "尺寸" },
        { "width", "宽度" },
        { "height", "高度" },
        { "model", "模型" },
        { "model hash", "模型哈希" },
        { "denoising strength", "降噪强度" },
        { "version", "版本" },
        { "clip skip", "CLIP 跳层" },
        { "hires upscale", "放大倍数" },
        { "hires upscaler", "放大算法" },
        { "noise_schedule", "噪声调度" }
    };
    return names.value ( name.toLower (), name );
}

QPixmap thumbnail ( const QImage& image, qreal dpr )
{
    const int side = qRound ( 52 * dpr );
    QPixmap   result ( side, side );
    result.fill ( Qt::transparent );
    QPainter paint ( &result );
    paint.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    QPainterPath shape;
    shape.addRoundedRect ( result.rect (), 8 * dpr, 8 * dpr );
    paint.setClipPath ( shape );
    paint.fillRect ( result.rect (), colors ().canvas );
    int size = qMin ( image.width (), image.height () );
    paint.drawImage (
        result.rect (),
        image,
        QRect ( ( image.width () - size ) / 2, ( image.height () - size ) / 2, size, size )
    );
    paint.end ();
    result.setDevicePixelRatio ( dpr );
    return result;
}

class ParameterCells final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint ( QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index ) const override
    {
        const auto row      = option.rect;
        const bool selected = option.state.testFlag ( QStyle::State_Selected );
        p->save ();
        p->setClipRect ( row );
        if ( selected )
        {
            p->setRenderHint ( QPainter::Antialiasing );
            p->setPen ( Qt::NoPen );
            p->setBrush ( colors ().selection );
            p->drawRoundedRect ( row.adjusted ( index.column () ? -8 : 0, 1, index.column () ? 0 : 8, -1 ), 6, 6 );
        }
        const auto target = row.adjusted ( 10, 0, -7, 0 );
        p->setFont ( option.font );
        p->setPen ( selected ? colors ().accent : index.column () ? colors ().text : colors ().muted );
        auto text = option.fontMetrics.elidedText ( index.data ().toString (), Qt::ElideRight, target.width () );
        p->drawText ( target, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text );
        p->restore ();
    }
};

class PromptDialog final : public QDialog
{
    PromptData      data;
    int             current = 0;
    QPlainTextEdit *positive, *negative, *value;
    QLabel *        positiveTitle, *feedback, *key;
    QToolButton *   copyPositive, *copyNegative, *copyValue;
    QTableWidget*   table;
    QWidget *       options, *negativeArea;
    QTimer          clear;

    const PromptStage& stage () const
    {
        return data.stages.at ( current );
    }
    void copy ( const QString& text, const QString& description )
    {
        if ( text.isEmpty () )
            return;
        qApp->clipboard ()->setText ( text );
        feedback->setText ( "已复制" + description );
        clear.start ();
    }
    void selectField ( int row )
    {
        auto& fields = stage ().fields;
        if ( row < 0 || row >= fields.size () )
            return;
        const auto& field = fields.at ( row );
        key->setText ( key->fontMetrics ().elidedText ( "当前参数 · " + field.first, Qt::ElideRight, 222 ) );
        value->setPlainText ( field.second );
    }
    void selectStage ( int index )
    {
        if ( index < 0 || index >= data.stages.size () )
            return;
        current = index;
        positiveTitle->setText ( stage ().undirected ? "节点文本" : "正向提示词" );
        positive->setPlainText ( stage ().positive );
        negative->setPlainText ( stage ().negative );
        copyPositive->setEnabled ( !stage ().positive.isEmpty () );
        copyNegative->setEnabled ( !stage ().negative.isEmpty () );
        negativeArea->setVisible ( !stage ().negative.isEmpty () );
        options->setVisible ( !stage ().fields.isEmpty () );
        table->setRowCount ( 0 );
        int selected = 0;
        for ( const auto& [ name, text ] : stage ().fields )
        {
            const int row = table->rowCount ();
            if ( name.compare ( "Seed", Qt::CaseInsensitive ) == 0 )
                selected = row;
            table->insertRow ( row );
            table->setItem ( row, 0, new QTableWidgetItem ( displayKey ( name ) ) );
            table->setItem ( row, 1, new QTableWidgetItem ( text ) );
        }
        if ( table->rowCount () )
        {
            table->selectRow ( selected );
            selectField ( selected );
        }
        feedback->clear ();
    }
    QPlainTextEdit* field ( QString id, QString name, int minimum )
    {
        auto box = new QPlainTextEdit;
        box->setObjectName ( id );
        box->setAccessibleName ( name );
        box->setReadOnly ( true );
        box->setUndoRedoEnabled ( false );
        box->setAcceptDrops ( false );
        box->setTabChangesFocus ( true );
        box->setMinimumHeight ( minimum );
        box->setWordWrapMode ( QTextOption::WrapAtWordBoundaryOrAnywhere );
        box->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
        box->setStyleSheet (
            "QPlainTextEdit{background:palette(base);color:palette(text);border:1px solid palette(mid);"
            "border-radius:9px;padding:9px;selection-color:white;selection-background-color:#1267aa;}"
            "QPlainTextEdit:focus{border-color:palette(link);}"
        );
        auto palette = box->palette ();
        palette.setColor ( QPalette::PlaceholderText, colors ().muted );
        box->setPalette ( palette );
        box->setPlaceholderText ( "图片中未记录此项" );
        return box;
    }
    QWidget* textBox ( bool main )
    {
        auto container = new QWidget;
        auto layout    = new QVBoxLayout ( container );
        layout->setContentsMargins ( 0, 0, 0, 0 );
        layout->setSpacing ( 5 );
        auto          heading = new QHBoxLayout;
        const QString title   = main ? "正向提示词" : "反向提示词";
        auto          caption = label ( title, "font-weight:600;" );
        if ( main )
            positiveTitle = caption;
        auto button = tool ( Glyph::Copy, main ? "copyPositive" : "copyNegative", "复制" + title, 29 );
        auto edit   = field ( main ? "promptPositive" : "promptNegative", title, main ? 105 : 72 );
        if ( main )
        {
            positive     = edit;
            copyPositive = button;
        }
        else
        {
            negative     = edit;
            copyNegative = button;
        }
        connect (
            button,
            &QToolButton::clicked,
            this,
            [ this, main, caption ]
            {
                copy ( main ? stage ().positive : stage ().negative, caption->text () );
            }
        );
        heading->addWidget ( caption );
        heading->addStretch ();
        heading->addWidget ( button );
        layout->addLayout ( heading );
        layout->addWidget ( edit );
        return container;
    }
    QWidget* settings ()
    {
        auto container = new QWidget;
        container->setMinimumWidth ( 265 );
        auto layout = new QVBoxLayout ( container );
        layout->setContentsMargins ( 0, 0, 0, 0 );
        layout->setSpacing ( 5 );
        auto title = label ( "生成参数", "font-weight:600;" );
        title->setMinimumHeight ( 29 );
        layout->addWidget ( title );
        table = new QTableWidget ( 0, 2 );
        table->setItemDelegate ( new ParameterCells ( table ) );
        table->setObjectName ( "promptFields" );
        table->setAccessibleName ( "生成参数" );
        table->setSelectionMode ( QAbstractItemView::SingleSelection );
        table->setSelectionBehavior ( QAbstractItemView::SelectRows );
        table->setEditTriggers ( QAbstractItemView::NoEditTriggers );
        table->setFrameShape ( QFrame::NoFrame );
        table->setShowGrid ( false );
        table->setWordWrap ( false );
        table->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
        table->horizontalHeader ()->hide ();
        table->verticalHeader ()->hide ();
        table->verticalHeader ()->setDefaultSectionSize ( 31 );
        table->horizontalHeader ()->setStretchLastSection ( true );
        table->setColumnWidth ( 0, 103 );
        table->setStyleSheet (
            "QTableWidget{background:palette(base);border:1px solid palette(mid);"
            "border-radius:9px;padding:4px;outline:none;selection-background-color:transparent;}"
            "QTableWidget:focus{border-color:palette(link);}"
        );
        layout->addWidget ( table, 1 );
        auto row = new QHBoxLayout;
        key      = label ( "", "font-size:13px;color:palette(shadow);" );
        key->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
        row->addWidget ( key, 1 );
        copyValue = tool ( Glyph::Copy, "copyPromptValue", "复制选中参数的值", 29 );
        row->addWidget ( copyValue );
        layout->addLayout ( row );
        value = field ( "promptValue", "当前参数值", 54 );
        value->setMaximumHeight ( 62 );
        layout->addWidget ( value );
        connect (
            table,
            &QTableWidget::currentCellChanged,
            this,
            [ this ] ( int row )
            {
                selectField ( row );
            }
        );
        connect (
            copyValue,
            &QToolButton::clicked,
            this,
            [ this ]
            {
                copy ( value->toPlainText (), "参数值" );
            }
        );
        connect (
            table,
            &QTableWidget::cellDoubleClicked,
            this,
            [ this ] ( int row )
            {
                selectField ( row );
                copy ( value->toPlainText (), "参数值" );
            }
        );
        return container;
    }

public:
    PromptDialog ( QWidget* parent, const QString& filename, const Photo& photo )
        : QDialog ( parent )
        , data ( photo.prompts )
    {
        setWindowTitle ( "生成提示词" );
        setObjectName ( "promptDialog" );
        setWindowFlag ( Qt::WindowMaximizeButtonHint );
        auto root = new QVBoxLayout ( this );
        root->setContentsMargins ( 21, 18, 21, 17 );
        root->setSpacing ( 14 );
        auto header = new QHBoxLayout;
        header->setSpacing ( 13 );
        auto thumb = label ( "" );
        thumb->setPixmap ( thumbnail ( photo.image, devicePixelRatioF () ) );
        header->addWidget ( thumb );
        auto identity = new QVBoxLayout;
        identity->setSpacing ( 4 );
        auto name = label ( "", "font-size:17px;font-weight:600;" );
        name->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
        name->setText ( name->fontMetrics ().elidedText ( filename, Qt::ElideMiddle, 365 ) );
        identity->addWidget ( name );
        identity->addWidget ( label ( data.source, "color:palette(shadow);font-size:13px;" ) );
        header->addLayout ( identity, 1 );
        auto stages = new Combo;
        stages->setObjectName ( "promptStages" );
        stages->setAccessibleName ( "查看节点" );
        for ( const auto& stage : data.stages )
            stages->addItem ( stage.title );
        stages->setMinimumWidth ( 180 );
        stages->setMaximumWidth ( 255 );
        header->addWidget ( stages );
        stages->setVisible ( data.stages.size () > 1 );
        root->addLayout ( header );
        root->addWidget ( divider ( true ) );
        auto body = new QHBoxLayout;
        body->setSpacing ( 18 );
        auto left = new QVBoxLayout;
        left->setSpacing ( 12 );
        left->addWidget ( textBox ( true ), 3 );
        negativeArea = textBox ( false );
        left->addWidget ( negativeArea, 2 );
        body->addLayout ( left, 3 );
        options = settings ();
        body->addWidget ( options, 2 );
        root->addLayout ( body, 1 );

        auto footer = new QHBoxLayout;
        auto raw    = new QPushButton ( "复制原始数据" );
        raw->setObjectName ( "copyPromptRaw" );
        raw->setToolTip ( "复制图片内嵌的原始文本，可能包含完整工作流和文件路径。" );
        auto all = new QPushButton ( "复制整组" );
        all->setObjectName ( "copyPromptStage" );
        auto close = new QPushButton ( "关闭" );
        close->setProperty ( "primary", true );
        close->setMinimumWidth ( 84 );
        close->setDefault ( true );
        feedback = label ( "", "color:palette(shadow);font-size:13px;" );
        feedback->setObjectName ( "promptFeedback" );
        footer->addWidget ( raw );
        footer->addWidget ( feedback );
        footer->addStretch ();
        footer->addWidget ( all );
        footer->addWidget ( close );
        root->addLayout ( footer );
        clear.setInterval ( 2200 );
        clear.setSingleShot ( true );
        connect ( &clear, &QTimer::timeout, feedback, &QLabel::clear );
        connect (
            raw,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                copy ( data.raw, "原始数据" );
            }
        );
        connect (
            all,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                copy ( stage ().asText (), "整组" );
            }
        );
        connect ( close, &QPushButton::clicked, this, &QDialog::accept );
        connect (
            stages,
            &QComboBox::currentIndexChanged,
            this,
            [ this ] ( int index )
            {
                selectStage ( index );
            }
        );
        selectStage ( 0 );
        setMinimumSize ( 635, 428 );
        resize ( QSize ( 900, 605 ).boundedTo ( parent->screen ()->availableSize () - QSize ( 42, 90 ) ) );
        positive->setFocus ( Qt::OtherFocusReason );
        darkTitleBar ( this );
    }
};
} // namespace

void Window::showPrompts ()
{
    if ( !loaded () )
        return;
    if ( photo.prompts.empty () )
    {
        notice ( "这张图片未包含可识别的生成提示词。" );
        return;
    }
    const bool resume = slideTimer.isActive ();
    const auto key    = entries.at ( current ).key ();
    slideTimer.stop ();
    PromptDialog dialog ( this, fileLabel (), photo );
    dialog.exec ();
    if ( resume && loaded () && entries.at ( current ).key () == key )
        slideTimer.start ();
    canvas->setFocus ();
}
} // namespace view
