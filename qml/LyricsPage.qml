import QtQuick 2.0
import Sailfish.Silica 1.0

// Lyrics of the current track: embedded tags, a sidecar .lrc/.txt, or (only if enabled in Settings) LRCLIB.
// Synced lyrics highlight the current line.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    function sourceLabel(result) {
        switch (result.origin) {
        case "embedded": return qsTr("File tags")
        case "sidecar": return qsTr("%1 file next to the track").arg(result.sidecarExtension)
        case "online": return "LRCLIB"
        default: return ""
        }
    }

    LyricsView {
        id: lyrics
        anchors.fill: parent
        heading: Column {
            width: lyrics.width
            PageHeader {
                title: qsTr("Lyrics")
                description: window.nowPlaying.title || ""
            }
            Label {
                visible: !!lyrics.result.found && !!source
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                wrapMode: Text.Wrap
                readonly property string source: page.sourceLabel(lyrics.result)
                text: qsTr("Source: %1").arg(source)
            }
        }
        BusyIndicator {
            anchors.centerIn: parent
            size: BusyIndicatorSize.Large
            running: lyrics.loading
        }
        ViewPlaceholder {
            enabled: !lyrics.loading && !lyrics.result.found
            text: qsTr("No lyrics found")
            hintText: library.onlineLyrics ? qsTr("Nothing embedded, no .lrc or .txt next to the file, and nothing online")
                                           : qsTr("Looked in the file tags and next to the file. Online lookup is off in Settings.")
        }
    }
}
