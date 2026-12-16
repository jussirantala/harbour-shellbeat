import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    readonly property var info: window.nowPlaying

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge
        PullDownMenu {
            MenuItem {
                text: qsTr("Show queue")
                onClicked: pageStack.push(Qt.resolvedUrl("QueuePage.qml"))
            }
            MenuItem {
                text: qsTr("Go to album")
                onClicked: pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                    artist: info.artist, album: info.album, albumLabel: info.albumLabel, artistLabel: info.artistLabel
                })
            }
        }
        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium
            PageHeader { title: qsTr("Now playing") }
            AlbumCover {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(page.width, page.height) - 4 * Theme.horizontalPageMargin
                source: info.cover || ""
                label: info.album || info.title || ""
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: Theme.fontSizeLarge
                wrapMode: Text.Wrap
                maximumLineCount: 2
                textFormat: Text.PlainText
                text: window.playbackFailed ? qsTr("Could not play this track") : (info.title || "")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                horizontalAlignment: Text.AlignHCenter
                color: Theme.secondaryColor
                truncationMode: TruncationMode.Fade
                textFormat: Text.PlainText
                text: (info.artistLabel || "") + (info.albumLabel ? " · " + info.albumLabel : "")
            }
            Slider {
                id: positionSlider
                width: parent.width
                enabled: window.seekable && window.duration > 0
                minimumValue: 0
                maximumValue: Math.max(1, window.duration)
                handleVisible: enabled
                valueText: window.formatTime(down ? value : window.position) + " / " + window.formatTime(window.duration)
                Binding {
                    target: positionSlider
                    property: "value"
                    value: Math.min(window.position, positionSlider.maximumValue)
                    when: !positionSlider.down
                }
                onDownChanged: if (!down) window.seek(value)
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.paddingLarge
                IconButton {
                    icon.source: "image://theme/icon-m-previous"
                    onClicked: window.previous()
                }
                IconButton {
                    enabled: !window.playbackFailed
                    icon.source: window.playing ? "image://theme/icon-l-pause" : "image://theme/icon-l-play"
                    onClicked: window.togglePlayback()
                }
                IconButton {
                    enabled: window.hasNext
                    icon.source: "image://theme/icon-m-next"
                    onClicked: window.next()
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                horizontalAlignment: Text.AlignHCenter
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                truncationMode: TruncationMode.Fade
                textFormat: Text.PlainText
                text: (info.format ? info.format + " · " : "") + (info.source || "")
            }
        }
        VerticalScrollDecorator {}
    }
}
