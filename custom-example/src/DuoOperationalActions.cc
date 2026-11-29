#include "DuoOperationalActions.h"

#include <QtCore/QApplicationStatic>

Q_APPLICATION_STATIC(DuoOperationalActions, _duoOperationalActions)

DuoOperationalActions::DuoOperationalActions(QObject* parent)
    : QObject(parent)
{
}

DuoOperationalActions* DuoOperationalActions::instance()
{
    return _duoOperationalActions();
}

void DuoOperationalActions::requestFollowUgv()
{
    emit followUgvRequested();
    _setStatus(QStringLiteral("Not connected — ROS2 integration pending"));
}

void DuoOperationalActions::requestLocateUgv()
{
    emit locateUgvRequested();
    _setStatus(QStringLiteral("Not connected — ROS2 integration pending"));
}

void DuoOperationalActions::_setStatus(const QString& status)
{
    if (_status == status) {
        return;
    }
    _status = status;
    emit statusChanged();
}
