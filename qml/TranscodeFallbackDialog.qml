import QtQuick 2.0
import Sailfish.Silica 1.0

// Shown when Data saver is on but the server cannot provide a smaller stream: the original file is only played if the user agrees.
Dialog {
    property string serverName
    property string reason

    DialogHeader {
        id: header
        acceptText: qsTr("Play original")
        cancelText: qsTr("Cancel")
    }
    Column {
        anchors.top: header.bottom
        width: parent.width
        spacing: Theme.paddingLarge
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * x
            wrapMode: Text.Wrap
            color: Theme.highlightColor
            textFormat: Text.PlainText
            text: qsTr("Data saver is not available on %1").arg(serverName)
        }
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * x
            wrapMode: Text.Wrap
            color: Theme.secondaryHighlightColor
            textFormat: Text.PlainText
            text: reason
        }
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * x
            wrapMode: Text.Wrap
            color: Theme.secondaryColor
            text: qsTr("Play the original file instead? It uses more data. Shellbeat will not ask again for this server until it is restarted.")
        }
    }
}
