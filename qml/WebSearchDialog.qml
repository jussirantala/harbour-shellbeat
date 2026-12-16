import QtQuick 2.0
import Sailfish.Silica 1.0

// Explains what will be sent, then opens the search in the browser. Nothing is sent before accepting.
Dialog {
    id: dialog
    property string heading
    property string provider
    property string baseUrl
    property string baseQuery
    property bool instrumentChoice: false
    property int instrument: 0 // 0 guitar, 1 bass
    readonly property string query: (baseQuery + (instrumentChoice ? (instrument === 1 ? " bass" : " guitar") : "")).trim()

    onAccepted: Qt.openUrlExternally(baseUrl + encodeURIComponent(query))

    Column {
        width: parent.width
        DialogHeader { title: dialog.heading; acceptText: qsTr("Open") }
        ComboBox {
            visible: dialog.instrumentChoice
            width: parent.width
            label: qsTr("Instrument")
            currentIndex: dialog.instrument
            menu: ContextMenu {
                MenuItem { text: qsTr("Guitar"); onClicked: dialog.instrument = 0 }
                MenuItem { text: qsTr("Bass"); onClicked: dialog.instrument = 1 }
            }
        }
        TextField {
            id: field
            width: parent.width
            label: qsTr("Search for")
            text: dialog.baseQuery
            inputMethodHints: Qt.ImhNoPredictiveText
            onTextChanged: dialog.baseQuery = text
        }
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * x
            wrapMode: Text.Wrap
            color: Theme.secondaryColor
            font.pixelSize: Theme.fontSizeExtraSmall
            text: qsTr("This opens %1 in the browser and sends it the text “%2”. Nothing else leaves the device.").arg(dialog.provider).arg(dialog.query)
        }
    }
}
