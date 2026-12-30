#pragma once
#include "source.h"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QIcon>
#include <QSpinBox>
#include <QToolButton>
#include <QWidget>

class QInputDialog;
class QLabel;
class QPainter;
class QVariantAnimation;

namespace view
{
struct Colors
{
    QColor canvas, window, panel, hover, pressed, outline;
    QColor text, muted, disabled, accent, selection;
    bool dark;
};
const Colors& colors ();
void applyTheme ( int preference );
enum class Glyph
{
    Open,
    Folder,
    Back,
    Forward,
    First,
    Last,
    Grid,
    Strip,
    View,
    Width,
    Actual,
    Fit,
    Double,
    Vertical,
    Sort,
    Full,
    ExitFull,
    Minus,
    Plus,
    Rotate,
    Flip,
    RotateL,
    Info,
    Save,
    Convert,
    Heart,
    Sliders,
    Play,
    Pause,
    PreviousFrame,
    NextFrame,
    Close,
    More,
    Down,
    Reset,
    Crop,
    Copy,
    Paste,
    Print,
    Remove,
    Settings,
    Dots,
    Clock,
    Pin,
    File,
    Help,
    Check,
    Search,
    Trash,
    Keyboard,
    Mouse,
    Globe,
    Bookmark,
    Palette,
    Text,
    Rename,
    List,
    Hdr
};
QIcon        icon ( Glyph glyph, QColor color = {} );
QToolButton* tool ( Glyph, const QString& name, const QString& tip, int side = 36 );
QLabel*      label ( const QString& text, const QString& style = {} );
QWidget*     divider ( bool horizontal = false );
void         styleApp ();
void         darkTitleBar ( QWidget* );
bool         runInput ( QInputDialog&, const QString& cancelText = "取消" );
Secret       passwordPrompt ( QWidget*, const QString& archive, bool retry );
class Switch final : public QCheckBox
{
    qreal              position;
    QVariantAnimation* slide;

public:
    explicit Switch ( bool value, QWidget* owner = nullptr );
    void paintEvent ( QPaintEvent* ) override;

protected:
    void checkStateSet () override;
    bool hitButton ( const QPoint& p ) const override
    {
        return rect ().contains ( p );
    }
};
class Combo final : public QComboBox
{
public:
    explicit Combo ( QWidget* parent = nullptr );
    void paintEvent ( QPaintEvent* ) override;
    void showPopup () override;

protected:
    void wheelEvent ( QWheelEvent* ) override;
};
class Stepper final : public QSpinBox
{
public:
    explicit Stepper ( QWidget* parent = nullptr );
    void paintEvent ( QPaintEvent* ) override;

protected:
    void wheelEvent ( QWheelEvent* ) override;
};
} // namespace view
