import QtQuick 2.0
import Sailfish.Silica 1.0

// A selection belongs to one snapshot of a visible list. Expand only when opening the picker.
Column {
    id: selection
    property var rows: []
    property var itemsForRow
    property bool active: false
    property var selectedRows: ({})
    readonly property int count: Object.keys(selectedRows).length
    readonly property string startText: qsTr("Select multiple")
    signal addRequested(var items)

    width: parent ? parent.width : 0
    height: active ? implicitHeight : 0
    visible: active
    spacing: Theme.paddingSmall
    onRowsChanged: reset()

    function reset() {
        active = false
        selectedRows = ({})
    }

    function contains(index) { return active && selectedRows[index] === true }

    function toggle(index) {
        if (!active || index < 0 || index >= rows.length) return
        var next = ({})
        var keys = Object.keys(selectedRows)
        for (var i = 0; i < keys.length; ++i)
            if (+keys[i] !== index) next[keys[i]] = true
        if (!contains(index)) next[index] = true
        selectedRows = next
    }

    function selectedItems() {
        var seen = ({})
        var result = []
        for (var i = 0; i < rows.length; ++i) {
            if (!contains(i)) continue
            var items = itemsForRow(rows[i])
            for (var j = 0; j < items.length; ++j) {
                var item = items[j]
                var key = JSON.stringify([item.source, item.path])
                if (!seen[key]) {
                    result.push(item)
                    seen[key] = true
                }
            }
        }
        return result
    }

    function addSelection() {
        var items = selectedItems()
        if (items.length) {
            reset()
            addRequested(items)
        }
    }

    Label {
        anchors.horizontalCenter: parent.horizontalCenter
        text: qsTr("Selected: %1").arg(selection.count)
        color: Theme.highlightColor
    }
    Row {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * x
        spacing: Theme.paddingSmall
        Button {
            width: parent.width * 0.65 - parent.spacing / 2
            text: qsTranslate("MediaMenu", "Add to playlist…")
            enabled: selection.count > 0
            onClicked: selection.addSelection()
        }
        Button {
            width: parent.width * 0.35 - parent.spacing / 2
            text: qsTranslate("TranscodeFallbackDialog", "Cancel")
            onClicked: selection.reset()
        }
    }
    Item { width: 1; height: Theme.paddingSmall }
}
