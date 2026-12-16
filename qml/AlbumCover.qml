import QtQuick 2.0
import Sailfish.Silica 1.0

// Square album art with a placeholder that shows the initials when there is no cover (yet).
Item {
    id: cover
    property string source
    property string label
    readonly property string initials: {
        var words = label.replace(/[^\wÀ-￿ ]/g, " ").split(" ").filter(function(w) { return w.length > 0 })
        if (words.length === 0) return "♪"
        return (words[0].charAt(0) + (words.length > 1 ? words[1].charAt(0) : "")).toUpperCase()
    }
    width: Theme.itemSizeLarge
    height: width

    Rectangle {
        anchors.fill: parent
        visible: art.status !== Image.Ready
        color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityFaint)
        Label {
            anchors.centerIn: parent
            text: cover.initials
            color: Theme.highlightColor
            font.pixelSize: cover.height * 0.35
            textFormat: Text.PlainText
        }
    }
    Image {
        id: art
        anchors.fill: parent
        source: cover.source
        sourceSize: Qt.size(cover.width, cover.height)
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        visible: status === Image.Ready
    }
}
