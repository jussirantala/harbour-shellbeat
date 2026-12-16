import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    SilicaFlickable {
        anchors.fill: parent
        contentHeight: content.height
        Column {
            id: content
            width: parent.width
            spacing: Theme.paddingMedium
            PageHeader { title: qsTr("Playback preferences") }
            ComboBox {
                width: parent.width
                label: qsTr("Mode")
                currentIndex: library.qualityMode
                menu: ContextMenu {
                    MenuItem { text: qsTr("Original"); onClicked: library.qualityMode = 0 }
                    MenuItem { text: qsTr("Data saver"); onClicked: library.qualityMode = 1 }
                }
            }
            ComboBox {
                width: parent.width
                label: qsTr("Data saver preset")
                enabled: library.qualityMode === 1
                currentIndex: library.qualityPreset
                menu: ContextMenu {
                    MenuItem { text: qsTr("Low · 64 kbps · about 29 MB/h"); onClicked: library.qualityPreset = 0 }
                    MenuItem { text: qsTr("Balanced · 96 kbps · about 43 MB/h"); onClicked: library.qualityPreset = 1 }
                    MenuItem { text: qsTr("High · 128 kbps · about 58 MB/h"); onClicked: library.qualityPreset = 2 }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: Theme.secondaryColor
                wrapMode: Text.Wrap
                text: qsTr("Remote transcoding is not available yet. These preferences are saved but never affect local tracks. Data estimates exclude protocol overhead.")
            }
        }
        VerticalScrollDecorator {}
    }
}
