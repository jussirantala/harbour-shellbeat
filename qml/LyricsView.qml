import QtQuick 2.0
import Sailfish.Silica 1.0

SilicaListView {
    id: list
    readonly property var window: __silica_applicationwindow_instance
    property bool requested: true
    property bool tapEnabled: false
    property bool centerLyrics: false
    signal tapped
    property var result: ({ found: false })
    property bool loading: false
    readonly property int activeLine: result.synced ? lineAt(window.position) : -1
    // "Source: ..." for the lyrics shown, empty when there are none
    readonly property string sourceText: {
        if (!result.found) return ""
        switch (result.origin) {
        case "embedded": return qsTr("Source: %1").arg(qsTr("File tags"))
        case "sidecar": return qsTr("Source: %1").arg(qsTr("%1 file next to the track").arg(result.sidecarExtension))
        case "online": return qsTr("Source: %1").arg("LRCLIB")
        default: return ""
        }
    }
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
    onHeightChanged: if (centerLyrics) followLine()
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
    header: Item {
        width: list.width
        // The extra space lets the first and last timed lines reach the centre.
        height: headingLoader.height + (list.result.synced ? (list.centerLyrics ? list.height / 2 : 0) : plainArea.height)
        Loader { id: headingLoader; width: parent.width; sourceComponent: list.heading }
        Item {
            id: plainArea
            y: headingLoader.height
            width: parent.width
            height: list.result.synced || !list.result.found ? 0
                    : list.centerLyrics ? Math.max(list.height, plainLyrics.height) : plainLyrics.height
            Label {
                id: plainLyrics
                visible: !list.result.synced && !!list.result.found
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: list.centerLyrics ? Text.AlignHCenter : Text.AlignLeft
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: list.result.plain || ""
            }
        }
    }
    footer: Item {
        height: list.centerLyrics && list.result.synced ? list.height / 2 : 0
    }
    delegate: Label {
        x: Theme.horizontalPageMargin
        width: list.width - 2 * x
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        color: index === list.activeLine ? Theme.highlightColor : Theme.secondaryColor
        font.pixelSize: list.centerLyrics || index === list.activeLine ? Theme.fontSizeMedium : Theme.fontSizeSmall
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
