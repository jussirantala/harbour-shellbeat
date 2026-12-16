import QtQuick 2.0
import Sailfish.Silica 1.0

// App cover: album art with title and artist, previous / play-pause / next actions.
CoverBackground {
    id: cover
    readonly property var window: __silica_applicationwindow_instance

    AlbumCover {
        anchors { top: parent.top; left: parent.left; right: parent.right }
        visible: window.hasTrack
        width: parent.width
        source: window.nowPlaying.cover || ""
        label: window.nowPlaying.albumLabel || window.nowPlaying.title || ""
        opacity: 0.6
    }
    Column {
        anchors {
            left: parent.left
            right: parent.right
            margins: Theme.paddingLarge
            bottom: parent.bottom
            bottomMargin: Theme.itemSizeSmall + Theme.paddingMedium
        }
        visible: window.hasTrack
        Label {
            width: parent.width
            truncationMode: TruncationMode.Fade
            textFormat: Text.PlainText
            text: window.playingTitle
        }
        Label {
            width: parent.width
            color: Theme.secondaryColor
            font.pixelSize: Theme.fontSizeExtraSmall
            truncationMode: TruncationMode.Fade
            textFormat: Text.PlainText
            text: window.nowPlaying.artistLabel || ""
        }
    }
    Label {
        anchors.centerIn: parent
        visible: !window.hasTrack
        text: "Shellbeat"
        color: Theme.highlightColor
        font.pixelSize: Theme.fontSizeLarge
    }
    CoverActionList {
        enabled: window.hasTrack
        CoverAction {
            iconSource: "image://theme/icon-cover-previous-song"
            onTriggered: window.previous()
        }
        CoverAction {
            iconSource: window.playing ? "image://theme/icon-cover-pause" : "image://theme/icon-cover-play"
            onTriggered: window.togglePlayback()
        }
        CoverAction {
            iconSource: "image://theme/icon-cover-next-song"
            onTriggered: window.next()
        }
    }
}
