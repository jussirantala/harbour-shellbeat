import QtQuick 2.0
import Sailfish.Silica 1.0

// Albums of one artist.
Page {
    property string artist
    property string artistLabel

    SilicaListView {
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: { library.trackCount; return library.albums(artist) }
        header: PageHeader { title: artistLabel }
        delegate: BackgroundItem {
            height: Theme.itemSizeLarge
            onClicked: pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                artist: artist, album: modelData.name, albumLabel: modelData.label, artistLabel: artistLabel
            })
            AlbumCover {
                id: thumb
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeMedium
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
                    text: modelData.label
                }
                Label {
                    width: parent.width
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: qsTr("%n track(s)", "", modelData.tracks)
                }
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
