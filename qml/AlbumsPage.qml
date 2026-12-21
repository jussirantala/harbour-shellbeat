import QtQuick 2.0
import Sailfish.Silica 1.0

// Albums of one artist.
Page {
    id: page
    property string artist
    property string artistLabel
    readonly property var window: __silica_applicationwindow_instance
    property var albumList: { library.trackCount; return library.albums(artist) }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height + selection.height
        clip: true
        model: page.albumList
        header: PageHeader {
            title: page.artistLabel
            description: qsTr("%n album(s)", "", page.albumList.length)
        }
        PullDownMenu {
            MenuItem {
                visible: !selection.active
                text: qsTr("Shuffle all")
                onClicked: window.playShuffled(library.artistItems(page.artist))
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Play all")
                onClicked: window.playQueue(library.artistItems(page.artist), 0)
            }
            MenuItem {
                visible: !selection.active && page.albumList.length > 0
                text: selection.startText
                onClicked: selection.active = true
            }
        }
        delegate: ListItem {
            id: item
            width: list.width
            contentHeight: Theme.itemSizeLarge
            onClicked: {
                if (selection.active) selection.toggle(index)
                else pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                    albumKey: modelData.albumKey, albumLabel: modelData.label, artistLabel: modelData.artistLabel
                })
            }
            menu: selection.active ? null : mediaMenu
            Component {
                id: mediaMenu
                MediaMenu { provider: function() { return library.albumItems(modelData.albumKey) } }
            }
            Rectangle {
                anchors.fill: parent
                visible: selection.contains(index)
                color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityLow)
            }
            AlbumCover {
                id: thumb
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeMedium - Theme.paddingSmall
                source: modelData.cover
            }
            Column {
                anchors {
                    left: thumb.right
                    leftMargin: Theme.paddingMedium
                    right: parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width
                    textFormat: Text.PlainText
                    truncationMode: TruncationMode.Fade
                    color: item.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: modelData.label
                }
                Label {
                    width: parent.width
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: (modelData.year > 0 ? modelData.year + " · " : "") + qsTr("%n track(s)", "", modelData.tracks)
                }
            }
        }
        ViewPlaceholder {
            enabled: list.count === 0
            text: qsTr("No albums")
        }
        VerticalScrollDecorator {}
    }
    PlaylistSelection {
        id: selection
        anchors.bottom: miniPlayer.top
        rows: page.albumList
        itemsForRow: function(row) { return library.albumItems(row.albumKey) }
        onAddRequested: pageStack.push(Qt.resolvedUrl("AddToPlaylistPage.qml"), { items: items })
    }
    MiniPlayer { id: miniPlayer }
}
