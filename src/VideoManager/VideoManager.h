/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#pragma once

#include "VehicleVideoSources.h"

#include <QtCore/QHash>
#include <QtCore/QLoggingCategory>
#include <QtCore/QVariantList>
#include <QtCore/QObject>
#include <QtCore/QRunnable>
#include <QtCore/QSize>
// #include <QtQmlIntegration/QtQmlIntegration>

Q_DECLARE_LOGGING_CATEGORY(VideoManagerLog)

class QQuickWindow;
class FinishVideoInitialization;
class SubtitleWriter;
class Vehicle;
class VideoReceiver;
class VideoSettings;

class VideoManager : public QObject
{
    Q_OBJECT
    // QML_ELEMENT
    // QML_UNCREATABLE("")
    Q_MOC_INCLUDE("Vehicle.h")
    Q_PROPERTY(bool     gstreamerEnabled        READ gstreamerEnabled                           CONSTANT)
    Q_PROPERTY(bool     qtmultimediaEnabled     READ qtmultimediaEnabled                        CONSTANT)
    Q_PROPERTY(bool     uvcEnabled              READ uvcEnabled                                 CONSTANT)
    Q_PROPERTY(bool     vehicleVideoEnabled    READ vehicleVideoEnabled                         NOTIFY hasVideoChanged)
    Q_PROPERTY(QVariantList vehicleVideoChoices READ vehicleVideoChoices                        NOTIFY vehicleVideoChoicesChanged)
    Q_PROPERTY(int      selectedVideoSysid     READ selectedVideoSysid                          NOTIFY selectedVideoSysidChanged)
    Q_PROPERTY(QString  vehicleVideoStatus     READ vehicleVideoStatus                          NOTIFY vehicleVideoStatusChanged)
    Q_PROPERTY(bool     autoStreamConfigured    READ autoStreamConfigured                       NOTIFY autoStreamConfiguredChanged)
    Q_PROPERTY(bool     decoding                READ decoding                                   NOTIFY decodingChanged)
    Q_PROPERTY(bool     fullScreen              READ fullScreen             WRITE setfullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(bool     hasThermal              READ hasThermal                                 NOTIFY decodingChanged)
    Q_PROPERTY(bool     hasVideo                READ hasVideo                                   NOTIFY hasVideoChanged)
    Q_PROPERTY(bool     isStreamSource          READ isStreamSource                             NOTIFY isStreamSourceChanged)
    Q_PROPERTY(bool     isUvc                   READ isUvc                                      NOTIFY isUvcChanged)
    Q_PROPERTY(bool     recording               READ recording                                  NOTIFY recordingChanged)
    Q_PROPERTY(bool     streaming               READ streaming                                  NOTIFY streamingChanged)
    Q_PROPERTY(double   aspectRatio             READ aspectRatio                                NOTIFY aspectRatioChanged)
    Q_PROPERTY(double   hfov                    READ hfov                                       NOTIFY aspectRatioChanged)
    Q_PROPERTY(double   thermalAspectRatio      READ thermalAspectRatio                         NOTIFY aspectRatioChanged)
    Q_PROPERTY(double   thermalHfov             READ thermalHfov                                NOTIFY aspectRatioChanged)
    Q_PROPERTY(QSize    videoSize               READ videoSize                                  NOTIFY videoSizeChanged)
    Q_PROPERTY(QString  imageFile               READ imageFile                                  NOTIFY imageFileChanged)
    Q_PROPERTY(QString  uvcVideoSourceID        READ uvcVideoSourceID                           NOTIFY uvcVideoSourceIDChanged)

public:
    explicit VideoManager(QObject *parent = nullptr);
    ~VideoManager();

    static VideoManager *instance();
    static void registerQmlTypes();

    Q_INVOKABLE void grabImage(const QString &imageFile = QString());
    Q_INVOKABLE void startRecording(const QString &videoFile = QString());
    Q_INVOKABLE void startVideo();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void stopVideo();
    Q_INVOKABLE void selectVehicleVideo(int sysid);
    Q_INVOKABLE QVariantMap vehicleVideoConfiguration(int sysid) const;
    Q_INVOKABLE QString saveVehicleVideoConfiguration(int sysid, int transport, const QString &endpoint, const QString &name);
    Q_INVOKABLE QString removeVehicleVideoConfiguration(int sysid);

    bool vehicleVideoEnabled() const;
    QVariantList vehicleVideoChoices() const;
    int selectedVideoSysid() const { return _selectedVideoSysid; }
    QString vehicleVideoStatus() const;

    void init(QQuickWindow *rootWindow);
    void cleanup();
    bool autoStreamConfigured() const;
    bool decoding() const { return _decoding; }
    bool fullScreen() const { return _fullScreen; }
    bool hasThermal() const;
    bool hasVideo() const;
    bool isStreamSource() const;
    bool isUvc() const;
    bool recording() const { return _recording; }
    bool streaming() const { return _streaming; }
    double aspectRatio() const;
    double hfov() const;
    double thermalAspectRatio() const;
    double thermalHfov() const;
    QSize videoSize() const { return _videoSize; }
    QString imageFile() const { return _imageFile; }
    QString uvcVideoSourceID() const { return _uvcVideoSourceID; }
    void setfullScreen(bool on);
    static bool gstreamerEnabled();
    static bool qtmultimediaEnabled();
    static bool uvcEnabled();

signals:
    void aspectRatioChanged();
    void autoStreamConfiguredChanged();
    void decodingChanged();
    void fullScreenChanged();
    void hasVideoChanged();
    void imageFileChanged(const QString &filename);
    void isAutoStreamChanged();
    void isStreamSourceChanged();
    void isUvcChanged();
    void recordingChanged();
    void recordingStarted(const QString &filename);
    void streamingChanged();
    void uvcVideoSourceIDChanged();
    void videoSizeChanged();
    void vehicleVideoChoicesChanged();
    void selectedVideoSysidChanged();
    void vehicleVideoStatusChanged();

private slots:
    void _communicationLostChanged(bool communicationLost);
    void _setActiveVehicle(Vehicle *vehicle);
    void _videoSourceChanged();

private:
    enum class ReceiverPhase { Idle, Starting, Running, Stopping, Retry };
    enum class Reception { Waiting, Unavailable, Stale, Decoding };

    struct Stream {
        QString uri;
        uint32_t timeout = 0;
        int sysid = 0;
        bool lowLatency = false;

        bool operator==(const Stream &other) const = default;
    };

    struct ReceiverState {
        QString nativeUri;
        Stream requested;
        Stream session;
        ReceiverPhase phase = ReceiverPhase::Idle;
        unsigned retryTicket = 0;
    };

    void _initVideoReceiver(VideoReceiver *receiver, QQuickWindow *window);
    bool _updateAutoStream(VideoReceiver *receiver);
    bool _updateUVC();
    bool _updateSettings(VideoReceiver *receiver);
    bool _updateNativeUri(VideoReceiver *receiver, const QString &uri);
    void _synchronizeReceivers();
    void _synchronizeReceiver(VideoReceiver *receiver);
    void _retryReceiver(VideoReceiver *receiver);
    Stream _requestedStream(VideoReceiver *receiver) const;
    bool _receiverCanStart(VideoReceiver *receiver) const;
    bool _acceptReceiverFrames(VideoReceiver *receiver) const;
    void _setDecoding(bool active);
    void _setStreaming(bool active);
    void _setReception(Reception reception);
    void _receiverInterrupted(VideoReceiver *receiver);
    void _watchVehicle(Vehicle *vehicle);
    void _vehicleVideoChoicesChanged();
    bool _videoVehicleAvailable(int sysid) const;
    void _disableFullscreenIfUnavailable();
    static void _cleanupOldVideos();

    QList<VideoReceiver*> _videoReceivers;
    QHash<VideoReceiver*, ReceiverState> _receiverStates;
    VehicleVideoSources _vehicleVideoSources;
    int _selectedVideoSysid = 0;
    Reception _reception = Reception::Waiting;

    SubtitleWriter *_subtitleWriter = nullptr;
    VideoSettings *_videoSettings = nullptr;

    bool _initialized = false;
    bool _renderReady = false;
    bool _videoPaused = false;
    bool _updatingSources = false;
    bool _fullScreen = false;
    QAtomicInteger<bool> _decoding = false;
    QAtomicInteger<bool> _recording = false;
    QAtomicInteger<bool> _streaming = false;
    QSize _videoSize;
    QString _imageFile;
    QString _uvcVideoSourceID;
    Vehicle *_activeVehicle = nullptr;
};

/*===========================================================================*/

class FinishVideoInitialization : public QRunnable
{
public:
    FinishVideoInitialization();
    ~FinishVideoInitialization();

    void run() final;
};
