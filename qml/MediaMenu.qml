import QtQuick 2.0
import Sailfish.Silica 1.0

// Context menu for tracks, albums, artists and playlists. `provider` is a function returning track references
// {source, path, title, artist}.
ContextMenu {
    id: menu
    property var provider
    property var downloadTrack
    property bool showPlay: true
    readonly property var window: __silica_applicationwindow_instance

    MenuItem {
        visible: menu.showPlay
        text: qsTr("Play")
        onClicked: window.playQueue(menu.provider(), 0)
    }
    MenuItem {
        text: qsTr("Play next")
        onClicked: window.playNext(menu.provider())
    }
    MenuItem {
        text: qsTr("Add to queue")
        onClicked: window.addToQueue(menu.provider())
    }
    MenuItem {
        text: qsTr("Add to playlist…")
        onClicked: pageStack.push(Qt.resolvedUrl("AddToPlaylistPage.qml"), { items: menu.provider() })
    }
    DownloadTrackMenuItem {
        trackSource: menu.downloadTrack ? menu.downloadTrack.source : ""
        trackPath: menu.downloadTrack ? menu.downloadTrack.path : ""
    }
}
