/****************************************************************************
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#pragma once

#include <QtCore/QMap>
#include <QtCore/QString>
#include <QtCore/QVariantMap>

class VehicleVideoSources
{
public:
    enum Transport { RtpUdpH264, RtspH264 };

    struct Source {
        Transport transport = RtpUdpH264;
        QString endpoint;
        QString name;
        QString uri() const;
    };

    static bool validSysid(int sysid) { return sysid > 0 && sysid <= 255; }

    void load();
    bool contains(int sysid) const { return _sources.contains(sysid); }
    Source source(int sysid) const { return _sources.value(sysid); }
    QVariantMap configuration(int sysid) const;
    QString save(int sysid, int transport, const QString &endpoint, const QString &name);
    QString remove(int sysid);
    static int loadSelection();
    static void saveSelection(int sysid);

private:
    QString _validate(int sysid, int transport, const QString &endpoint) const;
    QMap<int, Source> _sources;
};
