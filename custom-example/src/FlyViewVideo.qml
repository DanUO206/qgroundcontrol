import QtQuick

import QGroundControl
import QGroundControl.Controls

// The stock single-stream PiP is intentionally empty in this custom build. The fixed-role dual panel is rendered by
// FlyViewCustomLayer so both receivers remain visible at once and the map is never replaced by a single active feed.
Item {
    id: root

    property Item pipView
    property real topInset: 0
    property real rightInset: 0
    property Item pipState: hiddenPipState

    visible: false

    PipState {
        id: hiddenPipState
        pipView: root.pipView
        isDark: true
    }
}
