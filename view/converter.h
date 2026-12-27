#pragma once
#include "operations.h"

#include <QDialog>
#include <QSet>
#include <QTimer>
class QActionGroup;
class QToolButton;
class QButtonGroup;
class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QTreeWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QLabel;
class QPlainTextEdit;
class QSettings;
namespace view
{
class PreviewCanvas;
class Converter final : public QDialog
{
    Q_OBJECT
public:
    Converter (
        QWidget*            owner,
        const QList<Entry>& entries,
        int                 index,
        const Effects&,
        bool       color,
        QSettings* settings = nullptr
    );
    ~Converter () override;
    void reject () override;

protected:
    void resizeEvent ( QResizeEvent* ) override;
    void dragEnterEvent ( QDragEnterEvent* ) override;
    void dropEvent ( QDropEvent* ) override;

private:
    QList<Entry>    entries;
    Effects         effects;
    bool            color = true, running = false;
    QTreeWidget*    list;
    QComboBox *     format, *resizeMode, *threads, *location;
    QToolButton *   resizeSettings, *sizes, *formatSettings;
    QActionGroup *  sampling, *sharpness, *compression;
    QAction *       progressive, *optimize;
    QButtonGroup*   rotation;
    QSpinBox *      quality, *widthField, *heightField;
    QCheckBox *     enlarge, *adjust, *preserveExif;
    QLineEdit *     folder, *prefix, *subfolder, *outputTarget;
    QLabel *        summary, *count;
    QBoxLayout*     footer = nullptr;
    QWidget*        inputs;
    QProgressBar*   bar;
    QPushButton *   start, *open;
    QPlainTextEdit* errors;
    PreviewCanvas*  preview;
    QTimer          delay;
    QString         previewName;
    QSet<QString>   savedFolders;
    bool            hasSelection = false;
    QList<int>      todo;
    Conversion      options;
    Cancel          token, previewToken;
    int             progress = 0, succeeded = 0, launched = 0, parallel = 1;
    void            add ( const Entry&, bool checked );
    void            addFiles ( const QStringList& files );
    void            recount ();
    void            setupSizes ( QSettings* );
    QList<QSize>    editPresets ();
    QString         outputFolder ( const Entry& ) const;
    void            updateOutput ();
    void            updateFields ();
    void            queuePreview ();
    void            renderPreview ();
    Conversion      values () const;
    void            begin ();
    void            next ();
    void            finish ();
};
} // namespace view
