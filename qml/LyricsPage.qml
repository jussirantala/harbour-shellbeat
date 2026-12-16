import QtQuick 2.0
import Sailfish.Silica 1.0

// Lyrics of the current track: embedded tags, a sidecar .lrc/.txt, or (only if enabled in Settings) LRCLIB.
// Synced lyrics highlight the current line.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    property var result: ({ found: false })
    property bool loading: true
    property int currentLine: -1

    function load() {
        if (!window.hasTrack) { loading = false; return }
        var item = window.queueModel.get(window.queueIndex)
        loading = true
        library.requestLyrics(item.source, item.path)
    }
    Connections {
        target: library
        onLyricsReady: {
            if (window.isCurrent(source, path)) {
                page.result = result
                page.loading = false
            }
        }
    }
    Connections {
        target: window
        onQueueIndexChanged: page.load()
    }
    Component.onCompleted: load()

    function lineAt(ms) {
        var lines = result.lines || []
        var found = -1
        for (var i = 0; i < lines.length; ++i) {
            if (lines[i].t <= ms) found = i; else break
        }
        return found
    }
    property int active: result.synced ? lineAt(window.position) : -1
    onActiveChanged: if (active >= 0) list.positionViewAtIndex(active, ListView.Center)

    SilicaListView {
        id: list
        anchors.fill: parent
        model: page.result.synced ? page.result.lines : []
        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Lyrics")
                description: window.nowPlaying.title || ""
            }
            Label {
                visible: !page.result.synced && !!page.result.found
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: page.result.plain || ""
            }
            Label {
                visible: !!page.result.found && !!page.result.origin
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                wrapMode: Text.Wrap
                text: qsTr("Source: %1").arg(page.result.origin || "")
            }
        }
        delegate: Label {
            x: Theme.horizontalPageMargin
            width: list.width - 2 * x
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignHCenter
            color: index === page.active ? Theme.highlightColor : Theme.secondaryColor
            font.pixelSize: index === page.active ? Theme.fontSizeMedium : Theme.fontSizeSmall
            text: modelData.text
        }
        BusyIndicator {
            anchors.centerIn: parent
            size: BusyIndicatorSize.Large
            running: page.loading
        }
        ViewPlaceholder {
            enabled: !page.loading && !page.result.found
            text: qsTr("No lyrics found")
            hintText: library.onlineLyrics ? qsTr("Nothing embedded, no .lrc or .txt next to the file, and nothing online")
                                           : qsTr("Looked in the file tags and next to the file. Online lookup is off in Settings.")
        }
        VerticalScrollDecorator {}
    }
}
