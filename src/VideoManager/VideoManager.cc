/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "VideoManager.h"
#include "AppSettings.h"
#include "MultiVehicleManager.h"
#include "QGCApplication.h"
#include "QGCCameraManager.h"
#include "QGCCorePlugin.h"
#include "QGCLoggingCategory.h"
#include "QmlObjectListModel.h"
#include "SettingsManager.h"
#include "SubtitleWriter.h"
#include "Vehicle.h"
#include "VideoReceiver.h"
#include "VideoSettings.h"
#ifdef QGC_GST_STREAMING
#include "GStreamer.h"
#else
#include "VideoItemStub.h"
#endif
#include "QtMultimediaReceiver.h"
#include "UVCReceiver.h"

#include <QtCore/qapplicationstatic.h>
#include <QtCore/QDir>
#include <QtCore/QScopedValueRollback>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtCore/QTimer>

QGC_LOGGING_CATEGORY(VideoManagerLog, "qgc.videomanager.videomanager")

static constexpr const char *kFileExtension[VideoReceiver::FILE_FORMAT_MAX + 1] = {
    "mkv",
    "mov",
    "mp4"
};

Q_APPLICATION_STATIC(VideoManager, _videoManagerInstance);

VideoManager::VideoManager(QObject *parent)
    : QObject(parent)
    , _subtitleWriter(new SubtitleWriter(this))
    , _videoSettings(SettingsManager::instance()->videoSettings())
{
    // qCDebug(VideoManagerLog) << this;

    (void) qRegisterMetaType<VideoReceiver::STATUS>("STATUS");

#ifdef QGC_GST_STREAMING
    if (!GStreamer::initialize()) {
        qCCritical(VideoManagerLog) << "Failed To Initialize GStreamer";
    }
#endif
}

VideoManager::~VideoManager()
{
    // qCDebug(VideoManagerLog) << this;
}

VideoManager *VideoManager::instance()
{
    return _videoManagerInstance();
}

void VideoManager::registerQmlTypes()
{
    (void) qmlRegisterUncreatableType<VideoManager>("QGroundControl.VideoManager", 1, 0, "VideoManager", "Reference only");
    (void) qmlRegisterUncreatableType<VideoReceiver>("QGroundControl", 1, 0, "VideoReceiver","Reference only");
#ifndef QGC_GST_STREAMING
    (void) qmlRegisterType<VideoItemStub>("org.freedesktop.gstreamer.Qt6GLVideoItem", 1, 0, "GstGLQt6VideoItem");
#endif
}

void VideoManager::init(QQuickWindow *window)
{
    if (_initialized) {
        return;
    }

    if (!window) {
        qCCritical(VideoManagerLog) << "Failed To Init Video Manager - window is NULL";
        return;
    }

    // TODO: VideoSettings _configChanged/streamConfiguredChanged
    (void) connect(_videoSettings->videoSource(), &Fact::rawValueChanged, this, &VideoManager::_videoSourceChanged);
    (void) connect(_videoSettings->udpUrl(), &Fact::rawValueChanged, this, &VideoManager::_videoSourceChanged);
    (void) connect(_videoSettings->rtspUrl(), &Fact::rawValueChanged, this, &VideoManager::_videoSourceChanged);
    (void) connect(_videoSettings->tcpUrl(), &Fact::rawValueChanged, this, &VideoManager::_videoSourceChanged);
    (void) connect(_videoSettings->aspectRatio(), &Fact::rawValueChanged, this, &VideoManager::aspectRatioChanged);
    (void) connect(_videoSettings->lowLatencyMode(), &Fact::rawValueChanged, this, &VideoManager::_synchronizeReceivers);
    (void) connect(_videoSettings->rtspTimeout(), &Fact::rawValueChanged, this, &VideoManager::_synchronizeReceivers);
    (void) connect(_videoSettings->streamEnabled(), &Fact::rawValueChanged, this, &VideoManager::_videoSourceChanged);
    (void) connect(_videoSettings->disableWhenDisarmed(), &Fact::rawValueChanged, this, &VideoManager::_synchronizeReceivers);

    _vehicleVideoSources.load();
    _selectedVideoSysid = VehicleVideoSources::loadSelection();

    auto *vehicles = MultiVehicleManager::instance();
    (void) connect(vehicles, &MultiVehicleManager::activeVehicleChanged, this, &VideoManager::_setActiveVehicle);
    (void) connect(vehicles, &MultiVehicleManager::vehicleAdded, this, &VideoManager::_watchVehicle);
    (void) connect(vehicles, &MultiVehicleManager::vehicleRemoved, this, &VideoManager::_vehicleVideoChoicesChanged);
    for (int i = 0; i < vehicles->vehicles()->count(); ++i) {
        _watchVehicle(vehicles->vehicles()->value<Vehicle*>(i));
    }

    static const QStringList videoStreamList = {
        "videoContent",
        "thermalVideo"
    };
    for (const QString &streamName : videoStreamList) {
        VideoReceiver *receiver = QGCCorePlugin::instance()->createVideoReceiver(this);
        if (!receiver) {
            continue;
        }
        receiver->setName(streamName);

        _initVideoReceiver(receiver, window);
    }

    _initialized = true;
    _setActiveVehicle(vehicles->activeVehicle());
    _vehicleVideoChoicesChanged();
    emit selectedVideoSysidChanged();
    window->scheduleRenderJob(new FinishVideoInitialization(), QQuickWindow::BeforeSynchronizingStage);
}

void VideoManager::cleanup()
{
    _renderReady = false;
    _videoPaused = true;
    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        (void) disconnect(receiver, nullptr, this, nullptr);
        void *sink = receiver->sink();
        delete receiver;
        QGCCorePlugin::instance()->releaseVideoSink(sink);
    }
    _videoReceivers.clear();
    _receiverStates.clear();
}

void VideoManager::_cleanupOldVideos()
{
    if (!SettingsManager::instance()->videoSettings()->enableStorageLimit()->rawValue().toBool()) {
        return;
    }

    const QString savePath = SettingsManager::instance()->appSettings()->videoSavePath();
    QDir videoDir = QDir(savePath);
    videoDir.setFilter(QDir::Files | QDir::Readable | QDir::NoSymLinks | QDir::Writable);
    videoDir.setSorting(QDir::Time);

    QStringList nameFilters;
    for (size_t i = 0; i < std::size(kFileExtension); i++) {
        nameFilters << QStringLiteral("*.") + kFileExtension[i];
    }

    videoDir.setNameFilters(nameFilters);
    QFileInfoList vidList = videoDir.entryInfoList();
    if (vidList.isEmpty()) {
        return;
    }

    uint64_t total = 0;
    for (const QFileInfo &video : std::as_const(vidList)) {
        total += video.size();
    }

    const uint64_t maxSize = SettingsManager::instance()->videoSettings()->maxVideoSize()->rawValue().toUInt() * qPow(1024, 2);
    while ((total >= maxSize) && !vidList.isEmpty()) {
        const QFileInfo info = vidList.takeLast();
        total -= info.size();
        const QString path = info.filePath();
        qCDebug(VideoManagerLog) << "Removing old video file:" << path;
        (void) QFile::remove(path);
    }
}

void VideoManager::startRecording(const QString &videoFile)
{
    const VideoReceiver::FILE_FORMAT fileFormat = static_cast<VideoReceiver::FILE_FORMAT>(_videoSettings->recordingFormat()->rawValue().toInt());
    if (!VideoReceiver::isValidFileFormat(fileFormat)) {
        qgcApp()->showAppMessage(tr("Invalid video format defined."));
        return;
    }

    _cleanupOldVideos();

    const QString savePath = SettingsManager::instance()->appSettings()->videoSavePath();
    if (savePath.isEmpty()) {
        qgcApp()->showAppMessage(tr("Unabled to record video. Video save path must be specified in Settings."));
        return;
    }

    const QString videoFileUrl = videoFile.isEmpty() ? QDateTime::currentDateTime().toString("yyyy-MM-dd_hh.mm.ss") : videoFile;
    const QString ext = kFileExtension[fileFormat];

    const QString videoFileNameTemplate = savePath + "/" + videoFileUrl + ".%1" + ext;

    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        if (!_acceptReceiverFrames(receiver)) {
            qCDebug(VideoManagerLog) << "Video receiver is not ready.";
            continue;
        }
        const int sysid = _receiverStates.value(receiver).session.sysid;
        const QString streamName = sysid ? QStringLiteral("sysid%1.").arg(sysid)
            : receiver->isThermal() ? QStringLiteral("thermalVideo.") : QString();
        const QString videoFileName = videoFileNameTemplate.arg(streamName);
        receiver->startRecording(videoFileName, fileFormat);
    }
}

void VideoManager::stopRecording()
{
    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        receiver->stopRecording();
    }
}

void VideoManager::grabImage(const QString &imageFile)
{
    if (vehicleVideoEnabled() && !decoding()) {
        return;
    }
    if (imageFile.isEmpty()) {
        _imageFile = SettingsManager::instance()->appSettings()->photoSavePath();
        _imageFile += QStringLiteral("/") + QDateTime::currentDateTime().toString("yyyy-MM-dd_hh.mm.ss.zzz") + QStringLiteral(".jpg");
    } else {
        _imageFile = imageFile;
    }

    emit imageFileChanged(_imageFile);

    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        receiver->takeScreenshot(_imageFile);
        // QSharedPointer<QQuickItemGrabResult> result = receiver->widget()->grabToImage(const QSize &targetSize = QSize())
    }
}

double VideoManager::aspectRatio() const
{
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (!receiver->isThermal() && pInfo && !pInfo->isThermal()) {
            return pInfo->aspectRatio();
        }
    }

    // FIXME: use _videoReceiver->videoSize() to calculate AR (if AR is not specified in the settings?)
    return _videoSettings->aspectRatio()->rawValue().toDouble();
}

double VideoManager::thermalAspectRatio() const
{
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (receiver->isThermal() && pInfo && pInfo->isThermal()) {
            return pInfo->aspectRatio();
        }
    }

    return 1.0;
}

double VideoManager::hfov() const
{
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (!receiver->isThermal() && pInfo && !pInfo->isThermal()) {
            return pInfo->hfov();
        }
    }

    return 1.0;
}

double VideoManager::thermalHfov() const
{
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (receiver->isThermal() && pInfo && pInfo->isThermal()) {
            return pInfo->hfov();
        }
    }

    return _videoSettings->aspectRatio()->rawValue().toDouble();
}

bool VideoManager::hasThermal() const
{
    if (vehicleVideoEnabled()) {
        return false;
    }
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (receiver->isThermal() && pInfo && pInfo->isThermal()) {
            return true;
        }
    }

    return false;
}

bool VideoManager::hasVideo() const
{
    return vehicleVideoEnabled()
        || (_videoSettings->streamEnabled()->rawValue().toBool() && _videoSettings->streamConfigured());
}

bool VideoManager::isUvc() const
{
    return (!_uvcVideoSourceID.isEmpty() && uvcEnabled() && hasVideo());
}

bool VideoManager::gstreamerEnabled()
{
#ifdef QGC_GST_STREAMING
    return true;
#else
    return false;
#endif
}

bool VideoManager::uvcEnabled()
{
    return UVCReceiver::enabled();
}

bool VideoManager::qtmultimediaEnabled()
{
    return QtMultimediaReceiver::enabled();
}

void VideoManager::setfullScreen(bool on)
{
    if (on) {
        on = vehicleVideoEnabled() ? _videoVehicleAvailable(_selectedVideoSysid)
            : _activeVehicle && !_activeVehicle->vehicleLinkManager()->communicationLost();
    }

    if (on != _fullScreen) {
        _fullScreen = on;
        emit fullScreenChanged();
    }
}

bool VideoManager::isStreamSource() const
{
    static const QStringList videoSourceList = {
        VideoSettings::videoSourceUDPH264,
        VideoSettings::videoSourceUDPH265,
        VideoSettings::videoSourceRTSP,
        VideoSettings::videoSourceTCP,
        VideoSettings::videoSourceMPEGTS,
        VideoSettings::videoSource3DRSolo,
        VideoSettings::videoSourceParrotDiscovery,
        VideoSettings::videoSourceYuneecMantisG,
        VideoSettings::videoSourceHerelinkAirUnit,
        VideoSettings::videoSourceHerelinkHotspot,
    };
    const QString videoSource = _videoSettings->videoSource()->rawValue().toString();
    return (vehicleVideoEnabled() || videoSourceList.contains(videoSource) || autoStreamConfigured());
}

bool VideoManager::vehicleVideoEnabled() const
{
    return gstreamerEnabled() && _videoSettings->videoSource()->rawValue().toString() == VideoSettings::videoSourceBySysid;
}

QVariantList VideoManager::vehicleVideoChoices() const
{
    QVariantList choices{ QVariantMap{{ "sysid", 0 }, { "text", tr("No video selected") }} };
    auto addChoice = [this, &choices](int sysid) {
        const auto source = _vehicleVideoSources.source(sysid);
        const QString identity = source.name.isEmpty() ? tr("SYSID %1").arg(sysid)
            : tr("SYSID %1 (%2)").arg(sysid).arg(source.name);
        QString availability;
        if (!_videoVehicleAvailable(sysid)) {
            availability = tr("Disconnected");
        } else if (_vehicleVideoSources.contains(sysid)) {
            availability = tr("Configured");
        } else {
            availability = tr("Unconfigured");
        }
        choices.append(QVariantMap{{ "sysid", sysid }, { "text", tr("%1 · %2").arg(identity, availability) }});
    };

    auto *manager = MultiVehicleManager::instance();
    for (int i = 0; i < manager->vehicles()->count(); ++i) {
        addChoice(manager->vehicles()->value<Vehicle*>(i)->id());
    }
    if (_selectedVideoSysid && !manager->getVehicleById(_selectedVideoSysid)) {
        addChoice(_selectedVideoSysid);
    }
    return choices;
}

QString VideoManager::vehicleVideoStatus() const
{
    if (!_selectedVideoSysid) {
        return tr("Select a video vehicle");
    }

    QString status;
    const auto *vehicle = MultiVehicleManager::instance()->getVehicleById(_selectedVideoSysid);
    if (!_videoVehicleAvailable(_selectedVideoSysid)) {
        status = tr("Disconnected");
    } else if (!_vehicleVideoSources.contains(_selectedVideoSysid)) {
        status = tr("Unconfigured");
    } else if (!_videoSettings->streamEnabled()->rawValue().toBool()) {
        status = tr("Video disabled");
    } else if (_videoSettings->disableWhenDisarmed()->rawValue().toBool() && !vehicle->armed()) {
        status = tr("Video paused while disarmed");
    } else {
        switch (_reception) {
        case Reception::Waiting: status = tr("Waiting for video"); break;
        case Reception::Unavailable: status = tr("Video unavailable"); break;
        case Reception::Stale: status = tr("Video stale"); break;
        case Reception::Decoding: status = tr("Decoding"); break;
        }
    }

    return tr("SYSID %1 · %2").arg(_selectedVideoSysid).arg(status);
}

void VideoManager::selectVehicleVideo(int sysid)
{
    if (!vehicleVideoEnabled() || sysid == _selectedVideoSysid
        || (sysid != 0 && !MultiVehicleManager::instance()->getVehicleById(sysid))) {
        return;
    }

    _selectedVideoSysid = sysid;
    VehicleVideoSources::saveSelection(sysid);
    _vehicleVideoChoicesChanged();
    emit selectedVideoSysidChanged();
}

QVariantMap VideoManager::vehicleVideoConfiguration(int sysid) const
{
    return _vehicleVideoSources.configuration(sysid);
}

QString VideoManager::saveVehicleVideoConfiguration(int sysid, int transport, const QString &endpoint, const QString &name)
{
    const QString error = _vehicleVideoSources.save(sysid, transport, endpoint, name);
    if (error.isEmpty()) {
        _vehicleVideoChoicesChanged();
    }
    return error;
}

QString VideoManager::removeVehicleVideoConfiguration(int sysid)
{
    const QString error = _vehicleVideoSources.remove(sysid);
    if (error.isEmpty()) {
        _vehicleVideoChoicesChanged();
    }
    return error;
}

void VideoManager::_watchVehicle(Vehicle *vehicle)
{
    auto *links = vehicle->vehicleLinkManager();
    (void) connect(links, &VehicleLinkManager::communicationLostChanged, this, &VideoManager::_vehicleVideoChoicesChanged);
    (void) connect(links, &VehicleLinkManager::primaryLinkChanged, this, &VideoManager::_vehicleVideoChoicesChanged);
    (void) connect(vehicle, &Vehicle::armedChanged, this, [this, vehicle](bool) {
        if (vehicleVideoEnabled() && vehicle->id() == _selectedVideoSysid) {
            _synchronizeReceivers();
        }
    });
    _vehicleVideoChoicesChanged();
}

void VideoManager::_vehicleVideoChoicesChanged()
{
    if (vehicleVideoEnabled()) {
        _synchronizeReceivers();
        _disableFullscreenIfUnavailable();
    }
    emit vehicleVideoChoicesChanged();
}

bool VideoManager::_videoVehicleAvailable(int sysid) const
{
    Vehicle *vehicle = sysid ? MultiVehicleManager::instance()->getVehicleById(sysid) : nullptr;
    if (!vehicle) {
        return false;
    }
    const auto *links = vehicle->vehicleLinkManager();
    const auto link = links->primaryLink().lock();
    return link && link->isConnected() && !links->communicationLost();
}

void VideoManager::_videoSourceChanged()
{
    if (_updatingSources) {
        return;
    }

    const QScopedValueRollback updating(_updatingSources, true);
    auto *camera = _activeVehicle && !vehicleVideoEnabled() ? _activeVehicle->cameraManager() : nullptr;
    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        receiver->setVideoStreamInfo(!camera ? nullptr
            : receiver->isThermal() ? camera->thermalStreamInstance() : camera->currentStreamInstance());
        _updateSettings(receiver);
    }
    (void) _updateUVC();
    _synchronizeReceivers();

    emit hasVideoChanged();
    emit isStreamSourceChanged();
    emit autoStreamConfiguredChanged();
    emit isAutoStreamChanged();
    emit aspectRatioChanged();
    _disableFullscreenIfUnavailable();
}

bool VideoManager::_updateUVC()
{
    bool result = false;

    const QString oldUvcVideoSrcID = _uvcVideoSourceID;

    if (!uvcEnabled() || !hasVideo() || isStreamSource()) {
        _uvcVideoSourceID = QString();
    } else {
        _uvcVideoSourceID = UVCReceiver::getSourceId();
    }

    if (oldUvcVideoSrcID != _uvcVideoSourceID) {
        qCDebug(VideoManagerLog) << "UVC changed from [" << oldUvcVideoSrcID << "] to [" << _uvcVideoSourceID << "]";
        if (!_uvcVideoSourceID.isEmpty()) {
            UVCReceiver::checkPermission();
        }
        result = true;
        emit uvcVideoSourceIDChanged();
        emit isUvcChanged();
    }

    return result;
}

bool VideoManager::autoStreamConfigured() const
{
    if (vehicleVideoEnabled()) {
        return false;
    }
    for (VideoReceiver *receiver : _videoReceivers) {
        QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
        if (!receiver->isThermal() && pInfo && !pInfo->isThermal()) {
            return !pInfo->uri().isEmpty();
        }
    }

    return false;
}

bool VideoManager::_updateAutoStream(VideoReceiver *receiver)
{
    const QGCVideoStreamInfo *pInfo = receiver->videoStreamInfo();
    if (!pInfo) {
        return false;
    }

    QString source, url;
    switch (pInfo->type()) {
    case VIDEO_STREAM_TYPE_RTSP:
        source = VideoSettings::videoSourceRTSP;
        url = pInfo->uri();
        if (source == VideoSettings::videoSourceRTSP) {
            _videoSettings->rtspUrl()->setRawValue(url);
        }
        break;
    case VIDEO_STREAM_TYPE_TCP_MPEG:
        source = VideoSettings::videoSourceTCP;
        url = pInfo->uri();
        break;
    case VIDEO_STREAM_TYPE_RTPUDP:
        if (pInfo->encoding() == VIDEO_STREAM_ENCODING_H265) {
            source = VideoSettings::videoSourceUDPH265;
            url = pInfo->uri().contains("udp265://") ? pInfo->uri() : QStringLiteral("udp265://0.0.0.0:%1").arg(pInfo->uri());
        } else {
            source = VideoSettings::videoSourceUDPH264;
            url = pInfo->uri().contains("udp://") ? pInfo->uri() : QStringLiteral("udp://0.0.0.0:%1").arg(pInfo->uri());
        }
        break;
    case VIDEO_STREAM_TYPE_MPEG_TS:
        source = VideoSettings::videoSourceMPEGTS;
        url = pInfo->uri().contains("mpegts://") ? pInfo->uri() : QStringLiteral("mpegts://0.0.0.0:%1").arg(pInfo->uri());
        break;
    default:
        qCWarning(VideoManagerLog) << "Unknown VIDEO_STREAM_TYPE";
        source = VideoSettings::videoSourceNoVideo;
        url = pInfo->uri();
        break;
    }

    const bool settingsChanged = _updateNativeUri(receiver, url);
    if (settingsChanged && !receiver->isThermal()) {
        _videoSettings->videoSource()->setRawValue(source);
    }

    return settingsChanged;
}

bool VideoManager::_updateNativeUri(VideoReceiver *receiver, const QString &uri)
{
    QString &nativeUri = _receiverStates[receiver].nativeUri;
    if (uri == nativeUri) {
        return false;
    }
    nativeUri = uri;
    return true;
}

bool VideoManager::_updateSettings(VideoReceiver *receiver)
{
    if (vehicleVideoEnabled()) {
        return _updateNativeUri(receiver, {});
    }

    if (receiver->videoStreamInfo()) {
        return _updateAutoStream(receiver);
    }

    if (receiver->isThermal()) {
        return _updateNativeUri(receiver, {});
    }

    bool settingsChanged = false;
    const QString source = _videoSettings->videoSource()->rawValue().toString();
    if (source == VideoSettings::videoSourceUDPH264) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("udp://%1").arg(_videoSettings->udpUrl()->rawValue().toString()));
    } else if (source == VideoSettings::videoSourceUDPH265) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("udp265://%1").arg(_videoSettings->udpUrl()->rawValue().toString()));
    } else if (source == VideoSettings::videoSourceMPEGTS) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("mpegts://%1").arg(_videoSettings->udpUrl()->rawValue().toString()));
    } else if (source == VideoSettings::videoSourceRTSP) {
        settingsChanged |= _updateNativeUri(receiver, _videoSettings->rtspUrl()->rawValue().toString());
    } else if (source == VideoSettings::videoSourceTCP) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("tcp://%1").arg(_videoSettings->tcpUrl()->rawValue().toString()));
    } else if (source == VideoSettings::videoSource3DRSolo) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("udp://0.0.0.0:5600"));
    } else if (source == VideoSettings::videoSourceParrotDiscovery) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("udp://0.0.0.0:8888"));
    } else if (source == VideoSettings::videoSourceYuneecMantisG) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("rtsp://192.168.42.1:554/live"));
    } else if (source == VideoSettings::videoSourceHerelinkAirUnit) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("rtsp://192.168.0.10:8554/H264Video"));
    } else if (source == VideoSettings::videoSourceHerelinkHotspot) {
        settingsChanged |= _updateNativeUri(receiver, QStringLiteral("rtsp://192.168.43.1:8554/fpv_stream"));
    } else if ((source == VideoSettings::videoDisabled) || (source == VideoSettings::videoSourceNoVideo)) {
        settingsChanged |= _updateNativeUri(receiver, QString());
    } else {
        settingsChanged |= _updateNativeUri(receiver, QString());
        if (!isUvc()) {
            qCCritical(VideoManagerLog) << "Video source URI \"" << source << "\" is not supported. Please add support!";
        }
    }

    return settingsChanged;
}

void VideoManager::_setActiveVehicle(Vehicle *vehicle)
{
    qCDebug(VideoManagerLog) << Q_FUNC_INFO << "new vehicle" << vehicle << "old active vehicle" << _activeVehicle;

    if (_activeVehicle) {
        (void) disconnect(_activeVehicle->vehicleLinkManager(), &VehicleLinkManager::communicationLostChanged, this, &VideoManager::_communicationLostChanged);
        auto cameraManager = _activeVehicle->cameraManager();
        if (cameraManager) {
            MavlinkCameraControl *pCamera = cameraManager->currentCameraInstance();
            if (pCamera && !vehicleVideoEnabled()) {
                pCamera->stopStream();
            }
            (void) disconnect(cameraManager, &QGCCameraManager::streamChanged, this, &VideoManager::_videoSourceChanged);
        }

    }

    _activeVehicle = vehicle;
    if (_activeVehicle) {
        (void) connect(_activeVehicle->vehicleLinkManager(), &VehicleLinkManager::communicationLostChanged, this, &VideoManager::_communicationLostChanged);
        if (_activeVehicle->cameraManager()) {
            (void) connect(_activeVehicle->cameraManager(), &QGCCameraManager::streamChanged, this, &VideoManager::_videoSourceChanged);
            MavlinkCameraControl *pCamera = _activeVehicle->cameraManager()->currentCameraInstance();
            if (pCamera && !vehicleVideoEnabled()) {
                pCamera->resumeStream();
            }
        }

    }
    if (!vehicleVideoEnabled()) {
        _videoSourceChanged();
    }
}

void VideoManager::_communicationLostChanged(bool)
{
    _disableFullscreenIfUnavailable();
}

void VideoManager::_disableFullscreenIfUnavailable()
{
    if (_fullScreen) {
        setfullScreen(true);
    }
}

VideoManager::Stream VideoManager::_requestedStream(VideoReceiver *receiver) const
{
    if (!_renderReady || _videoPaused || !_videoSettings->streamEnabled()->rawValue().toBool()) {
        return {};
    }

    const bool lowLatency = _videoSettings->lowLatencyMode()->rawValue().toBool();
    const uint32_t rtspTimeout = _videoSettings->rtspTimeout()->rawValue().toUInt();
    if (!vehicleVideoEnabled()) {
        const QString uri = _receiverStates.value(receiver).nativeUri;
        const uint32_t timeout = uri.startsWith(QLatin1String("rtsp"), Qt::CaseInsensitive) ? rtspTimeout : 3;
        return uri.isEmpty() ? Stream() : Stream{ uri, timeout, 0, lowLatency };
    }

    if (receiver->isThermal() || !_videoVehicleAvailable(_selectedVideoSysid) || !_vehicleVideoSources.contains(_selectedVideoSysid)) {
        return {};
    }
    const auto *vehicle = MultiVehicleManager::instance()->getVehicleById(_selectedVideoSysid);
    if (_videoSettings->disableWhenDisarmed()->rawValue().toBool() && !vehicle->armed()) {
        return {};
    }
    const auto source = _vehicleVideoSources.source(_selectedVideoSysid);
    const uint32_t timeout = source.transport == VehicleVideoSources::RtspH264 ? rtspTimeout : 3;
    return { source.uri(), timeout, _selectedVideoSysid, lowLatency };
}

void VideoManager::_synchronizeReceivers()
{
    for (VideoReceiver *receiver : std::as_const(_videoReceivers)) {
        _synchronizeReceiver(receiver);
    }
    emit vehicleVideoStatusChanged();
}

bool VideoManager::_receiverCanStart(VideoReceiver *receiver) const
{
    const Stream wanted = _receiverStates.value(receiver).requested;
    if (wanted.uri.isEmpty() || (wanted.sysid && !receiver->sink())) {
        return false;
    }

    // A native thermal pipeline must finish stopping before managed video starts, and
    // a managed pipeline must finish stopping before the native thermal path starts.
    for (auto it = _receiverStates.cbegin(); it != _receiverStates.cend(); ++it) {
        if (it.key() != receiver && (wanted.sysid || it->session.sysid)
            && (it->phase == ReceiverPhase::Starting || it->phase == ReceiverPhase::Running || it->phase == ReceiverPhase::Stopping)) {
            return false;
        }
    }
    return true;
}

void VideoManager::_synchronizeReceiver(VideoReceiver *receiver)
{
    ReceiverState &state = _receiverStates[receiver];
    const Stream requested = _requestedStream(receiver);
    if (!(state.requested == requested)) {
        state.requested = requested;
        ++state.retryTicket;
        if (state.phase == ReceiverPhase::Retry) {
            state.phase = ReceiverPhase::Idle;
        }
        if (!receiver->isThermal()) {
            _setDecoding(false);
            _setStreaming(false);
            if (_videoSize.isValid()) {
                _videoSize = QSize();
                emit videoSizeChanged();
            }
            _setReception(Reception::Waiting);
        }
    }

    switch (state.phase) {
    case ReceiverPhase::Starting:
    case ReceiverPhase::Stopping:
    case ReceiverPhase::Retry:
        return;
    case ReceiverPhase::Running:
        if (!(state.session == state.requested)) {
            state.phase = ReceiverPhase::Stopping;
            receiver->stop();
        }
        return;
    case ReceiverPhase::Idle:
        if (!_receiverCanStart(receiver)) {
            return;
        }
        // The worker has drained the previous pipeline when it reports stop complete.
        // Leave the receiver's inputs untouched until then, even if the request changes again.
        state.session = state.requested;
        state.phase = ReceiverPhase::Starting;
        receiver->setUri(state.session.uri);
        receiver->setLowLatency(state.session.lowLatency);
        receiver->setH264Only(state.session.sysid != 0);
        if (state.session.sysid) {
            qCDebug(VideoManagerLog) << "Starting video for SYSID" << state.session.sysid;
        }
        receiver->start(state.session.timeout);
        break;
    }
}

void VideoManager::_retryReceiver(VideoReceiver *receiver)
{
    ReceiverState &state = _receiverStates[receiver];
    state.phase = ReceiverPhase::Retry;
    const unsigned ticket = ++state.retryTicket;
    QTimer::singleShot(1000, receiver, [this, receiver, ticket]() {
        ReceiverState &current = _receiverStates[receiver];
        if (current.phase == ReceiverPhase::Retry && current.retryTicket == ticket) {
            current.phase = ReceiverPhase::Idle;
            _synchronizeReceiver(receiver);
        }
    });
}

bool VideoManager::_acceptReceiverFrames(VideoReceiver *receiver) const
{
    const auto it = _receiverStates.constFind(receiver);
    return it != _receiverStates.cend()
        && (it->phase == ReceiverPhase::Running || (!it->session.sysid && it->phase == ReceiverPhase::Starting))
        && it->session == it->requested;
}

void VideoManager::_setDecoding(bool active)
{
    if (_decoding != active) {
        _decoding = active;
        emit decodingChanged();
    }
}

void VideoManager::_setStreaming(bool active)
{
    if (_streaming != active) {
        _streaming = active;
        emit streamingChanged();
    }
}

void VideoManager::_setReception(Reception reception)
{
    if (_reception != reception) {
        _reception = reception;
        emit vehicleVideoStatusChanged();
    }
}

void VideoManager::_receiverInterrupted(VideoReceiver *receiver)
{
    if (receiver->isThermal()) {
        return;
    }
    _setDecoding(false);
    _setStreaming(false);
    if (_receiverStates.value(receiver).session.sysid) {
        _setReception(_reception == Reception::Decoding || _reception == Reception::Stale
            ? Reception::Stale : Reception::Unavailable);
    }
}

void VideoManager::stopVideo()
{
    _videoPaused = true;
    _synchronizeReceivers();
}

void VideoManager::_initVideoReceiver(VideoReceiver *receiver, QQuickWindow *window)
{
    if (_videoReceivers.contains(receiver)) {
        qCWarning(VideoManagerLog) << "Receiver already initialized";
    }

    QQuickItem *widget = window->findChild<QQuickItem*>(receiver->name());
    if (!widget) {
        qCCritical(VideoManagerLog) << "stream widget not found" << receiver->name();
    }
    receiver->setWidget(widget);

    void *sink = QGCCorePlugin::instance()->createVideoSink(receiver->widget(), receiver);
    if (!sink) {
        qCCritical(VideoManagerLog) << "createVideoSink() failed" << receiver->name();
    }
    receiver->setSink(sink);

    _receiverStates.insert(receiver, {});
    (void) connect(receiver, &VideoReceiver::onStartComplete, this, [this, receiver](VideoReceiver::STATUS status) {
        auto &state = _receiverStates[receiver];
        if (state.phase != ReceiverPhase::Starting) {
            return;
        }

        qCDebug(VideoManagerLog) << "Video" << receiver->name() << "Start complete, status:" << status;
        if (status == VideoReceiver::STATUS_OK) {
            state.phase = ReceiverPhase::Running;
            receiver->setStarted(true);
            if (!(state.session == state.requested)) {
                _synchronizeReceiver(receiver);
            } else if (receiver->sink()) {
                receiver->startDecoding(receiver->sink());
            }
            return;
        }

        state.phase = ReceiverPhase::Idle;
        if (!(state.session == state.requested)) {
            _synchronizeReceivers();
            return;
        }
        _receiverInterrupted(receiver);
        if (status != VideoReceiver::STATUS_INVALID_URL) {
            _retryReceiver(receiver);
        }
    });

    (void) connect(receiver, &VideoReceiver::onStopComplete, this, [this, receiver](VideoReceiver::STATUS status) {
        auto &state = _receiverStates[receiver];
        if (state.phase != ReceiverPhase::Running && state.phase != ReceiverPhase::Stopping) {
            return;
        }
        const bool interrupted = (state.phase == ReceiverPhase::Running) && (state.session == state.requested);
        if (state.session.sysid) {
            qCDebug(VideoManagerLog) << "Stopped video for SYSID" << state.session.sysid << "status:" << status;
        }
        state.phase = ReceiverPhase::Idle;
        receiver->setStarted(false);
        if (interrupted) {
            _receiverInterrupted(receiver);
            _retryReceiver(receiver);
        } else {
            _synchronizeReceivers();
        }
    });

    (void) connect(receiver, &VideoReceiver::timeout, this, [this, receiver]() {
        if (_acceptReceiverFrames(receiver)) {
            _receiverInterrupted(receiver);
            // The GStreamer watchdog stops its pipeline before delivering onStopComplete.
            if (!gstreamerEnabled()) {
                receiver->stop();
            }
        }
    });

    (void) connect(receiver, &VideoReceiver::onStartDecodingComplete, this, [this, receiver](VideoReceiver::STATUS status) {
        if (status != VideoReceiver::STATUS_OK && _acceptReceiverFrames(receiver)) {
            _receiverInterrupted(receiver);
            receiver->stop();
        }
    });

    (void) connect(receiver, &VideoReceiver::streamingChanged, this, [this, receiver](bool active) {
        if (!receiver->isThermal() && _acceptReceiverFrames(receiver)) {
            _setStreaming(active);
        }
    });

    (void) connect(receiver, &VideoReceiver::decodingChanged, this, [this, receiver](bool active) {
        if (!receiver->isThermal() && _acceptReceiverFrames(receiver)) {
            _setDecoding(active);
            const int sysid = _receiverStates.value(receiver).session.sysid;
            if (active && sysid) {
                qCDebug(VideoManagerLog) << "Decoding video for SYSID" << sysid;
                _setReception(Reception::Decoding);
            } else if (sysid) {
                _receiverInterrupted(receiver);
            }
        }
    });

    (void) connect(receiver, &VideoReceiver::recordingChanged, this, [this, receiver](bool active) {
        qCDebug(VideoManagerLog) << "Video" << receiver->name() << "recording changed, active:" << (active ? "yes" : "no");
        if (!receiver->isThermal()) {
            _recording = active;
            if (!active) {
                _subtitleWriter->stopCapturingTelemetry();
            }
            emit recordingChanged();
        }
    });

    (void) connect(receiver, &VideoReceiver::recordingStarted, this, [this, receiver](const QString &filename) {
        qCDebug(VideoManagerLog) << "Video" << receiver->name() << "recording started";
        if (!receiver->isThermal() && !_receiverStates.value(receiver).session.sysid) {
            _subtitleWriter->startCapturingTelemetry(filename, videoSize());
        }
    });

    (void) connect(receiver, &VideoReceiver::videoSizeChanged, this, [this, receiver](QSize size) {
        qCDebug(VideoManagerLog) << "Video" << receiver->name() << "resized. New resolution:" << size.width() << "x" << size.height();
        if (!receiver->isThermal() && _acceptReceiverFrames(receiver)) {
            _videoSize = size;
            emit videoSizeChanged();
        }
    });

    (void) connect(receiver, &VideoReceiver::onTakeScreenshotComplete, this, [receiver](VideoReceiver::STATUS status) {
        if (status == VideoReceiver::STATUS_OK) {
            qCDebug(VideoManagerLog) << "Video" << receiver->name() << "screenshot taken";
        } else {
            qCWarning(VideoManagerLog) << "Video" << receiver->name() << "screenshot failed";
        }
    });

    _videoReceivers.append(receiver);
}

void VideoManager::startVideo()
{
    _renderReady = true;
    _videoPaused = false;
    _synchronizeReceivers();
}

/*===========================================================================*/

FinishVideoInitialization::FinishVideoInitialization()
    : QRunnable()
{
    // qCDebug(VideoManagerLog) << this;
}

FinishVideoInitialization::~FinishVideoInitialization()
{
    // qCDebug(VideoManagerLog) << this;
}

void FinishVideoInitialization::run()
{
    VideoManager *manager = VideoManager::instance();
    (void) QMetaObject::invokeMethod(manager, &VideoManager::startVideo, Qt::QueuedConnection);
}
