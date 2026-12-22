import QtQuick 2.0
import Sailfish.Silica 1.0

// One playlist: play, shuffle, rename, export as M3U8, delete; tracks can be moved and removed.
Page {
    id: page
    property double playlistId: -1
    readonly property var window: __silica_applicationwindow_instance
    property int refresh: 0
    property string name: { refresh; return library.playlistName(playlistId) }
    property var entries: { refresh; return library.playlistEntries(playlistId) }
    property string exportNote

    Connections {
        target: library
        onPlaylistsChanged: page.refresh++
        onScanChanged: page.refresh++
        onSourcesChanged: page.refresh++
    }
    RemorsePopup { id: remorse }

    function playable() { return window.playlistItems(playlistId, false) }

    SilicaListView {
        id: listView
        property int reorderTarget: -1
        property int reorderFrom: -1
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: page.entries
        header: Column {
            width: listView.width
            PageHeader {
                title: page.name
                description: qsTr("%n track(s)", "", page.entries.length)
            }
            Label {
                visible: text !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                text: page.exportNote
            }
        }
        PullDownMenu {
            MenuItem {
                text: qsTr("Delete playlist")
                onClicked: remorse.execute(qsTr("Deleting playlist"), function() {
                    library.deletePlaylist(page.playlistId)
                    pageStack.pop()
                })
            }
            MenuItem {
                text: qsTr("Export as M3U8")
                enabled: page.entries.length > 0
                onClicked: {
                    var result = library.exportPlaylist(page.playlistId)
                    page.exportNote = result.ok ? qsTr("Exported to %1").arg(result.path) : qsTr("Export failed: %1").arg(result.error)
                }
            }
            MenuItem {
                text: qsTr("Rename")
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("NewPlaylistDialog.qml"), { name: page.name, heading: qsTr("Rename playlist") })
                    dialog.accepted.connect(function() { library.renamePlaylist(page.playlistId, dialog.name) })
                }
            }
            MenuItem {
                text: qsTr("Shuffle")
                enabled: page.playable().length > 0
                onClicked: window.playShuffled(page.playable())
            }
            MenuItem {
                text: qsTr("Play")
                enabled: page.playable().length > 0
                onClicked: window.playQueue(page.playable(), 0)
            }
        }
        ViewPlaceholder {
            enabled: page.entries.length === 0
            text: qsTr("This playlist is empty")
            hintText: qsTr("Add tracks from a track, album or artist menu")
        }
        delegate: ListItem {
            id: item
            readonly property bool current: window.isCurrent(modelData.source, modelData.path)
            width: listView.width
            contentHeight: Theme.itemSizeMedium
            onClicked: {
                if (!modelData.available) return
                var items = page.playable()
                var start = 0
                for (var i = 0; i < items.length; ++i) {
                    if (items[i].source === modelData.source && items[i].path === modelData.path && items[i].title === modelData.title) { start = i; break }
                }
                window.playQueue(items, start)
            }
            menu: Component {
                ContextMenu {
                    DownloadTrackMenuItem {
                        trackSource: modelData.source
                        trackPath: modelData.path
                    }
                    MenuItem {
                        text: qsTr("Move up")
                        visible: index > 0
                        onClicked: library.movePlaylistEntry(page.playlistId, modelData.position, page.entries[index - 1].position)
                    }
                    MenuItem {
                        text: qsTr("Move down")
                        visible: index < page.entries.length - 1
                        onClicked: library.movePlaylistEntry(page.playlistId, modelData.position, page.entries[index + 1].position)
                    }
                    MenuItem {
                        text: qsTr("Remove")
                        onClicked: {
                            var position = modelData.position
                            item.remorseAction(qsTr("Removing"), function() { library.removeFromPlaylist(page.playlistId, position) })
                        }
                    }
                }
            }
            PlayingIndicator {
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                visible: item.current
                running: window.playing
            }
            Label {
                id: numberLabel
                x: Theme.horizontalPageMargin
                width: Theme.itemSizeExtraSmall
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.secondaryColor
                visible: !item.current
                text: index + 1
            }
            Rectangle {
                width: parent.width
                height: Theme.paddingSmall
                color: Theme.highlightColor
                visible: listView.reorderTarget === index
            }
            ReorderHandle {
                id: handle
                rowIndex: index
                list: listView
                onTargetChanged: {
                    listView.reorderTarget = to
                    listView.reorderFrom = to < 0 ? -1 : rowIndex
                }
                onDropped: library.movePlaylistEntry(page.playlistId, page.entries[from].position, page.entries[to].position)
            }
            Column {
                anchors {
                    left: numberLabel.right
                    right: handle.visible ? handle.left : parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                opacity: modelData.available ? 1.0 : Theme.opacityLow
                Label {
                    width: parent.width
                    textFormat: Text.PlainText
                    truncationMode: TruncationMode.Fade
                    color: item.current || item.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: modelData.title
                }
                Label {
                    width: parent.width
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    textFormat: Text.PlainText
                    truncationMode: TruncationMode.Fade
                    text: modelData.available ? modelData.artist : qsTr("Not in the library")
                }
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
