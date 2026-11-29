import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import QGroundControl
import QGroundControl.FactControls
import QGroundControl.Controls

RowLayout {
    id:         control
    spacing:    0

    property bool   showIndicator:        _multipleVehicles
    property var    _activeVehicle:       QGroundControl.multiVehicleManager.activeVehicle
    property bool   _multipleVehicles:    QGroundControl.multiVehicleManager.vehicles.count > 1
    property var    _vehicleModel:        [ ]

    Connections {
        target:         QGroundControl.multiVehicleManager.vehicles
        function onCountChanged(count) { _updateVehicleModel() }
    }

    Component.onCompleted:      _updateVehicleModel()
    on_ActiveVehicleChanged:    _updateVehicleModel()

    RowLayout {
        Layout.fillWidth: true

        QGCColoredImage {
            width:      ScreenTools.defaultFontPixelWidth * 4
            height:     ScreenTools.defaultFontPixelHeight * 1.33
            fillMode:   Image.PreserveAspectFit
            mipmap:     true
            color:      qgcPal.textPrimary
            source:     "/InstrumentValueIcons/airplane.svg"
        }

        QGCLabel {
            text:               _activeVehicle ? vehicleRoleName(_activeVehicle) : qsTr("N/A")
            font.pointSize:     ScreenTools.mediumFontPointSize
            Layout.alignment:   Qt.AlignCenter

            MouseArea {
                anchors.fill:   parent
                onClicked:      mainWindow.showIndicatorDrawer(vehicleSelectorDrawer, control)
            }
        }
    }

    Component {
        id: vehicleSelectorDrawer

        ToolIndicatorPage {
            showExpand: true

            contentComponent: Component {
                ColumnLayout {
                    spacing: ScreenTools.defaultFontPixelWidth / 2

                    Repeater {
                        model: _vehicleModel

                        QGCButton {
                            text:               modelData.label
                            Layout.fillWidth:   true

                            onClicked: {
                                var vehicle = QGroundControl.multiVehicleManager.getVehicleById(modelData.id)
                                QGroundControl.multiVehicleManager.activeVehicle = vehicle
                                mainWindow.closeIndicatorDrawer()
                            }
                        }
                    }
                }
            }

            expandedComponent: Component {
                QGCGroupBox {
                    Layout.fillWidth: true

                    FactCheckBoxSlider {
                        Layout.fillWidth:   true
                        text:               qsTr("Enable Multi-Vehicle Panel")
                        fact:               _enableMultiVehiclePanel
                        visible:            _enableMultiVehiclePanel.visible

                        property Fact _enableMultiVehiclePanel: QGroundControl.settingsManager.appSettings.enableMultiVehiclePanel
                    }
                }
            }
        }
    }

    function _updateVehicleModel() {
        var newModel = [ ]
        if (_multipleVehicles) {
            for (var i = 0; i < QGroundControl.multiVehicleManager.vehicles.count; i++) {
                var vehicle = QGroundControl.multiVehicleManager.vehicles.get(i)
                newModel.push({ id: vehicle.id, label: vehicleRoleName(vehicle) })
            }
        }
        _vehicleModel = newModel
    }

    function vehicleRoleName(vehicle) {
        if (!vehicle) {
            return qsTr("N/A")
        }
        if (vehicle.id === 1) {
            return qsTr("UAV")
        }
        if (vehicle.id === 2) {
            return qsTr("UGV")
        }
        return qsTr("Unknown SYSID %1").arg(vehicle.id)
    }
}
