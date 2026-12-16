import QtQuick 2.0
import Sailfish.Silica 1.0

// Three small bars that move while the track plays and stand still when paused.
Item {
    id: indicator
    property bool running
    property color color: Theme.highlightColor
    width: Theme.paddingLarge
    height: Theme.fontSizeSmall

    Row {
        anchors.bottom: parent.bottom
        spacing: Math.max(1, Theme.paddingSmall / 4)
        Repeater {
            model: [0.45, 1.0, 0.7]
            delegate: Item {
                width: (indicator.width - 2 * Math.max(1, Theme.paddingSmall / 4)) / 3
                height: indicator.height
                Rectangle {
                    id: bar
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: indicator.height * modelData
                    color: indicator.color
                    SequentialAnimation {
                        running: indicator.running
                        loops: Animation.Infinite
                        onRunningChanged: if (!running) bar.height = indicator.height * modelData
                        NumberAnimation { target: bar; property: "height"; to: indicator.height * 0.25; duration: 380 + index * 90 }
                        NumberAnimation { target: bar; property: "height"; to: indicator.height; duration: 420 + index * 70 }
                    }
                }
            }
        }
    }
}
