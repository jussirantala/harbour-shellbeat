import QtQuick 2.0
import Sailfish.Silica 1.0

// One album: cover header, numbered tracks with durations.
Page {
    id: page
    property string artist
    property string album
    property string artistLabel
    property string albumLabel
    readonly property var window: __silica_applicationwindow_instance
    property var trackList: { library.trackCount; return library.tracks(artist, album) }
    readonly property int totalSeconds: {
        var total = 0
        for (var i = 0; i < trackList.length; ++i) total += trackList[i].duration
        return total
    }

    function playFrom(index) {
        var items = []
        for (var i = 0; i < trackList.length; ++i) items.push({ row: trackList[i].row, title: trackList[i].title })
        window.playQueue(items, index)
    }

    SilicaListView {
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: page.trackList
        PullDownMenu {
            MenuItem {
                text: qsTr("Play album")
                enabled: page.trackList.length > 0
                onClicked: page.playFrom(0)
            }
        }
        header: Column {
            width: parent.width
            PageHeader { title: albumLabel; description: artistLabel }
            Row {
                x: Theme.horizontalPageMargin
                spacing: Theme.paddingLarge
                AlbumCover {
                    id: headerCover
                    width: Theme.itemSizeExtraLarge
                    source: library.coverFor(page.artist, page.album)
                    label: page.albumLabel
                }
                Column {
                    width: page.width - headerCover.width - 2 * Theme.horizontalPageMargin - Theme.paddingLarge
                    anchors.verticalCenter: headerCover.verticalCenter
                    Label {
                        width: parent.width
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeSmall
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        text: page.artistLabel
                    }
                    Label {
                        width: parent.width
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        text: qsTr("%n track(s)", "", page.trackList.length) + (page.totalSeconds > 0 ? " · " + window.formatTime(page.totalSeconds * 1000) : "")
                    }
                }
            }
            Item { width: 1; height: Theme.paddingMedium }
        }
        delegate: BackgroundItem {
            readonly property bool current: window.hasTrack && window.queue.length > window.queueIndex && window.queueIndex >= 0
                                            && window.queue[window.queueIndex].row === modelData.row
            onClicked: page.playFrom(index)
            Label {
                id: numberLabel
                x: Theme.horizontalPageMargin
                width: Theme.itemSizeExtraSmall
                anchors.verticalCenter: parent.verticalCenter
                color: current ? Theme.highlightColor : Theme.secondaryColor
                text: modelData.number > 0 ? modelData.number : "–"
            }
            Label {
                anchors {
                    left: numberLabel.right
                    right: durationLabel.left
                    rightMargin: Theme.paddingMedium
                    verticalCenter: parent.verticalCenter
                }
                color: current ? Theme.highlightColor : Theme.primaryColor
                textFormat: Text.PlainText
                truncationMode: TruncationMode.Fade
                text: modelData.title
            }
            Label {
                id: durationLabel
                anchors {
                    right: parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeSmall
                text: modelData.duration > 0 ? window.formatTime(modelData.duration * 1000) : ""
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
