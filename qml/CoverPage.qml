import QtQuick 2.0
import Sailfish.Silica 1.0

// App cover. Playing or paused: dimmed album art, title, artist, progress bar and previous / play-pause / next.
// Empty queue: logo with library statistics and an action that shuffles the whole library.
CoverBackground {
    id: cover
    property var window
    readonly property real progress: window.duration > 0 ? Math.min(1, window.position / window.duration) : 0

    // ---- track view
    AlbumCover {
        anchors { top: parent.top; left: parent.left }
        visible: window.hasTrack
        width: parent.width
        source: window.nowPlaying.cover || ""
        label: window.nowPlaying.albumLabel || window.nowPlaying.title || ""
        opacity: 0.45
    }
    Column {
        anchors {
            left: parent.left
            right: parent.right
            margins: Theme.paddingLarge
            bottom: parent.bottom
            bottomMargin: Theme.itemSizeSmall + Theme.paddingLarge + Theme.paddingMedium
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
    Rectangle {
        id: progressTrack
        visible: window.hasTrack
        anchors {
            left: parent.left
            right: parent.right
            margins: Theme.paddingLarge
            bottom: parent.bottom
            bottomMargin: Theme.itemSizeSmall + Theme.paddingLarge
        }
        height: Theme.paddingSmall / 2
        color: Theme.rgba(Theme.highlightColor, Theme.opacityFaint)
        Rectangle {
            width: parent.width * cover.progress
            height: parent.height
            color: Theme.highlightColor
        }
    }

    // ---- idle view
    Column {
        anchors.centerIn: parent
        width: parent.width - 2 * Theme.paddingLarge
        spacing: Theme.paddingMedium
        visible: !window.hasTrack
        Image {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Theme.itemSizeHuge
            height: width
            source: Qt.resolvedUrl("logo.png")
            smooth: true
            fillMode: Image.PreserveAspectFit
        }
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: "Shellbeat"
            color: Theme.highlightColor
            font.pixelSize: Theme.fontSizeLarge
        }
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: Theme.secondaryColor
            font.pixelSize: Theme.fontSizeExtraSmall
            text: library.scanning ? qsTr("Scanning sources…")
                  : library.trackCount > 0 ? qsTr("%1 tracks · %2 sources").arg(library.trackCount).arg(library.sourceCount)
                  : qsTr("No music yet")
        }
    }

    CoverActionList {
        enabled: !!window.hasTrack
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
    CoverActionList {
        enabled: !window.hasTrack && library.trackCount > 0
        CoverAction {
            iconSource: "image://theme/icon-cover-play"
            onTriggered: window.playShuffled(window.allLibraryItems())
        }
    }
}
