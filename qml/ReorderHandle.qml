import QtQuick 2.0
import Sailfish.Silica 1.0

MouseArea {
    id: handle
    property ListView list
    property int rowIndex: -1
    property real pointerY
    signal targetChanged(int to)
    signal dropped(int from, int to)
    property int destination: -1
    width: Theme.itemSizeSmall
    height: parent.height
    anchors.right: parent.right
    preventStealing: true
    visible: list.count > 1
    enabled: visible

    function updateTarget() {
        var y = Math.max(0, Math.min(pointerY, list.height - 1)) + list.contentY
        var row = list.indexAt(width, y)
        if (row < 0 && y <= 0) row = 0
        if (row < 0 && y >= list.originY + list.contentHeight) row = list.count - 1
        if (row >= 0 && destination !== row) {
            destination = row
            targetChanged(row)
        }
    }

    onPressed: {
        list.cancelFlick()
        pointerY = mapToItem(list, mouse.x, mouse.y).y
        destination = rowIndex
        targetChanged(destination)
    }
    onPositionChanged: {
        pointerY = mapToItem(list, mouse.x, mouse.y).y
        updateTarget()
    }
    onReleased: {
        var to = destination
        targetChanged(-1)
        if (to >= 0 && to !== rowIndex) dropped(rowIndex, to)
    }
    onCanceled: targetChanged(-1)

    Timer {
        interval: 16
        repeat: true
        running: handle.pressed
        onTriggered: {
            var margin = Theme.itemSizeSmall
            var delta = handle.pointerY < margin ? -Theme.paddingSmall
                      : handle.pointerY > handle.list.height - margin ? Theme.paddingSmall : 0
            if (delta !== 0) {
                var top = handle.list.originY
                var bottom = Math.max(top, top + handle.list.contentHeight - handle.list.height)
                handle.list.contentY = Math.max(top, Math.min(bottom, handle.list.contentY + delta))
                handle.updateTarget()
            }
        }
    }
    Image {
        anchors.centerIn: parent
        source: "image://theme/icon-m-menu"
        opacity: handle.pressed ? 1 : Theme.opacityHigh
    }
}
