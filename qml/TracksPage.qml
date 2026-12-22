import QtQuick 2.0
import Sailfish.Silica 1.0

// One album: cover header with artist, year, track count and total length, numbered tracks with durations.
Page {
    id: page
    property string albumKey
    property string artistLabel
    property string albumLabel
    readonly property var window: __silica_applicationwindow_instance
    property var trackList: { library.trackCount; return library.tracks(albumKey) }
    readonly property string albumCover: { library.trackCount; return library.coverFor(albumKey) }
    readonly property int albumYear: { library.trackCount; return library.albumYear(albumKey) }
    readonly property int totalSeconds: {
        var total = 0
        for (var i = 0; i < trackList.length; ++i) total += trackList[i].duration
        return total
    }

    function playFrom(index) { window.playQueue(trackList, index) }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height + selection.height
        clip: true
        model: page.trackList
        PullDownMenu {
            MenuItem {
                visible: !selection.active
                text: qsTr("Add to playlist…")
                enabled: page.trackList.length > 0
                onClicked: pageStack.push(Qt.resolvedUrl("AddToPlaylistPage.qml"), { items: page.trackList })
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Add to queue")
                enabled: page.trackList.length > 0
                onClicked: window.addToQueue(page.trackList)
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Shuffle album")
                enabled: page.trackList.length > 0
                onClicked: window.playShuffled(page.trackList)
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Play album")
                enabled: page.trackList.length > 0
                onClicked: page.playFrom(0)
            }
            MenuItem {
                visible: !selection.active && page.trackList.length > 0
                text: selection.startText
                onClicked: selection.active = true
            }
        }
        header: Column {
            width: list.width
            PageHeader { title: qsTr("Album") }
            Row {
                x: Theme.horizontalPageMargin
                spacing: Theme.paddingLarge
                AlbumCover {
                    id: headerCover
                    width: Theme.itemSizeHuge
                    source: page.albumCover
                }
                Column {
                    width: list.width - headerCover.width - 2 * Theme.horizontalPageMargin - Theme.paddingLarge
                    anchors.verticalCenter: headerCover.verticalCenter
                    Label {
                        width: parent.width
                        font.pixelSize: Theme.fontSizeLarge
                        color: Theme.highlightColor
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        text: page.albumLabel
                    }
                    Label {
                        width: parent.width
                        color: Theme.primaryColor
                        textFormat: Text.PlainText
                        truncationMode: TruncationMode.Fade
                        text: page.artistLabel
                    }
                    Label {
                        width: parent.width
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        truncationMode: TruncationMode.Fade
                        text: (page.albumYear > 0 ? page.albumYear + " · " : "") + qsTr("%n track(s)", "", page.trackList.length) + (page.totalSeconds > 0 ? " · " + window.formatTime(page.totalSeconds * 1000) : "")
                    }
                }
            }
            Item { width: 1; height: Theme.paddingLarge }
        }
        delegate: ListItem {
            id: item
            readonly property bool current: window.isCurrent(modelData.source, modelData.path)
            width: list.width
            contentHeight: Theme.itemSizeMedium
            onClicked: {
                if (selection.active) selection.toggle(index)
                else page.playFrom(index)
            }
            menu: selection.active ? null : mediaMenu
            Component {
                id: mediaMenu
                MediaMenu {
                    provider: function() { return [modelData] }
                    downloadTrack: modelData
                }
            }
            Rectangle {
                anchors.fill: parent
                visible: selection.contains(index)
                color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityLow)
            }
            Label {
                id: numberLabel
                x: Theme.horizontalPageMargin
                width: Theme.itemSizeExtraSmall
                anchors.verticalCenter: parent.verticalCenter
                color: item.current ? Theme.highlightColor : Theme.secondaryColor
                visible: !item.current
                text: modelData.number > 0 ? (modelData.number < 10 ? "0" : "") + modelData.number : "–"
            }
            PlayingIndicator {
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                visible: item.current
                running: window.playing
            }
            Label {
                anchors {
                    left: numberLabel.right
                    right: durationLabel.left
                    rightMargin: Theme.paddingMedium
                    verticalCenter: parent.verticalCenter
                }
                color: item.current || item.highlighted ? Theme.highlightColor : Theme.primaryColor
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
                color: item.current ? Theme.highlightColor : Theme.secondaryColor
                font.pixelSize: Theme.fontSizeSmall
                text: modelData.duration > 0 ? window.formatTime(modelData.duration * 1000) : ""
            }
        }
        VerticalScrollDecorator {}
    }
    PlaylistSelection {
        id: selection
        anchors.bottom: miniPlayer.top
        rows: page.trackList
        itemsForRow: function(row) { return [row] }
        onAddRequested: pageStack.push(Qt.resolvedUrl("AddToPlaylistPage.qml"), { items: items })
    }
    MiniPlayer { id: miniPlayer }
}
