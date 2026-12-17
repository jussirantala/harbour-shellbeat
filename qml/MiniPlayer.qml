import QtQuick 2.0
import Sailfish.Silica 1.0

// Docked at the bottom of the library pages: cover, title, artist, progress line and play/pause. Tap opens Now playing.
BackgroundItem {
    id: miniPlayer
    readonly property var window: __silica_applicationwindow_instance

    width: parent.width
    height: visible ? Theme.itemSizeLarge : 0
    anchors.bottom: parent.bottom
    visible: window.hasTrack
    onClicked: pageStack.push(Qt.resolvedUrl("PlayerPage.qml"))

    Rectangle {
        anchors.fill: parent
        color: Theme.rgba(Theme.highlightDimmerColor, 0.95)
    }
    // Progress line: faint track with the elapsed part in the highlight colour
    Rectangle {
        width: parent.width
        height: Theme.paddingSmall / 2
        color: Theme.rgba(Theme.highlightColor, Theme.opacityFaint)
    }
    Rectangle {
        width: window.duration > 0 ? parent.width * Math.min(1, window.position / window.duration) : 0
        height: Theme.paddingSmall / 2
        color: Theme.highlightColor
    }
    AlbumCover {
        id: thumb
        x: Theme.horizontalPageMargin
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.itemSizeMedium - Theme.paddingSmall
        source: window.nowPlaying.cover || ""
        label: window.nowPlaying.album || window.nowPlaying.title || ""
    }
    Column {
        anchors {
            left: thumb.right
            leftMargin: Theme.paddingMedium
            right: playButton.left
            verticalCenter: parent.verticalCenter
        }
        Label {
            width: parent.width
            truncationMode: TruncationMode.Fade
            textFormat: Text.PlainText
            text: window.showPlaybackError ? qsTr("Can't play this file") : window.playingTitle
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
    IconButton {
        id: playButton
        anchors {
            right: parent.right
            rightMargin: Theme.horizontalPageMargin - Theme.paddingLarge
            verticalCenter: parent.verticalCenter
        }
        enabled: !window.playbackFailed
        icon.source: window.playing ? "image://theme/icon-m-pause" : "image://theme/icon-m-play"
        onClicked: window.togglePlayback()
    }
}
