import QtQuick 2.0
import Sailfish.Silica 1.0

// Pick a playlist (or create one) for `items`, a list of track references.
Page {
    id: page
    property var items: []
    property var lists: library.playlists()
    property bool closeWhenActive: false
    // After the "New playlist" dialog is gone, leave this page too.
    onStatusChanged: if (status === PageStatus.Active && closeWhenActive) pageStack.pop()

    function addTo(id) {
        library.addToPlaylist(id, page.items)
        pageStack.pop()
    }

    SilicaListView {
        anchors.fill: parent
        model: page.lists
        header: Column {
            width: parent.width
            PageHeader {
                title: qsTr("Add to playlist")
                description: qsTr("%n track(s)", "", page.items.length)
            }
            BackgroundItem {
                width: parent.width
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("NewPlaylistDialog.qml"))
                    dialog.accepted.connect(function() {
                        var id = library.createPlaylist(dialog.name)
                        if (id >= 0) library.addToPlaylist(id, page.items)
                        page.closeWhenActive = true
                    })
                }
                Icon {
                    id: addIcon
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-m-add"
                }
                Label {
                    anchors {
                        left: addIcon.right
                        leftMargin: Theme.paddingMedium
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    text: qsTr("New playlist…")
                    color: Theme.highlightColor
                }
            }
        }
        ViewPlaceholder {
            enabled: page.lists.length === 0
            text: qsTr("No playlists yet")
            hintText: qsTr("Create the first one above")
        }
        delegate: ListItem {
            contentHeight: Theme.itemSizeMedium
            onClicked: page.addTo(modelData.id)
            Column {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                anchors.verticalCenter: parent.verticalCenter
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    textFormat: Text.PlainText
                    text: modelData.name
                }
                Label {
                    width: parent.width
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: qsTr("%n track(s)", "", modelData.count)
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
