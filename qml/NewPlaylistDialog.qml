import QtQuick 2.0
import Sailfish.Silica 1.0

// Asks for a playlist name (new playlist or rename). Read `name` in onAccepted.
Dialog {
    id: dialog
    property string name
    property string heading: qsTr("New playlist")
    canAccept: nameField.text.trim().length > 0

    onAccepted: name = nameField.text.trim()

    Column {
        width: parent.width
        DialogHeader { title: dialog.heading; acceptText: qsTr("Save") }
        TextField {
            id: nameField
            width: parent.width
            label: qsTr("Name")
            placeholderText: qsTr("Playlist name")
            text: dialog.name
            focus: true
            inputMethodHints: Qt.ImhNoPredictiveText
            EnterKey.enabled: text.trim().length > 0
            EnterKey.iconSource: "image://theme/icon-m-enter-accept"
            EnterKey.onClicked: dialog.accept()
        }
    }
}
