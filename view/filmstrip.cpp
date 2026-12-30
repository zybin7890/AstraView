#include "filmstrip.h"

#include "design.h"

#include <QAbstractListModel>
#include <QDialog>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QtConcurrentRun>
#include <QVBoxLayout>

namespace view
{
namespace
{
constexpr int pitch = 78;
void drawPreview ( QPainter& p, const QRectF& frame, const QImage& photo, bool selected, bool hover, bool broken )
{
    p.save ();
    p.setRenderHints ( QPainter::SmoothPixmapTransform | QPainter::Antialiasing );
    QPainterPath path;
    path.addRoundedRect ( frame, 7, 7 );
    p.fillPath ( path, colors ().hover );
    p.save ();
    p.setClipPath ( path );
    if ( !photo.isNull () )
    {
        auto size = QSizeF ( photo.size () ).scaled ( frame.size (), Qt::KeepAspectRatioByExpanding );
        auto box  = QRectF (
            QPointF ( frame.center ().x () - size.width () * .5, frame.center ().y () - size.height () * .5 ),
            size
        );
        p.drawImage ( box, photo );
    }
    else
    {
        p.setPen ( colors ().muted );
        auto box = QRect ( 0, 0, 20, 20 );
        box.moveCenter ( frame.center ().toPoint () );
        icon ( broken ? Glyph::Close : Glyph::View, colors ().muted ).paint ( &p, box );
    }
    if ( !selected && !hover )
        p.fillRect ( frame, QColor ( 0, 0, 0, 28 ) );
    p.restore ();
    if ( selected || hover )
    {
        p.setPen ( QPen ( selected ? colors ().accent : colors ().muted, selected ? 2. : 1. ) );
        p.setBrush ( Qt::NoBrush );
        p.drawRoundedRect ( frame.adjusted ( -3, -3, 3, 3 ), 10, 10 );
    }
    p.restore ();
}
} // namespace
Thumbnails::Thumbnails ( QObject* owner )
    : QObject ( owner )
{
    pool.setMaxThreadCount ( 2 );
    pool.setExpiryTimeout ( 5000 );
}
Thumbnails::~Thumbnails ()
{
    cancel->store ( true );
    pool.waitForDone ();
}
void Thumbnails::reset ( bool color, bool rotate )
{
    cancel->store ( true );
    cancel = std::make_shared<std::atomic_bool> ( false );
    cache.clear ();
    manageColor = color;
    autoRotate  = rotate;
    pending.clear ();
}
QImage Thumbnails::get ( const Entry& entry )
{
    auto key = entry.key ();
    if ( auto image = cache.object ( key ) )
        return *image;
    if ( pending.contains ( key ) || pending.size () >= 64 )
        return {};
    pending.insert ( key );
    auto watcher = new QFutureWatcher<QImage> ( this );
    connect (
        watcher,
        &QFutureWatcherBase::finished,
        this,
        [ this, key, watcher, token = cancel ]
        {
            watcher->deleteLater ();
            if ( cancelled ( token ) )
                return;
            pending.remove ( key );
            auto image = new QImage ( watcher->result () );
            if ( image->isNull () )
            {
                *image = QImage ( 1, 1, QImage::Format_RGB32 );
                image->fill ( Qt::black );
            }
            cache.insert ( key, image, qMax ( 1, int ( image->sizeInBytes () / 1024 ) ) );
            emit ready ( key );
        }
    );
    watcher->setFuture (
        QtConcurrent::run (
            &pool,
            [ entry, color = manageColor, token = cancel, rotate = autoRotate ]
            {
                return readPhoto ( entry, color, 320, token, rotate ).image;
            }
        )
    );
    return {};
}
Filmstrip::Filmstrip ( Thumbnails* loader, QWidget* parent )
    : QWidget ( parent )
    , thumbs ( loader )
{
    setObjectName ( "filmstrip" );
    setFixedHeight ( 74 );
    setAccessibleName ( "缩略图" );
    setMouseTracking ( true );
    setFocusPolicy ( Qt::StrongFocus );
    connect (
        thumbs,
        &Thumbnails::ready,
        this,
        [ this ]
        {
            update ();
        }
    );
}
void Filmstrip::populate ( const QList<Entry>& items )
{
    entries = items;
    first   = 0;
    hover = selected = -1;
    update ();
}
int Filmstrip::capacity () const
{
    return qMax ( 1, ( width () - 28 ) / pitch );
}
int Filmstrip::startX () const
{
    return ( width () - qMin ( capacity (), int ( entries.size () ) ) * pitch ) / 2;
}
void Filmstrip::center ()
{
    first = qBound ( 0, selected - capacity () / 2, qMax ( 0, int ( entries.size () ) - capacity () ) );
}
void Filmstrip::select ( int index, int count )
{
    selected = index;
    span     = count;
    center ();
    update ();
}
int Filmstrip::indexAt ( int x ) const
{
    x -= startX ();
    if ( x < 0 || x >= capacity () * pitch )
        return -1;
    auto n = first + x / pitch;
    return n < entries.size () ? n : -1;
}
void Filmstrip::resizeEvent ( QResizeEvent* )
{
    center ();
}
void Filmstrip::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.fillRect ( rect (), colors ().window );
    p.fillRect ( 0, 0, width (), 1, colors ().outline );
    for ( int n = 0; n < capacity () && n + first < entries.size (); ++n )
    {
        const int    i     = n + first;
        auto         image = thumbs->get ( entries.at ( i ) );
        const QRectF box ( startX () + n * pitch + 5, 13, 68, 48 );
        const bool   broken = image.size () == QSize ( 1, 1 );
        drawPreview ( p, box, broken ? QImage{} : image, i >= selected && i < selected + span, i == hover, broken );
    }
    if ( hasFocus () )
    {
        p.setPen ( colors ().accent );
        p.drawLine ( 0, height () - 1, width (), height () - 1 );
    }
}
void Filmstrip::wheelEvent ( QWheelEvent* event )
{
    int delta = event->angleDelta ().y ();
    if ( !delta )
        delta = event->angleDelta ().x ();
    if ( !delta )
        return;
    first = qBound ( 0, first + ( delta > 0 ? -3 : 3 ), qMax ( 0, int ( entries.size () ) - capacity () ) );
    hover = -1;
    update ();
    event->accept ();
}
void Filmstrip::mouseMoveEvent ( QMouseEvent* e )
{
    int i = indexAt ( int ( e->position ().x () ) );
    if ( i == hover )
        return;
    hover = i;
    setToolTip ( i < 0 ? QString () : QString ( "%1  ·  %2" ).arg ( i + 1 ).arg ( entries[ i ].label () ) );
    setCursor ( i < 0 ? Qt::ArrowCursor : Qt::PointingHandCursor );
    update ();
}
void Filmstrip::leaveEvent ( QEvent* )
{
    hover = -1;
    update ();
}
void Filmstrip::mousePressEvent ( QMouseEvent* e )
{
    if ( e->button () != Qt::LeftButton )
        return;
    auto i = indexAt ( int ( e->position ().x () ) );
    if ( i >= 0 )
        emit jump ( i );
}
void Filmstrip::keyPressEvent ( QKeyEvent* e )
{
    if ( e->key () == Qt::Key_Left && selected > 0 )
        emit jump ( selected - 1 );
    else if ( e->key () == Qt::Key_Right && selected + 1 < entries.size () )
        emit jump ( selected + 1 );
    else if ( e->key () == Qt::Key_Return )
        emit grid ();
    else
        QWidget::keyPressEvent ( e );
}

namespace
{
class GridModel final : public QAbstractListModel
{
    const QList<Entry>& items;

public:
    GridModel ( const QList<Entry>& items, QObject* owner )
        : QAbstractListModel ( owner )
        , items ( items )
    {
    }
    int rowCount ( const QModelIndex& parent = {} ) const override
    {
        return parent.isValid () ? 0 : int ( items.size () );
    }
    QVariant data ( const QModelIndex& i, int role ) const override
    {
        if ( !i.isValid () || i.row () >= items.size () )
            return {};
        if ( role == Qt::DisplayRole )
            return items[ i.row () ].label ();
        if ( role == Qt::ToolTipRole )
            return items[ i.row () ].location ();
        if ( role == Qt::UserRole )
            return i.row ();
        return {};
    }
};
class GridDelegate final : public QStyledItemDelegate
{
    Thumbnails*         thumbs;
    const QList<Entry>& items;

public:
    GridDelegate ( Thumbnails* loader, const QList<Entry>& items, QObject* owner )
        : QStyledItemDelegate ( owner )
        , thumbs ( loader )
        , items ( items )
    {
    }
    QSize sizeHint ( const QStyleOptionViewItem&, const QModelIndex& ) const override
    {
        return { 152, 132 };
    }
    void paint ( QPainter* p, const QStyleOptionViewItem& opts, const QModelIndex& i ) const override
    {
        auto      box    = opts.rect.adjusted ( 8, 8, -8, -27 );
        const int row    = i.data ( Qt::UserRole ).toInt ();
        auto      image  = thumbs->get ( items[ row ] );
        bool      broken = image.size () == QSize ( 1, 1 );
        drawPreview (
            *p,
            box,
            broken ? QImage{} : image,
            opts.state & QStyle::State_Selected,
            opts.state & QStyle::State_MouseOver,
            broken
        );
        p->setPen ( opts.state & QStyle::State_Selected ? colors ().accent : colors ().text );
        p->drawText (
            QRect ( box.left (), box.bottom () + 4, box.width (), 22 ),
            Qt::AlignCenter,
            opts.fontMetrics.elidedText ( i.data ().toString (), Qt::ElideMiddle, box.width () )
        );
    }
};
} // namespace
int choosePage ( QWidget* parent, Thumbnails* thumbs, const QList<Entry>& entries, int current )
{
    QDialog d ( parent );
    d.setWindowTitle ( "选择图片" );
    d.setObjectName ( "pagePicker" );
    d.resize ( 818, 570 );
    darkTitleBar ( &d );
    auto l = new QVBoxLayout ( &d );
    l->setContentsMargins ( 18, 18, 18, 18 );
    l->setSpacing ( 12 );
    auto top    = new QHBoxLayout;
    auto search = new QLineEdit;
    search->setPlaceholderText ( "搜索文件名" );
    search->setClearButtonEnabled ( true );
    search->setAccessibleName ( "搜索文件名" );
    auto counter = label ( "", "color:palette(shadow)" );
    top->addWidget ( search, 1 );
    top->addWidget ( counter );
    l->addLayout ( top );
    auto list = new QListView;
    list->setViewMode ( QListView::IconMode );
    list->setResizeMode ( QListView::Adjust );
    list->setMovement ( QListView::Static );
    list->setSelectionMode ( QAbstractItemView::SingleSelection );
    list->setUniformItemSizes ( true );
    list->setMouseTracking ( true );
    list->setVerticalScrollMode ( QAbstractItemView::ScrollPerPixel );
    auto model = new GridModel ( entries, list );
    auto proxy = new QSortFilterProxyModel ( list );
    proxy->setSourceModel ( model );
    proxy->setFilterCaseSensitivity ( Qt::CaseInsensitive );
    list->setModel ( proxy );
    list->setItemDelegate ( new GridDelegate ( thumbs, entries, list ) );
    QObject::connect (
        thumbs,
        &Thumbnails::ready,
        list,
        [ list ]
        {
            list->viewport ()->update ();
        }
    );
    l->addWidget ( list, 1 );
    auto accept = new QPushButton ( "打开" );
    accept->setProperty ( "primary", true );
    accept->setDefault ( true );
    auto cancel = new QPushButton ( "取消" );
    auto bottom = new QHBoxLayout;
    bottom->addStretch ();
    bottom->addWidget ( cancel );
    bottom->addWidget ( accept );
    l->addLayout ( bottom );
    auto filter = [ = ] ( const QString& value )
    {
        proxy->setFilterFixedString ( value );
        counter->setText ( QString ( "%1 / %2 张" ).arg ( proxy->rowCount () ).arg ( model->rowCount () ) );
        if ( !list->currentIndex ().isValid () )
            list->setCurrentIndex ( proxy->index ( 0, 0 ) );
        accept->setEnabled ( proxy->rowCount () > 0 );
    };
    QObject::connect ( search, &QLineEdit::textChanged, &d, filter );
    QObject::connect ( accept, &QPushButton::clicked, &d, &QDialog::accept );
    QObject::connect ( cancel, &QPushButton::clicked, &d, &QDialog::reject );
    QObject::connect ( list, &QListView::activated, &d, &QDialog::accept );
    filter ( {} );
    list->setCurrentIndex ( proxy->index ( current, 0 ) );
    list->scrollTo ( list->currentIndex (), QAbstractItemView::PositionAtCenter );
    list->setFocus ();
    if ( d.exec () == QDialog::Accepted && list->currentIndex ().isValid () )
        return list->currentIndex ().data ( Qt::UserRole ).toInt ();
    return -1;
}
} // namespace view
