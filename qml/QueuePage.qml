import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    readonly property var window: __silica_applicationwindow_instance

    SilicaListView {
        anchors.fill: parent
        model: window.queue
        header: PageHeader { title: qsTr("Queue") }
        ViewPlaceholder { enabled: window.queue.length === 0; text: qsTr("The queue is empty") }
        delegate: BackgroundItem {
            readonly property bool current: index === window.queueIndex
            onClicked: { window.queueIndex = index; window.startCurrent(); pageStack.pop() }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                color: current ? Theme.highlightColor : Theme.primaryColor
                textFormat: Text.PlainText
                truncationMode: TruncationMode.Fade
                text: modelData.title
            }
        }
        VerticalScrollDecorator {}
    }
}
