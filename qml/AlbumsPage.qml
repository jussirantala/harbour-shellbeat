import QtQuick 2.0
import Sailfish.Silica 1.0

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
            onClicked: pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                artist: artist, album: modelData.name, albumLabel: modelData.label, artistLabel: artistLabel
            })
            Label {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                textFormat: Text.PlainText
                truncationMode: TruncationMode.Fade
                text: modelData.label
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
