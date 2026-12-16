import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    property string artist
    property string album
    property string artistLabel
    property string albumLabel

    SilicaListView {
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: { library.trackCount; return library.tracks(artist, album) }
        header: PageHeader { title: albumLabel; description: artistLabel }
        delegate: BackgroundItem {
            onClicked: __silica_applicationwindow_instance.play(modelData.title, modelData.row)
            Label {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                textFormat: Text.PlainText
                truncationMode: TruncationMode.Fade
                text: (modelData.number > 0 ? modelData.number + ". " : "") + modelData.title
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
