import QtQuick 2.0
import Sailfish.Silica 1.0

// The play queue: current track highlighted, tap to jump, move up/down, remove, clear, save as playlist.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance

    RemorsePopup { id: clearRemorse }
    RemorsePopup {
        id: removeRemorse
        property int row: -1
        onTriggered: page.window.removeVisible(row)
    }

    SilicaListView {
        id: listView
        objectName: "queueList"
        property int reorderTarget: -1
        property int reorderFrom: -1
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        enabled: !removeRemorse.active
        model: window.visibleQueue
        header: PageHeader {
            title: qsTr("Queue")
            description: qsTr("%n track(s)", "", window.queueCount)
        }
        PullDownMenu {
            MenuItem {
                text: qsTr("Clear queue")
                enabled: window.queueCount > 0
                onClicked: clearRemorse.execute(qsTr("Clearing queue"), function() { window.clearQueue(); pageStack.pop() })
            }
            MenuItem {
                text: qsTr("Save as playlist…")
                enabled: window.queueCount > 0
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("NewPlaylistDialog.qml"))
                    dialog.accepted.connect(function() {
                        var id = library.createPlaylist(dialog.name)
                        if (id >= 0) library.addToPlaylist(id, window.queueArray())
                    })
                }
            }
        }
        ViewPlaceholder {
            enabled: window.queueCount === 0
            text: qsTr("The queue is empty")
            hintText: qsTr("Use Play next or Add to queue from a track, album or artist")
        }
        delegate: ListItem {
            id: item
            // `index` is the row shown; entries of switched-off sources are hidden, so the stored index can be larger.
            readonly property int storedRow: window.visibleRows[index] === undefined ? -1 : window.visibleRows[index]
            readonly property bool current: storedRow >= 0 && storedRow === window.queueIndex
            readonly property int currentRow: window.visibleRows.indexOf(window.queueIndex)
            readonly property bool available: library.isAvailable(model.source, model.path)
            width: listView.width
            contentHeight: Theme.itemSizeMedium
            onClicked: { window.jumpToVisible(index); pageStack.pop() }
            menu: Component {
                ContextMenu {
                    DownloadTrackMenuItem {
                        trackSource: model.source
                        trackPath: model.path
                    }
                    MenuItem {
                        text: qsTr("Play next")
                        visible: item.currentRow >= 0 && index !== item.currentRow && index !== item.currentRow + 1
                        onClicked: window.playNextVisible(index)
                    }
                    MenuItem {
                        text: qsTr("Move up")
                        visible: index > 0
                        onClicked: window.moveVisible(index, index - 1)
                    }
                    MenuItem {
                        text: qsTr("Move down")
                        visible: index < window.queueCount - 1
                        onClicked: window.moveVisible(index, index + 1)
                    }
                    MenuItem {
                        text: qsTr("Remove")
                        onClicked: {
                            removeRemorse.row = index
                            removeRemorse.execute(qsTr("Removing"))
                        }
                    }
                }
            }
            Label {
                id: numberLabel
                x: Theme.horizontalPageMargin
                width: Theme.itemSizeExtraSmall
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.secondaryColor
                visible: !item.current
                opacity: item.available ? 1.0 : Theme.opacityLow
                text: index + 1
            }
            PlayingIndicator {
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                visible: item.current
                running: window.playing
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
                onDropped: window.moveVisible(from, to)
            }
            Column {
                anchors {
                    left: numberLabel.right
                    right: handle.visible ? handle.left : parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                opacity: item.available ? 1.0 : Theme.opacityLow
                Label {
                    width: parent.width
                    color: item.current || item.highlighted ? Theme.highlightColor : Theme.primaryColor
                    textFormat: Text.PlainText
                    truncationMode: TruncationMode.Fade
                    text: model.title || model.path
                }
                Label {
                    width: parent.width
                    color: item.current ? Theme.secondaryHighlightColor : Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    textFormat: Text.PlainText
                    truncationMode: TruncationMode.Fade
                    text: item.available ? model.artist : qsTr("Not in the library")
                }
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
