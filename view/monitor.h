// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <functional>
#include <QCache>
#include <QColorSpace>
#include <QDateTime>
#include <QTimer>
#include <QWidget>

namespace view
{

// Resolve the profile of the monitor containing the largest part of this window.
QString monitorProfilePath ( WId id );

class MonitorProfile final : public QObject
{
    Q_OBJECT
public:
    explicit MonitorProfile ( QWidget* window, std::function<QString ( WId )> lookup = monitorProfilePath );
    void setEnabled ( bool on );
    void configurationChanged ();

signals:
    void targetChanged ( const QColorSpace& target );

protected:
    bool eventFilter ( QObject* object, QEvent* event ) override;

private:
    struct Profile
    {
        QDateTime   modified;
        qint64      size;
        QColorSpace color;
    };
    QWidget*                       host;
    std::function<QString ( WId )> resolve;
    QTimer                         poll, reload;
    QMetaObject::Connection        screen;
    QCache<QString, Profile>       profiles{ 16384 }; // KiB, including previously visited displays
    QColorSpace                    current;
    bool                           enabled = false;
    void                           refresh ();
    QColorSpace                    load ( const QString& path );
};
} // namespace view
