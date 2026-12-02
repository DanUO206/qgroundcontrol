/****************************************************************************
 *
 * (c) 2009-2020 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls
import QGroundControl.Controllers
import QGroundControl.ScreenTools

Item {
    id: _root

    property Item pipView
    property Item pipState: videoPipState

    readonly property var _videoManager: QGroundControl.videoManager
    readonly property bool _vehicleVideo: _videoManager.vehicleVideoEnabled
    readonly property bool _videoInPip: pipState.state === pipState.pipState

    property int    _track_rec_x:       0
    property int    _track_rec_y:       0

    PipState {
        id:         videoPipState
        pipView:    _root.pipView
        isDark:     true

        onWindowAboutToOpen: {
            QGroundControl.videoManager.stopVideo()
            videoStartDelay.start()
        }

        onWindowAboutToClose: {
            QGroundControl.videoManager.stopVideo()
            videoStartDelay.start()
        }

        onStateChanged: {
            if (pipState.state !== pipState.fullState) {
                QGroundControl.videoManager.fullScreen = false
            }
        }
    }

    Timer {
        id:           videoStartDelay
        interval:     2000;
        running:      false
        repeat:       false
        onTriggered:  QGroundControl.videoManager.startVideo()
    }

    //-- Video Streaming
    FlightDisplayViewVideo {
        id:             videoStreaming
        anchors.fill:   parent
        useSmallFont:   _root.pipState.state !== _root.pipState.fullState
        visible:        QGroundControl.videoManager.isStreamSource
    }
    //-- UVC Video (USB Camera or Video Device)
    Loader {
        id:             cameraLoader
        anchors.fill:   parent
        visible:        QGroundControl.videoManager.isUvc
        source:         QGroundControl.videoManager.uvcEnabled ? "qrc:/qml/QGroundControl/FlightDisplay/FlightDisplayViewUVC.qml" : "qrc:/qml/QGroundControl/FlightDisplay//FlightDisplayViewDummy.qml"
    }

    QGCLabel {
        text: qsTr("Double-click to exit full screen")
        font.pointSize: ScreenTools.largeFontPointSize
        visible: QGroundControl.videoManager.fullScreen && flyViewVideoMouseArea.containsMouse
        anchors.centerIn: parent

        onVisibleChanged: {
            if (visible) {
                labelAnimation.start()
            }
        }

        PropertyAnimation on opacity {
            id: labelAnimation
            duration: 10000
            from: 1.0
            to: 0.0
            easing.type: Easing.InExpo
        }
    }

    OnScreenGimbalController {
        id:                      onScreenGimbalController
        anchors.fill:            parent
        screenX:                 flyViewVideoMouseArea.mouseX
        screenY:                 flyViewVideoMouseArea.mouseY
        activeVehicle:           _vehicleVideo ? null : QGroundControl.multiVehicleManager.activeVehicle
        cameraTrackingEnabled:   !!videoStreaming._camera && videoStreaming._camera.trackingEnabled
    }

    MouseArea {
        id:                         flyViewVideoMouseArea
        anchors.fill:               parent
        enabled:                    pipState.state === pipState.fullState
        hoverEnabled:               true

        property double x0:         0
        property double x1:         0
        property double y0:         0
        property double y1:         0
        property double offset_x:   0
        property double offset_y:   0
        property double radius:     20
        property var trackingROI:   null
        property var trackingStatus: trackingStatusComponent.createObject(flyViewVideoMouseArea, {})

        onClicked:       onScreenGimbalController.clickControl()
        onDoubleClicked: QGroundControl.videoManager.fullScreen = !QGroundControl.videoManager.fullScreen

        onPressed:(mouse) => {
            onScreenGimbalController.pressControl()

            _track_rec_x = mouse.x
            _track_rec_y = mouse.y

            //create a new rectangle at the wanted position
            if(videoStreaming._camera) {
                if (videoStreaming._camera.trackingEnabled) {
                    trackingROI = trackingROIComponent.createObject(flyViewVideoMouseArea, {
                        "x": mouse.x,
                        "y": mouse.y
                    });
                }
            }
        }
        onPositionChanged: (mouse) => {
            //on move, update the width of rectangle
            if (trackingROI !== null) {
                if (mouse.x < trackingROI.x) {
                    trackingROI.x = mouse.x
                    trackingROI.width = Math.abs(mouse.x - _track_rec_x)
                } else {
                    trackingROI.width = Math.abs(mouse.x - trackingROI.x)
                }
                if (mouse.y < trackingROI.y) {
                    trackingROI.y = mouse.y
                    trackingROI.height = Math.abs(mouse.y - _track_rec_y)
                } else {
                    trackingROI.height = Math.abs(mouse.y - trackingROI.y)
                }
            }
        }
        onReleased: (mouse) => {
            onScreenGimbalController.releaseControl()
            
            //if there is already a selection, delete it
            if (trackingROI !== null) {
                trackingROI.destroy();
            }

            if(videoStreaming._camera) {
                if (videoStreaming._camera.trackingEnabled) {
                    // order coordinates --> top/left and bottom/right
                    x0 = Math.min(_track_rec_x, mouse.x)
                    x1 = Math.max(_track_rec_x, mouse.x)
                    y0 = Math.min(_track_rec_y, mouse.y)
                    y1 = Math.max(_track_rec_y, mouse.y)

                    //calculate offset between video stream rect and background (black stripes)
                    offset_x = (parent.width - videoStreaming.getWidth()) / 2
                    offset_y = (parent.height - videoStreaming.getHeight()) / 2

                    //convert absolute coords in background to absolute video stream coords
                    x0 = x0 - offset_x
                    x1 = x1 - offset_x
                    y0 = y0 - offset_y
                    y1 = y1 - offset_y

                    //convert absolute to relative coordinates and limit range to 0...1
                    x0 = Math.max(Math.min(x0 / videoStreaming.getWidth(), 1.0), 0.0)
                    x1 = Math.max(Math.min(x1 / videoStreaming.getWidth(), 1.0), 0.0)
                    y0 = Math.max(Math.min(y0 / videoStreaming.getHeight(), 1.0), 0.0)
                    y1 = Math.max(Math.min(y1 / videoStreaming.getHeight(), 1.0), 0.0)

                    //use point message if rectangle is very small
                    if (Math.abs(_track_rec_x - mouse.x) < 10 && Math.abs(_track_rec_y - mouse.y) < 10) {
                        var pt  = Qt.point(x0, y0)
                        videoStreaming._camera.startTracking(pt, radius / videoStreaming.getWidth())
                    } else {
                        var rec = Qt.rect(x0, y0, x1 - x0, y1 - y0)
                        videoStreaming._camera.startTracking(rec)
                    }
                    _track_rec_x = 0
                    _track_rec_y = 0
                }
            }
        }

        Component {
            id: trackingROIComponent

            Rectangle {
                color:              Qt.rgba(0.1,0.85,0.1,0.25)
                border.color:       "green"
                border.width:       1
            }
        }

        Component {
            id: trackingStatusComponent

            Rectangle {
                color:              "transparent"
                border.color:       "red"
                border.width:       5
                radius:             5
            }
        }

        Timer {
            id: trackingStatusTimer
            interval:               50
            repeat:                 true
            running:                true
            onTriggered: {
                if (videoStreaming._camera) {
                    if (videoStreaming._camera.trackingEnabled && videoStreaming._camera.trackingImageStatus) {
                        var margin_hor = (parent.parent.width - videoStreaming.getWidth()) / 2
                        var margin_ver = (parent.parent.height - videoStreaming.getHeight()) / 2
                        var left = margin_hor + videoStreaming.getWidth() * videoStreaming._camera.trackingImageRect.left
                        var top = margin_ver + videoStreaming.getHeight() * videoStreaming._camera.trackingImageRect.top
                        var right = margin_hor + videoStreaming.getWidth() * videoStreaming._camera.trackingImageRect.right
                        var bottom = margin_ver + !isNaN(videoStreaming._camera.trackingImageRect.bottom) ? videoStreaming.getHeight() * videoStreaming._camera.trackingImageRect.bottom : top + (right - left)
                        var width = right - left
                        var height = bottom - top

                        flyViewVideoMouseArea.trackingStatus.x = left
                        flyViewVideoMouseArea.trackingStatus.y = top
                        flyViewVideoMouseArea.trackingStatus.width = width
                        flyViewVideoMouseArea.trackingStatus.height = height
                    } else {
                        flyViewVideoMouseArea.trackingStatus.x = 0
                        flyViewVideoMouseArea.trackingStatus.y = 0
                        flyViewVideoMouseArea.trackingStatus.width = 0
                        flyViewVideoMouseArea.trackingStatus.height = 0
                    }
                }
            }
        }
    }

    ProximityRadarVideoView{
        visible:        !_vehicleVideo
        anchors.fill:   parent
        vehicle:        QGroundControl.multiVehicleManager.activeVehicle
    }

    ObstacleDistanceOverlayVideo {
        id: obstacleDistance
        visible: !_vehicleVideo
        showText: pipState.state === pipState.fullState
    }

    ColumnLayout {
        anchors.top: parent.top
        anchors.topMargin: ScreenTools.defaultFontPixelHeight / 2
        anchors.horizontalCenter: parent.horizontalCenter
        visible: _vehicleVideo
        z: 1

        RowLayout {
            visible: !_videoInPip
            Layout.alignment: Qt.AlignHCenter

            QGCComboBox {
                objectName: "vehicleVideoSelector"
                model: _videoManager.vehicleVideoChoices
                textRole: "text"
                valueRole: "sysid"
                currentIndex: model.findIndex(option => option.sysid === _videoManager.selectedVideoSysid)
                onActivated: function(index) {
                    _videoManager.selectVehicleVideo(valueAt(index))
                }
            }

            QGCButton {
                objectName: "vehicleVideoConfigure"
                text: qsTr("Configure video")
                visible: pipState.state === pipState.fullState
                onClicked: videoConfigDialog.createObject(mainWindow, {
                    initialSysid: _videoManager.selectedVideoSysid
                }).open()
            }
        }

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            color: Qt.rgba(0, 0, 0, 0.75)
            radius: ScreenTools.defaultFontPixelWidth / 2
            implicitWidth: videoStatus.implicitWidth + ScreenTools.defaultFontPixelWidth * 2
            implicitHeight: videoStatus.implicitHeight + ScreenTools.defaultFontPixelHeight / 2

            QGCLabel {
                id: videoStatus
                objectName: "vehicleVideoStatus"
                anchors.centerIn: parent
                color: "white"
                font.pointSize: ScreenTools.smallFontPointSize
                text: _videoManager.vehicleVideoStatus
            }
        }
    }

    Component {
        id: videoConfigDialog

        QGCPopupDialog {
            id: editor
            title: qsTr("Vehicle video source")
            buttons: Dialog.Save | Dialog.Cancel
            required property int initialSysid
            property bool hasMapping: false
            property string errorText: ""

            function loadMapping() {
                const config = _videoManager.vehicleVideoConfiguration(Number(sysidField.text))
                hasMapping = config.transport !== undefined
                transportPicker.currentIndex = hasMapping ? config.transport : 0
                endpointField.text = hasMapping ? config.endpoint : ""
                nameField.text = hasMapping ? config.name : ""
                errorText = ""
            }

            onOpened: loadMapping()
            onAccepted: {
                errorText = _videoManager.saveVehicleVideoConfiguration(Number(sysidField.text),
                                    transportPicker.currentIndex, endpointField.text, nameField.text)
                preventClose = errorText !== ""
            }

            GridLayout {
                columns: 2
                columnSpacing: ScreenTools.defaultFontPixelWidth * 2

                QGCLabel { text: qsTr("SYSID") }
                QGCTextField {
                    id: sysidField
                    objectName: "vehicleVideoConfigSysid"
                    text: editor.initialSysid ? String(editor.initialSysid) : ""
                    numericValuesOnly: true
                    validator: IntValidator { bottom: 1; top: 255 }
                    onTextEdited: editor.loadMapping()
                }

                QGCLabel { text: qsTr("Name (optional)") }
                QGCTextField {
                    id: nameField
                    objectName: "vehicleVideoConfigName"
                    Layout.fillWidth: true
                    maximumLength: 32
                }

                QGCLabel { text: qsTr("Transport") }
                QGCComboBox {
                    id: transportPicker
                    objectName: "vehicleVideoConfigTransport"
                    Layout.fillWidth: true
                    model: [qsTr("RTP/UDP H.264"), qsTr("RTSP H.264")]
                }

                QGCLabel { text: qsTr("Endpoint") }
                QGCTextField {
                    id: endpointField
                    objectName: "vehicleVideoConfigEndpoint"
                    Layout.preferredWidth: ScreenTools.defaultFontPixelWidth * 36
                    echoMode: transportPicker.currentIndex === 1 ? TextInput.PasswordEchoOnEdit : TextInput.Normal
                    placeholderText: transportPicker.currentIndex === 1 ? "rtsp://host:8554/video" : "0.0.0.0:5600"
                }

                QGCLabel {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    text: editor.errorText
                }

                QGCButton {
                    objectName: "vehicleVideoConfigRemove"
                    Layout.columnSpan: 2
                    text: qsTr("Remove source")
                    enabled: editor.hasMapping && sysidField.acceptableInput
                    onClicked: {
                        editor.errorText = _videoManager.removeVehicleVideoConfiguration(Number(sysidField.text))
                        if (editor.errorText === "") {
                            editor.loadMapping()
                        }
                    }
                }
            }
        }
    }
}
