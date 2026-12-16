import QtQuick 2.0
import Sailfish.Silica 1.0

SilicaListView {
    id: list
    readonly property var window: __silica_applicationwindow_instance
    property bool requested: true
    property bool tapEnabled: false
    signal tapped
    property var result: ({ found: false })
    property bool loading: false
    readonly property int activeLine: result.synced ? lineAt(window.position) : -1
    property Component heading

    function lineAt(ms) {
        var lines = result.lines || []
        var found = -1
        for (var i = 0; i < lines.length; ++i) {
            if (lines[i].t <= ms) found = i; else break
        }
        return found
    }
    function reload() {
        result = ({ found: false })
        loading = requested && window.hasTrack
        if (loading) requestTimer.restart()
        else requestTimer.stop()
    }
    function followLine() {
        if (visible && activeLine >= 0) positionViewAtIndex(activeLine, ListView.Center)
    }

    onActiveLineChanged: followLine()
    onVisibleChanged: followLine()
    onRequestedChanged: reload()
    Component.onCompleted: reload()
    Timer {
        id: requestTimer
        interval: 0
        onTriggered: {
            var item = list.window.queueModel.get(list.window.queueIndex)
            if (item) library.requestLyrics(item.source, item.path)
        }
    }
    Connections {
        target: list.window
        onNowPlayingChanged: list.reload()
    }
    Connections {
        target: library
        onOnlineChanged: list.reload()
        onLyricsReady: {
            if (list.requested && list.window.isCurrent(source, path) &&
                    (result.origin !== "online" || library.onlineLyrics)) {
                list.result = result
                list.loading = false
                list.positionViewAtBeginning()
                list.followLine()
            }
        }
    }
    clip: true
    model: result.synced ? result.lines : []
    header: Column {
        width: list.width
        Loader { width: parent.width; sourceComponent: list.heading }
        Label {
            visible: !list.result.synced && !!list.result.found
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * x
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: list.result.plain || ""
        }
    }
    delegate: Label {
        x: Theme.horizontalPageMargin
        width: list.width - 2 * x
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        color: index === list.activeLine ? Theme.highlightColor : Theme.secondaryColor
        font.pixelSize: index === list.activeLine ? Theme.fontSizeMedium : Theme.fontSizeSmall
        text: modelData.text
    }
    MouseArea {
        z: 2
        enabled: list.tapEnabled
        y: list.contentY
        width: list.width
        height: list.height
        onClicked: list.tapped()
    }
    VerticalScrollDecorator {}
}
