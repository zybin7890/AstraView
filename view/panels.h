#pragma once
#include "operations.h"

#include <array>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QSlider;
class QPushButton;
class QVBoxLayout;
class QStackedWidget;
namespace view
{
class Histogram;
class InfoOverlay final : public QWidget
{
    Q_OBJECT
public:
    explicit InfoOverlay ( QWidget* parent );
    void updateData ( const Entry&, const Photo&, int index, int total );
signals:
    void dismiss ();
    void copy ();
    void details ();
    void prompts ();

protected:
    void paintEvent ( QPaintEvent* ) override;

private:
    QStringList  lines;
    QPushButton* promptButton;
};

class Panel final : public QWidget
{
    Q_OBJECT
public:
    explicit Panel ( QWidget* );
    void    setInfo ( const Entry&, const Photo&, const QImage& displayed );
    void    setEffects ( const Effects& );
    void    select ( int page );
    int     page () const;
    QString information () const
    {
        return summary;
    }
signals:
    void dismiss ();
    void modify ( view::Effects );
    void copy ();
    void save ();
    void prompts ();
    void crop ();
    void reset ();

private:
    QStackedWidget*           stack;
    QLabel *                  title, *name;
    QVBoxLayout*              rows;
    Histogram*                levels;
    QString                   summary;
    Effects                   effects;
    bool                      syncing = false;
    std::array<QSlider*, 4>   sliders{};
    std::array<QLabel*, 4>    values{};
    std::array<QCheckBox*, 5> flags{};
    QComboBox*                channel;
    QWidget*                  buildInfo ();
    QWidget*                  buildEffects ();
    void                      edited ();
};
} // namespace view
