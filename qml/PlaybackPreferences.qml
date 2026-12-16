import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    SilicaFlickable {
        anchors.fill: parent
        contentHeight: content.height
        Column {
            id: content
            width: parent.width
            spacing: Theme.paddingMedium
            PageHeader { title: qsTr("Playback preferences") }
            ComboBox {
                width: parent.width
                label: qsTr("Mode")
                currentIndex: library.qualityMode
                menu: ContextMenu {
                    MenuItem { text: qsTr("Original"); onClicked: library.qualityMode = 0 }
                    MenuItem { text: qsTr("Data saver"); onClicked: library.qualityMode = 1 }
                }
            }
            ComboBox {
                width: parent.width
                label: qsTr("Data saver preset")
                enabled: library.qualityMode === 1
                currentIndex: library.qualityPreset
                menu: ContextMenu {
                    MenuItem { text: qsTr("Low · 64 kbps · about 29 MB/h"); onClicked: library.qualityPreset = 0 }
                    MenuItem { text: qsTr("Balanced · 96 kbps · about 43 MB/h"); onClicked: library.qualityPreset = 1 }
                    MenuItem { text: qsTr("High · 128 kbps · about 58 MB/h"); onClicked: library.qualityPreset = 2 }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                wrapMode: Text.Wrap
                text: qsTr("Remote transcoding is not available yet. These preferences are saved but never affect local tracks. Data estimates exclude protocol overhead.")
            }
            ComboBox {
                width: parent.width
                label: qsTr("Now playing shows")
                currentIndex: library.nowPlayingLyrics ? 1 : 0
                menu: ContextMenu {
                    MenuItem { text: qsTr("Cover art"); onClicked: library.nowPlayingLyrics = false }
                    MenuItem { text: qsTr("Lyrics"); onClicked: library.nowPlayingLyrics = true }
                }
            }
            TextSwitch {
                text: qsTr("Hide duplicates")
                description: qsTr("Local copies always win over SFTP copies. Otherwise, prefer lossless audio, then higher bitrate, then higher sample rate.")
                checked: library.hideDuplicates
                automaticCheck: false
                onClicked: library.hideDuplicates = !library.hideDuplicates
            }
            SectionHeader { text: qsTr("Online features") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                wrapMode: Text.Wrap
                text: qsTr("All off by default. Your music files and sources are never uploaded; only the text named below is sent, and only when you use the feature.")
            }
            TextSwitch {
                text: qsTr("Cover art lookup")
                description: qsTr("Sends artist and album names to MusicBrainz and the Cover Art Archive for albums without a cover.")
                checked: library.onlineCovers
                automaticCheck: false
                onClicked: library.onlineCovers = !library.onlineCovers
            }
            TextSwitch {
                text: qsTr("Online lyrics")
                description: qsTr("Sends title, artist, album and length to LRCLIB when a track has no embedded or sidecar lyrics.")
                checked: library.onlineLyrics
                automaticCheck: false
                onClicked: library.onlineLyrics = !library.onlineLyrics
            }
            TextSwitch {
                text: qsTr("Tab search")
                description: qsTr("Shows “Find guitar or bass tabs” on Now playing. It opens Songsterr in the browser with the artist and title.")
                checked: library.onlineTabs
                automaticCheck: false
                onClicked: library.onlineTabs = !library.onlineTabs
            }
        }
        VerticalScrollDecorator {}
    }
}
