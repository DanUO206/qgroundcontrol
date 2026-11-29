#pragma once

#include <QtCore/QObject>
#include <QtQmlIntegration/QtQmlIntegration>

/// Local UI boundary for future ROS2 actions. It deliberately has no vehicle
/// or MAVLink side effects until a later integration task defines the ROS2
/// contract.
class DuoOperationalActions : public QObject
{
    Q_OBJECT
    QML_UNCREATABLE("")
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)

public:
    explicit DuoOperationalActions(QObject* parent = nullptr);

    static DuoOperationalActions* instance();

    QString status() const { return _status; }

    Q_INVOKABLE void requestFollowUgv();
    Q_INVOKABLE void requestLocateUgv();

signals:
    void followUgvRequested();
    void locateUgvRequested();
    void statusChanged();

private:
    void _setStatus(const QString& status);

    QString _status;
};
