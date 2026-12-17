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
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: page.albumList
        header: PageHeader {
            title: page.artistLabel
            description: qsTr("%n album(s)", "", page.albumList.length)
        }
        PullDownMenu {
            MenuItem {
                text: qsTr("Shuffle all")
                onClicked: window.playShuffled(library.artistItems(page.artist))
            }
            MenuItem {
                text: qsTr("Play all")
                onClicked: window.playQueue(library.artistItems(page.artist), 0)
            }
        }
        delegate: ListItem {
            id: item
            width: list.width
            contentHeight: Theme.itemSizeLarge
            onClicked: pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                artist: page.artist, album: modelData.name, albumLabel: modelData.label, artistLabel: page.artistLabel
            })
            menu: Component {
                MediaMenu { provider: function() { return library.albumItems(page.artist, modelData.name) } }
            }
            AlbumCover {
                id: thumb
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeMedium - Theme.paddingSmall
                source: modelData.cover
                label: modelData.label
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
    MiniPlayer { id: miniPlayer }
}
