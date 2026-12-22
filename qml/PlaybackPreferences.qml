import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    property var servers: library.sftpSources()
    Connections {
        target: library
        onSourcesChanged: page.servers = library.sftpSources()
    }
    SilicaFlickable {
        anchors.fill: parent
        contentHeight: content.height
        Column {
            id: content
            width: parent.width
            spacing: Theme.paddingMedium
            PageHeader { title: qsTr("Playback preferences") }
            SectionHeader { text: qsTr("Streaming quality") }
            ComboBox {
                width: parent.width
                label: qsTr("Quality")
                currentIndex: library.qualityMode
                menu: ContextMenu {
                    MenuItem { text: qsTr("Original"); onClicked: library.qualityMode = 0 }
                    MenuItem { text: qsTr("Data saver"); onClicked: library.qualityMode = 1 }
                }
            }
            ComboBox {
                width: parent.width
                label: qsTr("Data saver sound quality")
                enabled: library.qualityMode === 1
                currentIndex: library.qualityPreset
                menu: ContextMenu {
                    MenuItem { text: qsTr("Low · 64 kbps · about 29 MB/h"); onClicked: library.qualityPreset = 0 }
                    MenuItem { text: qsTr("Balanced · 96 kbps · about 43 MB/h"); onClicked: library.qualityPreset = 1 }
                    MenuItem { text: qsTr("High · 128 kbps · about 58 MB/h"); onClicked: library.qualityPreset = 2 }
                    MenuItem { text: qsTr("Very high · 256 kbps · about 115 MB/h"); onClicked: library.qualityPreset = 3 }
                    MenuItem { text: qsTr("Maximum · 320 kbps · about 144 MB/h"); onClicked: library.qualityPreset = 4 }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                wrapMode: Text.Wrap
                text: qsTr("A smaller audio stream for SFTP tracks. Nothing is saved on the server. Needs ffmpeg on the server.")
            }
            SectionHeader { text: qsTr("Data saver per server") }
            Label {
                visible: page.servers.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                wrapMode: Text.Wrap
                text: qsTr("No SFTP servers yet.")
            }
            Repeater {
                model: page.servers
                delegate: BackgroundItem {
                    width: content.width
                    height: serverColumn.height + 2 * Theme.paddingMedium
                    enabled: modelData.encoderState !== 1
                    onClicked: library.checkEncoder(modelData.id)
                    Column {
                        id: serverColumn
                        x: Theme.horizontalPageMargin
                        y: Theme.paddingMedium
                        width: parent.width - 2 * x
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            textFormat: Text.PlainText
                            text: modelData.name
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: modelData.encoderState === 2 ? Theme.highlightColor : Theme.secondaryColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            textFormat: Text.PlainText
                            text: modelData.encoderState === 1 ? qsTr("Checking…")
                                  : modelData.encoderState === 2 ? qsTr("Data saver available")
                                  : modelData.encoderState === 3 ? qsTr("Not available (%1)").arg(modelData.encoderDetail)
                                  : modelData.encoderState === 4 ? qsTr("Could not check (%1)").arg(modelData.encoderDetail)
                                  : qsTr("Not checked yet · tap to check")
                        }
                    }
                }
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
