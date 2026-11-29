import QtLocation
import QtPositioning
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import DuoGCS 1.0
import QGroundControl
import QGroundControl.Controls
import QGroundControl.FlyView
import QGroundControl.VideoManager

Item {
    id: root

    property var occluders
    property var mapControl
    property var customOccluders: [
        Qt.rect(dualVideoPanel.x, dualVideoPanel.y, dualVideoPanel.width, dualVideoPanel.height + videoDivider.height),
        rtlBanner.visible ? Qt.rect(rtlBanner.x, rtlBanner.y, rtlBanner.width, rtlBanner.height) : Qt.rect(0, 0, 0, 0)
    ]

    property var _uav: QGroundControl.multiVehicleManager.uavVehicle
    property var _ugv: QGroundControl.multiVehicleManager.ugvVehicle
    property var _activeVehicle: QGroundControl.multiVehicleManager.activeVehicle
    property var _joystickManager: QGroundControl.joystickManager
    property string _editingId: ""
    property real _pendingLatitude: 0
    property real _pendingLongitude: 0
    property var _pendingFixVehicle: null
    property string _pendingFixRole: ""
    property int _pendingFixSystemId: 0
    property real _videoFraction: 0.42
    readonly property real _dividerHeight: ScreenTools.defaultFontPixelHeight * 1.25
    readonly property real _minVideoHeight: ScreenTools.defaultFontPixelHeight * 16
    readonly property real _minMapHeight: ScreenTools.defaultFontPixelHeight * 12
    readonly property real _preferredVideoHeight: Math.max(_minVideoHeight, root.width * 0.5 * 0.75)

    function _restoreVideoSplit() {
        const savedValue = QGroundControl.loadGlobalSetting("DuoGCSVideoMapSplit", "")
        const savedFraction = savedValue === "" && root.height > 0
                              ? _preferredVideoHeight / root.height : Number(savedValue)
        if (isFinite(savedFraction)) {
            _videoFraction = Math.max(0.24, Math.min(0.68, savedFraction))
        }
    }

    function _setVideoPanelHeight(videoHeight, persist) {
        const availableHeight = Math.max(_minVideoHeight, root.height - _dividerHeight - _minMapHeight)
        const clampedHeight = Math.max(_minVideoHeight, Math.min(availableHeight, videoHeight))
        if (root.height > 0) {
            _videoFraction = clampedHeight / root.height
            if (persist) {
                QGroundControl.saveGlobalSetting("DuoGCSVideoMapSplit", String(_videoFraction))
            }
        }
    }

    Component.onCompleted: _restoreVideoSplit()

    function _coordinateAt(x, y) {
        if (!root.mapControl) {
            return QtPositioning.coordinate()
        }
        const mapPoint = root.mapControl.mapFromItem(root, x, y)
        return root.mapControl.toCoordinate(mapPoint, false)
    }

    function _vehicleRole(vehicle) {
        if (!vehicle) {
            return qsTr("vehicle")
        }
        if (vehicle.id === 1) {
            return qsTr("UAV")
        }
        if (vehicle.id === 2) {
            return qsTr("UGV")
        }
        return qsTr("Unknown SYSID %1").arg(vehicle.id)
    }

    function _inspectAndAssign(vehicleId) {
        // These two buttons are deliberate operator requests to change both
        // inspection and joystick targets. JoystickManager performs the
        // stop/rebind/restart atomically and preserves a disabled state.
        if (root._joystickManager) {
            root._joystickManager.assignedVehicleId = vehicleId
        }
        QGroundControl.multiVehicleManager.selectTeamVehicle(vehicleId)
    }

    function _joystickStatusText() {
        if (!root._joystickManager) {
            return qsTr("Joystick unavailable")
        }
        const assigned = root._joystickManager.assignedVehicle
        const assignedName = assigned
                ? root._vehicleRole(assigned)
                : qsTr("Unavailable SYSID %1").arg(root._joystickManager.assignedVehicleId)
        const outputState = root._joystickManager.outputEnabled
                ? qsTr("ENABLED")
                : (assigned ? qsTr("DISABLED") : qsTr("UNAVAILABLE"))
        return qsTr("Inspecting: %1 · Joystick target: %2 · Output: %3")
                .arg(root._vehicleRole(root._activeVehicle)).arg(assignedName).arg(outputState)
    }

    Rectangle {
        id: dualVideoPanel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Math.max(root._minVideoHeight,
                         Math.min(parent.height - root._dividerHeight - root._minMapHeight,
                                  parent.height * root._videoFraction))
        color: qgcPal.window
        opacity: 0.98
        z: QGroundControl.zOrderWidgets + 2

        RowLayout {
            anchors.fill: parent
            anchors.margins: ScreenTools.defaultFontPixelWidth * 0.35
            spacing: ScreenTools.defaultFontPixelWidth * 0.35

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#101419"
                border.color: qgcPal.mapButtonHighlight
                border.width: 1

                VideoStreamOutput {
                    anchors.fill: parent
                    stream: QGroundControl.videoManager.uavStream
                }

                QGCLabel {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
                    text: qsTr("UAV VIDEO")
                    color: "white"
                    font.bold: true
                }

                QGCLabel {
                    anchors.centerIn: parent
                    text: {
                        const stream = QGroundControl.videoManager.uavStream
                        if (!stream || stream.uri === "") return qsTr("RTSP NOT CONFIGURED")
                        if (stream.decoding) return ""
                        return stream.reconnecting ? qsTr("VIDEO LOST - RECONNECTING") : qsTr("VIDEO UNAVAILABLE")
                    }
                    color: "white"
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#101419"
                border.color: qgcPal.mapButtonHighlight
                border.width: 1

                VideoStreamOutput {
                    anchors.fill: parent
                    stream: QGroundControl.videoManager.ugvStream
                }

                QGCLabel {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
                    text: qsTr("UGV VIDEO")
                    color: "white"
                    font.bold: true
                }

                QGCLabel {
                    anchors.centerIn: parent
                    text: {
                        const stream = QGroundControl.videoManager.ugvStream
                        if (!stream || stream.uri === "") return qsTr("RTSP NOT CONFIGURED")
                        if (stream.decoding) return ""
                        return stream.reconnecting ? qsTr("VIDEO LOST - RECONNECTING") : qsTr("VIDEO UNAVAILABLE")
                    }
                    color: "white"
                }
            }
        }

        RowLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
            spacing: ScreenTools.defaultFontPixelWidth

            QGCLabel {
                Layout.fillWidth: true
                text: {
                    const battery = root._uav && root._uav.batteries && root._uav.batteries.count > 0
                                  ? root._uav.batteries.get(0) : null
                    const batteryText = battery && !isNaN(battery.percentRemaining.rawValue)
                                      ? battery.percentRemaining.valueString : qsTr("unavailable")
                    const linkText = root._uav && !root._uav.vehicleLinkManager.communicationLost
                                   ? qsTr("TELEMETRY ONLINE") : qsTr("TELEMETRY LOST")
                    return qsTr("UAV · %1 · %2").arg(batteryText).arg(linkText)
                }
                color: "white"
                font.pointSize: ScreenTools.smallFontPointSize
            }

            QGCLabel {
                Layout.fillWidth: true
                text: {
                    const battery = root._ugv && root._ugv.batteries && root._ugv.batteries.count > 0
                                  ? root._ugv.batteries.get(0) : null
                    const batteryText = battery && !isNaN(battery.percentRemaining.rawValue)
                                      ? battery.percentRemaining.valueString : qsTr("unavailable")
                    const linkText = root._ugv && !root._ugv.vehicleLinkManager.communicationLost
                                   ? qsTr("TELEMETRY ONLINE") : qsTr("TELEMETRY LOST")
                    return qsTr("UGV · %1 · %2").arg(batteryText).arg(linkText)
                }
                color: "white"
                font.pointSize: ScreenTools.smallFontPointSize
            }
        }
    }

    Rectangle {
        id: videoDivider
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: dualVideoPanel.bottom
        height: root._dividerHeight
        color: qgcPal.window
        z: QGroundControl.zOrderTopMost

        QGCLabel {
            anchors.centerIn: parent
            text: qsTr("DRAG TO RESIZE VIDEO / MAP")
            color: qgcPal.textSecondary
            font.pointSize: ScreenTools.smallFontPointSize
        }

        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeVerCursor
            property real pressY: 0
            property real initialVideoHeight: 0

            onPressed: {
                pressY = mouse.y
                initialVideoHeight = dualVideoPanel.height
            }
            onPositionChanged: {
                if (pressed) {
                    root._setVideoPanelHeight(initialVideoHeight + mouse.y - pressY, false)
                }
            }
            onReleased: root._setVideoPanelHeight(dualVideoPanel.height, true)
        }
    }

    Rectangle {
        id: rtlBanner
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: inspectionRow.bottom
        anchors.topMargin: ScreenTools.defaultFontPixelHeight * 0.35
        height: ScreenTools.defaultFontPixelHeight * 2.4
        color: "#b42318"
        visible: RtlAlertMonitor.active
        z: QGroundControl.zOrderTopMost

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: ScreenTools.defaultFontPixelWidth
            anchors.rightMargin: ScreenTools.defaultFontPixelWidth

            QGCLabel {
                Layout.fillWidth: true
                text: RtlAlertMonitor.message
                      + (RtlAlertMonitor.telemetryStale ? qsTr(" — UAV TELEMETRY STALE") : "")
                color: "white"
                font.bold: true
                elide: Text.ElideRight
            }

            QGCButton {
                text: qsTr("Acknowledge")
                onClicked: RtlAlertMonitor.acknowledge()
            }
        }
    }

    Row {
        id: inspectionRow
        anchors.left: parent.left
        anchors.top: videoDivider.bottom
        anchors.topMargin: ScreenTools.defaultFontPixelHeight * 0.5
        anchors.leftMargin: ScreenTools.defaultFontPixelWidth * 0.5
        spacing: ScreenTools.defaultFontPixelWidth * 0.5
        z: QGroundControl.zOrderTopMost

        QGCButton {
            text: qsTr("Inspect UAV")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Inspect UAV and make UAV the joystick target")
            onClicked: root._inspectAndAssign(1)
        }
        QGCButton {
            text: qsTr("Inspect UGV")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Inspect UGV and make UGV the joystick target")
            onClicked: root._inspectAndAssign(2)
        }
        QGCButton {
            text: qsTr("Parameters")
            onClicked: mainWindow.showVehicleConfigParametersPage()
        }
        Rectangle {
            height: parent.height
            width: joystickText.implicitWidth + ScreenTools.defaultFontPixelWidth
            color: _joystickManager && _joystickManager.outputEnabled ? "#197a43" : qgcPal.windowCard
            radius: height / 4
            QGCLabel {
                id: joystickText
                anchors.centerIn: parent
                text: root._joystickStatusText()
                color: _joystickManager && _joystickManager.outputEnabled ? "white" : qgcPal.textPrimary
                font.pointSize: ScreenTools.smallFontPointSize
            }
        }
    }

    // This panel deliberately owns a separate native guided controller. It
    // always targets the UAV (SYSID 1), regardless of which vehicle is being
    // inspected in the rest of the application.
    Rectangle {
        id: uavCommandPanel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: rtlBanner.visible ? rtlBanner.bottom : inspectionRow.bottom
        anchors.topMargin: ScreenTools.defaultFontPixelHeight * 0.35
        height: commandColumn.implicitHeight + ScreenTools.defaultFontPixelHeight
        color: qgcPal.window
        opacity: 0.96
        visible: !!root._uav
        z: QGroundControl.zOrderTopMost

        ColumnLayout {
            id: commandColumn
            anchors.fill: parent
            anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
            spacing: ScreenTools.defaultFontPixelHeight * 0.25

            QGCLabel {
                text: qsTr("UAV COMMANDS · SYSID 1")
                font.bold: true
                color: qgcPal.textPrimary
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: ScreenTools.defaultFontPixelWidth * 0.35

                QGCButton {
                    text: qsTr("Arm")
                    visible: uavGuidedController.showArm
                    enabled: uavGuidedController.armReady
                    onClicked: uavGuidedController.confirmAction(uavGuidedController.actionArm)
                }
                QGCButton {
                    text: qsTr("Takeoff")
                    visible: uavGuidedController.showTakeoff
                    enabled: uavGuidedController.takeoffReady
                    onClicked: uavGuidedController.confirmAction(uavGuidedController.actionTakeoff)
                }
                QGCButton {
                    text: qsTr("Land")
                    visible: uavGuidedController.showLand
                    onClicked: uavGuidedController.confirmAction(uavGuidedController.actionLand)
                }
                QGCButton {
                    text: qsTr("RTL")
                    visible: uavGuidedController.showRTL
                    onClicked: uavGuidedController.confirmAction(uavGuidedController.actionRTL)
                }
                QGCButton {
                    text: qsTr("Pause")
                    visible: uavGuidedController.showPause
                    onClicked: uavGuidedController.confirmAction(uavGuidedController.actionPause)
                }
                FlightModeMenu {
                    Layout.alignment: Qt.AlignVCenter
                    currentVehicle: root._uav
                    color: qgcPal.textPrimary
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: ScreenTools.defaultFontPixelWidth * 0.35

                QGCButton {
                    Layout.fillWidth: true
                    text: qsTr("Follow UGV")
                    onClicked: DuoOperationalActions.requestFollowUgv()
                }
                QGCButton {
                    Layout.fillWidth: true
                    text: qsTr("Locate UGV")
                    onClicked: DuoOperationalActions.requestLocateUgv()
                }
            }

            QGCLabel {
                Layout.fillWidth: true
                visible: DuoOperationalActions.status !== ""
                text: DuoOperationalActions.status
                color: qgcPal.warningText
                wrapMode: Text.WordWrap
                font.pointSize: ScreenTools.smallFontPointSize
            }

            QGCLabel {
                Layout.fillWidth: true
                text: PositionCorrectionController.status !== ""
                      ? PositionCorrectionController.status
                      : qsTr("Fix Position: %1").arg(PositionCorrectionController.unavailableReason(root._activeVehicle))
                color: PositionCorrectionController.available(root._activeVehicle) ? qgcPal.textSecondary : qgcPal.warningText
                wrapMode: Text.WordWrap
                font.pointSize: ScreenTools.smallFontPointSize
            }

            GuidedActionConfirm {
                id: uavGuidedConfirm
                Layout.fillWidth: true
                height: ScreenTools.defaultFontPixelHeight * 2.5
                guidedController: uavGuidedController
                guidedValueSlider: uavGuidedValueSlider
                messageDisplay: uavGuidedMessageDisplay
            }

            Rectangle {
                id: uavGuidedMessageDisplay
                Layout.fillWidth: true
                height: uavGuidedConfirm.visible ? messageLabel.implicitHeight + ScreenTools.defaultFontPixelHeight : 0
                visible: uavGuidedConfirm.visible
                color: qgcPal.window

                QGCLabel {
                    id: messageLabel
                    anchors.fill: parent
                    anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
                    text: uavGuidedConfirm.message
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    GuidedActionsController {
        id: uavGuidedController
        targetVehicle: root._uav
        missionController: globals.planMasterControllerFlyView.missionController
        guidedValueSlider: uavGuidedValueSlider
    }

    GuidedValueSlider {
        id: uavGuidedValueSlider
        anchors.fill: parent
        visible: false
        z: QGroundControl.zOrderTopMost + 1
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        propagateComposedEvents: true
        z: QGroundControl.zOrderWidgets + 1
        onClicked: (mouse) => {
            const coordinate = root._coordinateAt(mouse.x, mouse.y)
            if (coordinate.isValid) {
                root._pendingLatitude = coordinate.latitude
                root._pendingLongitude = coordinate.longitude
                root._editingId = ""
                obstacleLabel.text = ""
                obstacleMenu.popup(mouse.x, mouse.y)
            }
        }
    }

    Menu {
        id: obstacleMenu
        onAboutToShow: fixPositionMenuItem.enabled = PositionCorrectionController.available(root._activeVehicle)
        MenuItem {
            text: qsTr("Add Obstacle")
            onTriggered: obstacleEditor.open()
        }
        MenuSeparator { }
        MenuItem {
            id: fixPositionMenuItem
            text: root._activeVehicle
                  ? qsTr("Fix %1 Position").arg(root._vehicleRole(root._activeVehicle))
                  : qsTr("Fix Position (unavailable)")
            enabled: PositionCorrectionController.available(root._activeVehicle)
            onTriggered: {
                // Capture the confirmed target before opening the dialog. A
                // later inspection selection must not retarget this action.
                root._pendingFixVehicle = root._activeVehicle
                root._pendingFixRole = root._vehicleRole(root._activeVehicle)
                root._pendingFixSystemId = root._activeVehicle ? root._activeVehicle.id : 0
                fixPositionConfirmation.open()
            }
        }
    }

    Dialog {
        id: fixPositionConfirmation
        title: qsTr("Fix UAV Position")
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel

        ColumnLayout {
            anchors.fill: parent
            QGCLabel {
                Layout.fillWidth: true
                text: qsTr("Send the clicked map coordinate to the verified ArduPilot EKF3 estimator for %1 (SYSID %2)? This does not move the vehicle.")
                      .arg(root._pendingFixRole).arg(root._pendingFixSystemId)
                wrapMode: Text.WordWrap
            }
            QGCLabel {
                Layout.fillWidth: true
                text: qsTr("Latitude %1 · Longitude %2").arg(root._pendingLatitude.toFixed(7)).arg(root._pendingLongitude.toFixed(7))
                color: qgcPal.textSecondary
            }
        }

        onAccepted: PositionCorrectionController.fixPosition(root._pendingFixVehicle, root._pendingLatitude, root._pendingLongitude)
    }

    Dialog {
        id: obstacleEditor
        title: root._editingId === "" ? qsTr("Add Obstacle") : qsTr("Edit Obstacle")
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel

        ColumnLayout {
            anchors.fill: parent
            QGCLabel { text: qsTr("Local GCS annotation only") }
            QGCLabel {
                Layout.fillWidth: true
                text: qsTr("Saved locally: %1").arg(ObstacleModel.storagePath)
                color: qgcPal.textSecondary
                elide: Text.ElideMiddle
            }
            QGCTextField {
                id: obstacleLabel
                Layout.fillWidth: true
                placeholderText: qsTr("Optional label")
            }
            QGCLabel {
                Layout.fillWidth: true
                visible: ObstacleModel.lastError !== ""
                text: ObstacleModel.lastError
                color: qgcPal.warningText
                wrapMode: Text.WordWrap
            }
            QGCButton {
                visible: root._editingId !== ""
                text: qsTr("Delete obstacle")
                onClicked: {
                    if (ObstacleModel.removeObstacle(root._editingId)) {
                        obstacleEditor.close()
                    }
                }
            }
        }

        onAccepted: {
            if (root._editingId === "") {
                ObstacleModel.addObstacle(root._pendingLatitude, root._pendingLongitude, obstacleLabel.text)
            } else {
                ObstacleModel.updateObstacle(root._editingId, root._pendingLatitude, root._pendingLongitude, obstacleLabel.text)
            }
        }
    }

    Rectangle {
        id: obstacleErrorBanner
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: obstacleErrorLabel.implicitHeight + ScreenTools.defaultFontPixelHeight
        color: "#7f1d1d"
        visible: ObstacleModel.lastError !== ""
        z: QGroundControl.zOrderTopMost

        QGCLabel {
            id: obstacleErrorLabel
            anchors.fill: parent
            anchors.margins: ScreenTools.defaultFontPixelWidth * 0.5
            text: ObstacleModel.lastError
            color: "white"
            wrapMode: Text.WordWrap
        }
    }

    Repeater {
        parent: root.mapControl
        model: ObstacleModel
        delegate: MapQuickItem {
            coordinate: QtPositioning.coordinate(latitude, longitude)
            z: QGroundControl.zOrderMapItems + 1
            anchorPoint.x: marker.width / 2
            anchorPoint.y: markerIcon.height / 2

            sourceItem: Column {
                id: marker
                spacing: ScreenTools.defaultFontPixelHeight * 0.15

                Rectangle {
                    id: markerIcon
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: ScreenTools.defaultFontPixelHeight * 1.4
                    height: width
                    radius: width / 2
                    color: "#f59e0b"
                    border.color: "#111827"
                    border.width: 1
                    QGCLabel {
                        anchors.centerIn: parent
                        text: "!"
                        color: "#111827"
                        font.bold: true
                    }
                }

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: obstacleText.implicitWidth + ScreenTools.defaultFontPixelWidth
                    height: obstacleText.implicitHeight + ScreenTools.defaultFontPixelHeight * 0.35
                    color: "#111827"
                    opacity: 0.88

                    QGCLabel {
                        id: obstacleText
                        anchors.centerIn: parent
                        text: label !== "" ? label : qsTr("Obstacle")
                        color: "white"
                        font.pointSize: ScreenTools.smallFontPointSize
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        root._pendingLatitude = latitude
                        root._pendingLongitude = longitude
                        root._editingId = obstacleId
                        obstacleLabel.text = label
                        obstacleEditor.open()
                    }
                }
            }
        }
    }
}
