/****************************************************************************
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "VehicleVideoSources.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QSettings>
#include <QtCore/QUrl>
#include <QtNetwork/QHostAddress>

namespace {
constexpr auto settingsGroup = "VehicleVideoSources";
constexpr auto selectionKey = "VehicleVideoSources/selectedSysid";

QString message(const char *text)
{
    return QCoreApplication::translate("VehicleVideoSources", text);
}

QUrl udpUrl(const QString &endpoint)
{
    return QUrl(QStringLiteral("udp://") + endpoint, QUrl::StrictMode);
}
}

QString VehicleVideoSources::Source::uri() const
{
    if (endpoint.isEmpty()) {
        return {};
    }
    return transport == RtpUdpH264 ? udpUrl(endpoint).toString(QUrl::FullyEncoded)
                                  : QUrl(endpoint, QUrl::StrictMode).toString(QUrl::FullyEncoded);
}

void VehicleVideoSources::load()
{
    _sources.clear();
    QSettings settings;
    settings.beginGroup(settingsGroup);
    for (const QString &group : settings.childGroups()) {
        bool validGroup = false;
        const int sysid = group.toInt(&validGroup);
        if (!validGroup || QString::number(sysid) != group) {
            continue;
        }
        settings.beginGroup(group);
        const int transport = settings.value("transport", -1).toInt(&validGroup);
        const QString endpoint = settings.value("endpoint").toString();
        const QString name = settings.value("name").toString();
        settings.endGroup();

        if (validGroup && _validate(sysid, transport, endpoint).isEmpty()) {
            _sources.insert(sysid, { static_cast<Transport>(transport), endpoint, name });
        } else {
            qWarning() << "Ignoring invalid vehicle video mapping for SYSID" << sysid;
        }
    }
}

QVariantMap VehicleVideoSources::configuration(int sysid) const
{
    if (!_sources.contains(sysid)) {
        return {};
    }
    const Source entry = _sources.value(sysid);
    return {{ "transport", entry.transport }, { "endpoint", entry.endpoint }, { "name", entry.name }};
}

QString VehicleVideoSources::save(int sysid, int transport, const QString &endpoint, const QString &name)
{
    const QString trimmedEndpoint = endpoint.trimmed();
    const QString error = _validate(sysid, transport, trimmedEndpoint);
    if (!error.isEmpty()) {
        return error;
    }

    QSettings settings;
    settings.beginGroup(settingsGroup);
    settings.beginGroup(QString::number(sysid));
    settings.setValue("transport", transport);
    settings.setValue("endpoint", trimmedEndpoint);
    settings.setValue("name", name.trimmed());
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Unable to save the video source."));
    }

    _sources.insert(sysid, { static_cast<Transport>(transport), trimmedEndpoint, name.trimmed() });
    return {};
}

QString VehicleVideoSources::remove(int sysid)
{
    if (!_sources.contains(sysid)) {
        return {};
    }

    QSettings settings;
    settings.beginGroup(settingsGroup);
    settings.remove(QString::number(sysid));
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Unable to remove the video source."));
    }

    _sources.remove(sysid);
    return {};
}

int VehicleVideoSources::loadSelection()
{
    const int sysid = QSettings().value(selectionKey, 0).toInt();
    return validSysid(sysid) ? sysid : 0;
}

void VehicleVideoSources::saveSelection(int sysid)
{
    QSettings().setValue(selectionKey, sysid);
}

QString VehicleVideoSources::_validate(int sysid, int transport, const QString &endpoint) const
{
    if (!validSysid(sysid)) {
        return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Enter a MAVLink SYSID from 1 to 255."));
    }

    if (transport == RtspH264) {
        const QUrl url(endpoint, QUrl::StrictMode);
        if (!url.isValid() || url.scheme() != QStringLiteral("rtsp") || url.host().isEmpty()
            || url.port() == 0 || url.hasFragment()) {
            return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Enter a valid rtsp://host[:port]/path URL."));
        }
        return {};
    }

    if (transport != RtpUdpH264) {
        return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Choose RTP/UDP H.264 or RTSP H.264."));
    }

    const QUrl url = udpUrl(endpoint);
    const QHostAddress address(url.host());
    if (!url.isValid() || url.port() < 1 || address.protocol() != QAbstractSocket::IPv4Protocol
        || !url.path().isEmpty() || url.hasQuery() || url.hasFragment() || url.authority().contains('@')) {
        return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "Enter an IPv4 bind address and port, for example 0.0.0.0:5600."));
    }

    for (auto it = _sources.cbegin(); it != _sources.cend(); ++it) {
        if (it.key() == sysid || it->transport != RtpUdpH264) {
            continue;
        }
        const QUrl other = udpUrl(it->endpoint);
        const QHostAddress otherAddress(other.host());
        if (url.port() == other.port() && (address == otherAddress || address == QHostAddress::AnyIPv4
                                          || otherAddress == QHostAddress::AnyIPv4)) {
            return message(QT_TRANSLATE_NOOP("VehicleVideoSources", "This UDP bind endpoint conflicts with SYSID %1.")).arg(it.key());
        }
    }
    return {};
}
