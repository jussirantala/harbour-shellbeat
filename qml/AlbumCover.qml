import QtQuick 2.0
import Sailfish.Silica 1.0

Item {
    id: cover
    property string source
    // The cover provider answers with a 1x1 transparent image when an album has no artwork. The note shows until
    // real artwork is ready: while loading, after an error and for an empty source.
    readonly property bool hasArt: art.status === Image.Ready && art.implicitWidth > 1
    width: Theme.itemSizeLarge
    height: width

    Rectangle {
        anchors.fill: parent
        visible: !cover.hasArt
        color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityFaint)
        Label {
            anchors.centerIn: parent
            text: "♪"
            opacity: Theme.opacityHigh
            color: Theme.highlightColor
            font.pixelSize: cover.height * 0.35
            textFormat: Text.PlainText
        }
    }
    // The provider caps artwork at 512 px; reuse the same Qt Quick cache entry at every display size.
    Image {
        id: art
        anchors.fill: parent
        source: cover.source
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        visible: cover.hasArt
    }
}
