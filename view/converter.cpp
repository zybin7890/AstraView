#include "converter.h"
#include "design.h"
#include <QActionGroup>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QMouseEvent>
#include <QThread>
#include <cmath>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QtConcurrentRun>

namespace view {
namespace {
QPushButton *button(const QString &text,const QString &id) {
    auto b=new QPushButton(text);b->setObjectName(id);b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);return b;
}
QToolButton *optionButton(Glyph glyph,const QString &name,const QString &tip) {
    auto control=tool(glyph,name,tip,22);
    control->setIconSize({16,16});
    auto menu=new QMenu(control);menu->setObjectName(name+"Menu");
    control->setMenu(menu);control->setPopupMode(QToolButton::InstantPopup);
    return control;
}
void menuHeading(QMenu *menu,const QString &title) {
    auto heading=new QWidgetAction(menu);
    heading->setDefaultWidget(label(title,"color:#a8c8e0;font-size:12px;font-weight:600;padding:5px 10px;"));
    heading->setEnabled(false);menu->addAction(heading);
}
QActionGroup *choices(QMenu *menu,const QString &title,const QList<QPair<QString,int>> &items) {
    menuHeading(menu,title);
    auto group=new QActionGroup(menu);
    for(const auto &[name,value]:items) {
        auto action=menu->addAction(name);action->setData(value);
        action->setCheckable(true);group->addAction(action);
    }
    group->actions().first()->setChecked(true);
    return group;
}
QSpinBox *pixels(const QString &name,const QString &code,int size) {
    auto field=new Stepper;
    field->setAccessibleName(name);field->setRange(1,65535);
    field->setValue(size);field->setPrefix(code+"   ");field->setFixedHeight(28);return field;
}
QVBoxLayout *group(QVBoxLayout *layout,const QString &title) {
    auto h=label(title,"font-size:12px;color:white;font-weight:600;padding-left:6px;");
    h->setFixedHeight(20);layout->addWidget(h);
    auto box=new QFrame;box->setObjectName("convertOptions");
    auto l=new QVBoxLayout(box);l->setContentsMargins(12,5,12,5);l->setSpacing(2);
    layout->addWidget(box);return l;
}
}
class PreviewCanvas final : public QWidget {
    Preview content;
    QPixmap pattern;
    QFrame *description;
    QLabel *details;
    QCheckBox *fit;
    double zoom=1;
    QPointF offset,down;
    bool dragging=false;
public:
    explicit PreviewCanvas(QWidget *parent = nullptr) : QWidget(parent),pattern(12,12) {
        setObjectName("convertPreview");setAccessibleName("转换预览");
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);setMinimumSize(200,145);
        pattern.fill(QColor("#363636"));
        QPainter p(&pattern);p.fillRect(0,0,6,6,QColor("#303030"));p.fillRect(6,6,6,6,QColor("#303030"));
        description=new QFrame(this);description->setObjectName("previewDetails");
        description->setStyleSheet("#previewDetails{border:1px solid #676767; background:rgba(42,42,42,239); border-radius:12px;}");
        auto l=new QVBoxLayout(description);l->setContentsMargins(8,8,8,9);l->setSpacing(6);
        l->addWidget(label("预览","font-size:12px;font-weight:600;"));
        auto line=divider(true);line->setStyleSheet("background:#888888");l->addWidget(line);
        details=label("正在生成预览…","font-size:12px;color:#fff;");
        details->setAlignment(Qt::AlignTop|Qt::AlignLeft);
        details->setTextInteractionFlags(Qt::TextSelectableByMouse);
        details->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
        l->addWidget(details,1);
        auto bottom=divider(true);bottom->setStyleSheet("background:#888888");l->addWidget(bottom);
        auto row=new QHBoxLayout;row->addStretch();fit=new QCheckBox("适合窗口大小");
        fit->setObjectName("previewFit");fit->setCursor(Qt::PointingHandCursor);row->addWidget(fit);l->addLayout(row);
        connect(fit,&QCheckBox::toggled,this,[this]{offset={};zoom=1;update();});
    }
    void populate(const Preview &data) {
        content=data;offset={};zoom=1;
        const auto filename=details->fontMetrics().elidedText(data.filename,Qt::ElideMiddle,260);
        const auto bytes=data.bytes<0?QString("转换后可见"):displaySize(data.bytes);
        details->setText(data.error.isEmpty()?QString("像素大小  %1 × %2\n文件名\n  %3\n文件大小  %4")
                         .arg(data.pixels.width()).arg(data.pixels.height()).arg(filename,bytes):data.error);
        details->setToolTip(data.filename);
        setAccessibleDescription(details->text());update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.drawTiledPixmap(rect(),pattern);
        if(content.image.isNull())return;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        QSizeF output=content.pixels;
        if(fit->isChecked())output.scale(size(),Qt::KeepAspectRatio);
        output*=zoom;
        QRectF area(QPointF(0,0),output);area.moveCenter(QPointF(width()/2.,height()/2.)+offset);
        p.drawImage(area,content.image);
    }
    void resizeEvent(QResizeEvent *) override {
        int w=qMin(298,width()-12);description->setGeometry(width()-w-6,6,w,qMin(198,height()-12));
        description->setVisible(height()>190&&width()>315);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton){dragging=true;down=e->position();setCursor(Qt::ClosedHandCursor);}
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(dragging){offset+=e->position()-down;down=e->position();update();}
    }
    void mouseReleaseEvent(QMouseEvent *) override {dragging=false;unsetCursor();}
    void mouseDoubleClickEvent(QMouseEvent *) override {fit->toggle();}
    void wheelEvent(QWheelEvent *e) override {
        const auto target=qBound(.05,zoom*std::pow(1.15,e->angleDelta().y()/120.),12.);
        auto point=e->position()-QPointF(width()/2.,height()/2.);
        offset=point-(point-offset)*(target/zoom);zoom=target;update();e->accept();
    }
};
Converter::Converter(QWidget *owner,const QList<Entry> &items,int current,const Effects &value,bool manage)
    :QDialog(owner),effects(value),color(manage) {
    setObjectName("converter");setWindowTitle("图片转换");
    setWindowFlags(Qt::Dialog|Qt::WindowTitleHint|Qt::WindowMinMaxButtonsHint|Qt::WindowCloseButtonHint);
    setMinimumSize(685,445);
    resize(QSize(1488,865).boundedTo(screen()->availableGeometry().size()-QSize(18,65)));
    darkTitleBar(this);
    setStyleSheet(R"(
        #converter {background:#252525;}
        QLabel,QCheckBox,QRadioButton {font-size:12px;color:#f5f5f5;}
        #sidebar {background:#252525;border-right:1px solid #464646;}
        #form {background:#252525;}
        #convertOptions {background:#2c2c2c;border-radius:10px;}
        QTreeWidget {background:#1a1a1a; color:#eee;border:1px solid #555;border-radius:6px; font-size:12px;outline:none;}
        QTreeWidget::item {height:20px;padding:0 3px;}
        QTreeWidget::item:selected {background:#333;color:white;}
        QHeaderView::section {background:#212121;border:0;border-bottom:1px solid #444;border-right:1px solid #444;color:#ccc;padding:3px;font-size:12px;}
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
        QPushButton#convertStart {background:#0077d4;color:white;}
        QPushButton#convertStart:hover {background:#1389eb;}
        QPushButton#convertStart, QPushButton#closeConverter, QPushButton#showOutput {min-height:30px;padding:4px 11px;}
        QToolButton {background:transparent;border:none;border-radius:5px;padding:0;}
        QToolButton:hover, QToolButton:pressed {background:#424242;}
        QToolButton:focus {border:1px solid #729bc0;}
        QPushButton:disabled {background:#2a2a2a;color:#777;}
    )");
    auto layout=new QHBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    inputs=new QWidget;inputs->setObjectName("sidebar");inputs->setFixedWidth(351);
    auto left=new QVBoxLayout(inputs);left->setContentsMargins(9,7,0,0);left->setSpacing(6);layout->addWidget(inputs);
    auto title=new QHBoxLayout;
    title->addWidget(label("文件列表","font-size:13px;color:white;"));title->addStretch();
    count=label("","font-size:12px;color:#bcbcbc;");title->addWidget(count);title->addSpacing(12);left->addLayout(title);
    auto listRow=new QHBoxLayout;listRow->setContentsMargins(0,0,8,0);
    list=new QTreeWidget;list->setObjectName("files");
    list->setHeaderLabels({"文件","尺寸"});list->setRootIsDecorated(false);list->setUniformRowHeights(true);
    list->setMinimumHeight(95);list->setMaximumHeight(200);list->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Expanding);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0,QHeaderView::Stretch);list->setColumnWidth(1,95);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);list->setTextElideMode(Qt::ElideMiddle);
    list->setAccessibleName("勾选要转换的图片");
    listRow->addWidget(list);left->addLayout(listRow,3);
    auto select=new QHBoxLayout;select->setContentsMargins(0,0,8,4);select->setSpacing(5);
    auto all=button("全选","all");auto off=button("全不选","none");
    auto remove=button("","remove");auto addButton=button("","browse");
    remove->setIcon(icon(Glyph::Minus));addButton->setIcon(icon(Glyph::Plus));
    remove->setAccessibleName("从列表移除选中项");remove->setToolTip(remove->accessibleName());
    addButton->setAccessibleName("添加图片或压缩包");addButton->setToolTip(addButton->accessibleName());
    for(auto b:{remove,addButton}){b->setFixedSize(22,22);b->setStyleSheet("padding:0;min-height:22px;");}
    select->addWidget(all);select->addWidget(off);select->addStretch();select->addWidget(remove);select->addWidget(addButton);
    left->addLayout(select);
    left->addWidget(label("转换设置","font-size:13px;color:white;padding:3px 0 4px;"));
    auto area=new QScrollArea;area->setWidgetResizable(true);area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto form=new QWidget;form->setObjectName("form");
    auto fields=new QVBoxLayout(form);fields->setContentsMargins(0,0,4,18);fields->setSpacing(5);
    area->setWidget(form);left->addWidget(area,8);
    auto angle=group(fields,"旋转");
    rotation=new QButtonGroup(this);
    const QStringList angles{"不旋转","逆时针旋转 90°","顺时针旋转 90°","旋转 180°","根据 EXIF 信息自动旋转"};
    for(int i=0;i<angles.size();++i) {
        auto radio=new QRadioButton(angles[i]);radio->setObjectName("rotation"+QString::number(i));
        radio->setFixedHeight(26);radio->setCursor(Qt::PointingHandCursor);angle->addWidget(radio);
        rotation->addButton(radio,i);radio->setChecked(i==4);
    }
    fields->addSpacing(9);
    auto size=group(fields,"裁剪");size->setContentsMargins(12,12,12,12);size->setSpacing(7);
    resizeMode=new Combo;resizeMode->setObjectName("resizeMode");
    resizeMode->addItems({"不裁剪","保持原比例","适合宽度","适合高度","居中裁剪","拉伸","添加白色填充"});
    resizeMode->setCurrentIndex(1);
    auto resizeRow=new QHBoxLayout;resizeRow->addWidget(resizeMode,1);
    resizeSettings=optionButton(Glyph::Sliders,"resizeSettings","插值算法和锐化");
    sampling=choices(resizeSettings->menu(),"插值算法",{
        {"平滑缩放",0},{"双三次插值",1},{"Lanczos 插值",2},{"最近邻（像素画）",3}});
    sharpness=choices(resizeSettings->menu(),"锐化强度",{
        {"不锐化",0},{"轻微 · 15%",15},{"标准 · 30%",30},{"强烈 · 60%",60}});
    resizeRow->addWidget(resizeSettings);size->addLayout(resizeRow);
    widthField=pixels("宽度","W",640);heightField=pixels("高度","H",480);
    widthField->setObjectName("width");heightField->setObjectName("height");
    auto sizeFields=new QHBoxLayout;sizeFields->addWidget(widthField,1);sizeFields->addWidget(heightField,1);
    sizes=optionButton(Glyph::Down,"sizes","常用尺寸和交换宽高");
    sizeFields->addWidget(sizes);size->addLayout(sizeFields);
    auto swap=sizes->menu()->addAction("交换宽高");
    connect(swap,&QAction::triggered,this,[this]{
        const int oldWidth=widthField->value();
        widthField->setValue(heightField->value());heightField->setValue(oldWidth);
    });
    sizes->menu()->addSeparator();
    for(auto s:{QSize(640,480),QSize(1280,720),QSize(1920,1080),QSize(2560,1440),
                QSize(3840,2160),QSize(1080,1080),QSize(1080,1920)}) {
        auto a=sizes->menu()->addAction(QString("%1 × %2").arg(s.width()).arg(s.height()));
        connect(a,&QAction::triggered,this,[this,s]{widthField->setValue(s.width());heightField->setValue(s.height());});
    }
    enlarge=new QCheckBox("按指定尺寸放大小图像");size->addWidget(enlarge);
    fields->addSpacing(9);
    auto encoding=group(fields,"格式设置");encoding->setContentsMargins(12,9,12,11);encoding->setSpacing(5);
    format=new Combo;format->setObjectName("format");format->addItem("自动",QString("auto"));
    for(auto f:writeFormats())format->addItem(f=="jpg"?"JPEG":f.toUpper(),f);
    quality=new Stepper;quality->setObjectName("quality");quality->setRange(1,100);quality->setValue(80);
    threads=new Combo;threads->addItems({"自动","1","2","3","4"});
    formatSettings=optionButton(Glyph::Sliders,"formatSettings","PNG 和 JPEG 编码选项");
    auto formatMenu=formatSettings->menu();
    compression=choices(formatMenu,"PNG 无损压缩",{
        {"默认", -1},{"快速",20},{"平衡",60},{"高压缩",100}});
    menuHeading(formatMenu,"JPEG 编码");
    progressive=formatMenu->addAction("渐进式显示");progressive->setCheckable(true);
    optimize=formatMenu->addAction("优化编码表");optimize->setCheckable(true);
    auto option=[&](QString text,QWidget *widget) {
        auto row=new QHBoxLayout;auto l=label(text);l->setFixedWidth(78);widget->setAccessibleName(text);
        row->addWidget(l);row->addWidget(widget);widget->setFixedWidth(121);
        if(widget==format)row->addWidget(formatSettings);
        row->addStretch();encoding->addLayout(row);
    };
    option("格式",format);option("品质",quality);option("多核",threads);
    preserveExif=new QCheckBox("复制 EXIF 信息");preserveExif->setChecked(true);
    preserveExif->setToolTip("JPEG 和 PNG 保留可用 EXIF，包括源图片可能包含的拍摄位置。");
    auto keep=new QHBoxLayout;keep->addSpacing(84);keep->addWidget(preserveExif);encoding->addLayout(keep);
    adjust=new QCheckBox("应用当前图像效果和旋转");
    adjust->setVisible(value.active());adjust->setChecked(value.active());encoding->addWidget(adjust);
    fields->addSpacing(9);
    auto output=group(fields,"输出文件夹");output->setSpacing(7);output->setContentsMargins(10,10,10,10);
    auto pathRow=new QHBoxLayout;
    folder=new QLineEdit;folder->setObjectName("destination");folder->setAccessibleName("输出文件夹");
    auto choose=button("浏览…","chooseDirectory");pathRow->addWidget(folder,1);pathRow->addWidget(choose);output->addLayout(pathRow);
    output->addWidget(label("文件名前缀"));
    prefix=new QLineEdit("AstraView_");prefix->setObjectName("prefix");prefix->setAccessibleName("文件名前缀");
    prefix->setPlaceholderText("不加前缀");prefix->setMaxLength(64);output->addWidget(prefix);
    auto hint=label("同名自动编号，保留原文件。动画导出首帧。","font-size:12px;color:#bdbdbd");
    hint->setWordWrap(true);output->addWidget(hint);fields->addStretch();
    auto right=new QVBoxLayout;right->setContentsMargins(0,0,0,0);right->setSpacing(0);
    preview=new PreviewCanvas;right->addWidget(preview,1);
    bar=new QProgressBar;bar->setTextVisible(false);bar->setFixedHeight(4);bar->setValue(0);bar->hide();right->addWidget(bar);
    errors=new QPlainTextEdit;errors->setReadOnly(true);errors->setMaximumHeight(90);errors->hide();right->addWidget(errors);
    auto footer=new QHBoxLayout;footer->setContentsMargins(12,10,10,10);footer->setSpacing(8);
    summary=label("","color:#c7c7c7");summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    start=button("开始","convertStart");open=button("打开输出文件夹","showOutput");open->hide();
    auto cancel=button("关闭","closeConverter");
    for(auto b:{start,cancel,open}){b->setMinimumSize(50,38);}
    footer->addWidget(summary,1);footer->addWidget(open);footer->addWidget(cancel);footer->addWidget(start);right->addLayout(footer);
    layout->addLayout(right,1);
    int i=0;for(auto &e:items)add(e,i++==current);
    if(current>=0 && current<items.size())list->setCurrentItem(list->topLevelItem(current));
    QString base=items.isEmpty() || items.first().clipboard()?QStandardPaths::writableLocation(QStandardPaths::PicturesLocation):QFileInfo(items.first().path).absolutePath();
    if(base.isEmpty())base=QDir::homePath();
    folder->setText(QDir::toNativeSeparators(QDir(base).absoluteFilePath("AstraView")));
    auto toggle=[this](bool checked) {
        QSignalBlocker guard(list);
        for(int n=0;n<list->topLevelItemCount();++n)list->topLevelItem(n)->setCheckState(0,checked?Qt::Checked:Qt::Unchecked);
        recount();
    };
    connect(all,&QPushButton::clicked,this,[toggle]{toggle(true);});
    connect(off,&QPushButton::clicked,this,[toggle]{toggle(false);});
    connect(remove,&QPushButton::clicked,this,[this]{
        QSignalBlocker guard(list);
        for(int i=int(entries.size()-1);i>=0;--i)if(list->topLevelItem(i)->isSelected()) {
            delete list->takeTopLevelItem(i);entries.removeAt(i);
        }
        if(!list->currentItem() && !entries.isEmpty())list->setCurrentItem(list->topLevelItem(0));
        recount();queuePreview();
    });
    connect(addButton,&QPushButton::clicked,this,&Converter::addFiles);
    connect(choose,&QPushButton::clicked,this,[this]{
        auto dir=QFileDialog::getExistingDirectory(this,"输出文件夹",folder->text());
        if(!dir.isEmpty()) folder->setText(QDir::toNativeSeparators(dir));
    });
    connect(list,&QTreeWidget::itemChanged,this,&Converter::recount);
    connect(list,&QTreeWidget::currentItemChanged,this,&Converter::queuePreview);
    connect(resizeMode,&QComboBox::currentIndexChanged,this,&Converter::updateFields);
    connect(format,&QComboBox::currentIndexChanged,this,&Converter::updateFields);
    connect(resizeSettings->menu(),&QMenu::triggered,this,&Converter::updateFields);
    connect(formatMenu,&QMenu::triggered,this,&Converter::queuePreview);
    for(auto n:{widthField,heightField,quality})connect(n,&QSpinBox::valueChanged,this,&Converter::queuePreview);
    for(auto flag:{enlarge,preserveExif,adjust})connect(flag,&QCheckBox::toggled,this,&Converter::queuePreview);
    connect(rotation,&QButtonGroup::idClicked,this,&Converter::queuePreview);
    connect(prefix,&QLineEdit::textChanged,this,&Converter::queuePreview);
    connect(cancel,&QPushButton::clicked,this,&Converter::reject);
    connect(open,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(options.destination));});
    connect(start,&QPushButton::clicked,this,[this]{
        if(!running)begin();else{token->store(true);start->setEnabled(false);summary->setText("正在停止…");}
    });
    delay.setSingleShot(true);delay.setInterval(95);
    connect(&delay,&QTimer::timeout,this,&Converter::renderPreview);
    recount();updateFields();
}
Converter::~Converter() {
    if(token)token->store(true);
    if(previewToken)previewToken->store(true);
}
void Converter::add(const Entry &e,bool checked) {
    entries.append(e);
    auto item=new QTreeWidgetItem(list,{e.label(),displaySize(e.bytes)});
    item->setCheckState(0,checked?Qt::Checked:Qt::Unchecked);item->setToolTip(0,e.location());
}
void Converter::addFiles() {
    auto files=QFileDialog::getOpenFileNames(this,"添加要转换的图片",{},dialogFilter());if(files.isEmpty())return;
    QSignalBlocker guard(list);
    QHash<QString,int> index;for(int i=0;i<entries.size();++i)index.insert(entries[i].key(),i);
    auto include=[&](const Entry &entry) {
        auto key=entry.key();
        if(index.contains(key))list->topLevelItem(index.value(key))->setCheckState(0,Qt::Checked);
        else{index.insert(key,int(entries.size()));add(entry,true);}
    };
    for(auto &path:files) {
        if(archiveFile(path)) {
            auto set=scan({path});
            Passwords passwords;
            while(!set.lockedArchive.isEmpty()) {
                auto locked=set.lockedArchive;
                passwords[locked]=passwordPrompt(this,locked,bool(passwords.value(locked)));
                set=scan({path},false,{},passwords);
            }
            for(auto &e:std::as_const(set.entries))include(e);
            if(set.entries.isEmpty())QMessageBox::information(this,"无法添加",set.error);
        } else {
            QFileInfo file(path);include({file.absoluteFilePath(),{},file.size(),file.lastModified(),{}});
        }
    }
    if(!list->currentItem() && !entries.isEmpty()) list->setCurrentItem(list->topLevelItem(0));
    recount();queuePreview();
}
void Converter::recount() {
    int n=0;for(int i=0;i<list->topLevelItemCount();++i)if(list->topLevelItem(i)->checkState(0)==Qt::Checked)++n;
    count->setText(QString("已选 %1 / %2").arg(n).arg(entries.size()));start->setEnabled(n>0);
    count->setVisible(entries.size()>1);
    for(auto name:{"all","none"})findChild<QPushButton *>(name)->setVisible(entries.size()>1);
    summary->clear();
}
void Converter::updateFields() {
    const auto resize=Resize(resizeMode->currentIndex());
    widthField->setEnabled(resize!=Resize::Original&&resize!=Resize::Height);
    heightField->setEnabled(resize!=Resize::Original&&resize!=Resize::Width);
    enlarge->setEnabled(resize!=Resize::Original);
    resizeSettings->setEnabled(resize!=Resize::Original);
    sizes->setEnabled(resize!=Resize::Original);
    sharpness->setEnabled(sampling->checkedAction()->data().toInt()!=3);
    const auto f=format->currentData().toString();
    formatSettings->setEnabled(f=="auto" || f=="png" || f=="jpg");
    compression->setEnabled(f=="auto" || f=="png");
    progressive->setEnabled(f=="auto" || f=="jpg");
    optimize->setEnabled(f=="auto" || f=="jpg");
    quality->setEnabled(f!="png"&&f!="bmp");
    preserveExif->setEnabled(f=="auto"||f=="jpg"||f=="png");
    queuePreview();
}
Conversion Converter::values() const {
    Conversion o;
    o.destination=QDir::fromNativeSeparators(folder->text().trimmed());
    o.effects=adjust->isChecked()?effects:Effects{};
    o.manageColor=color;
    o.format=format->currentData().toString().toLatin1();o.quality=quality->value();
    o.sampling=sampling->checkedAction()->data().toInt();
    o.sharpness=sharpness->isEnabled()?sharpness->checkedAction()->data().toInt():0;
    o.encoding={compression->checkedAction()->data().toInt(),progressive->isChecked(),optimize->isChecked()};
    o.size={widthField->value(),heightField->value()};o.resize=Resize(resizeMode->currentIndex());
    o.prefix=prefix->text();o.enlarge=enlarge->isChecked();
    const int turns[]={0,-1,1,2,0};o.rotate=turns[qBound(0,rotation->checkedId(),4)];
    o.autoRotate=rotation->checkedId()==4;o.preserveExif=preserveExif->isChecked();
    return o;
}
void Converter::queuePreview() {
    if(running)return;
    if(previewToken)previewToken->store(true);
    delay.start();
}
void Converter::renderPreview() {
    int index=list->indexOfTopLevelItem(list->currentItem());
    if(index<0 || index>=entries.size()) {preview->populate({{},{},"","请添加图片"});return;}
    previewToken=std::make_shared<std::atomic_bool>(false);
    auto watcher=new QFutureWatcher<Preview>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,cancel=previewToken]{
        watcher->deleteLater();if(!cancelled(cancel))preview->populate(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([entry=entries.at(index),o=values(),cancel=previewToken]{return previewOne(entry,o,cancel);}));
}
void Converter::begin() {
    options=values();
    if(options.destination.isEmpty() || !QDir::isAbsolutePath(options.destination) || !QDir().mkpath(options.destination)) {
        QMessageBox::warning(this,"输出文件夹","请指定可写的绝对目录。");return;
    }
    delay.stop();if(previewToken)previewToken->store(true);
    token=std::make_shared<std::atomic_bool>(false);
    progress=succeeded=launched=0;
    parallel=threads->currentIndex()?threads->currentIndex():qBound(1,QThread::idealThreadCount()/3,3);
    todo.clear();
    for(int n=0;n<list->topLevelItemCount();++n)if(list->topLevelItem(n)->checkState(0)==Qt::Checked)todo.append(n);
    bar->show();bar->setRange(0,int(todo.size()));bar->setValue(0);
    running=true;inputs->setEnabled(false);
    errors->clear();errors->hide();open->hide();start->setText("停止");
    next();
}
void Converter::next() {
    if(launched==progress && (launched>=todo.size() || cancelled(token))) {finish();return;}
    while(launched-progress<parallel && launched<todo.size() && !cancelled(token)) {
        const int n=todo.at(launched++);
        auto entry=entries.at(n);
        list->scrollToItem(list->topLevelItem(n));list->setCurrentItem(list->topLevelItem(n));
        summary->setText(QString("正在转换 %1 / %2   %3").arg(launched).arg(todo.size()).arg(entry.label()));
        auto watcher=new QFutureWatcher<Converted>(this);
        connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,entry]{
            auto result=watcher->result();watcher->deleteLater();
            if(result.error.isEmpty()) ++succeeded;
            else if(!cancelled(token))errors->appendPlainText(entry.label()+"  ·  "+result.error);
            bar->setValue(++progress);
            next();
        });
        watcher->setFuture(QtConcurrent::run([entry,o=options,cancel=token]{return convertOne(entry,o,cancel);}));
    }
}
void Converter::finish() {
    running=false;
    summary->setText(cancelled(token)?QString("已停止   已保存 %1 张").arg(succeeded):
                     QString("转换完成   已保存 %1 张，失败 %2 张").arg(succeeded).arg(progress-succeeded));
    inputs->setEnabled(true);start->setText("重新开始");start->setEnabled(true);
    open->setVisible(succeeded>0);errors->setVisible(!errors->toPlainText().isEmpty());queuePreview();
}
void Converter::reject() {
    if(running){token->store(true);start->setEnabled(false);summary->setText("正在停止…");return;}
    QDialog::reject();
}
} // namespace view

