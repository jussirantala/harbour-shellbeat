import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    property string folderPath
    property string folderName
    property var returnPage
    property bool addFailed: false

    SilicaListView {
        id: folderList
        anchors.fill: parent
        model: library.subfolders(page.folderPath)
        header: Column {
            width: parent.width
            PageHeader { title: page.folderPath ? page.folderName : qsTr("Choose location") }
            Button {
                visible: page.folderPath !== ""
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Add this folder")
                onClicked: {
                    if (library.addFolder(page.folderPath)) pageStack.pop(page.returnPage)
                    else page.addFailed = true
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                text: page.addFailed ? qsTr("This folder could not be added.")
                     : page.folderPath ? qsTr("Subfolders are included when scanning.")
                     : qsTr("Browse Music or a mounted memory card.")
            }
        }
        ViewPlaceholder {
            enabled: folderList.count === 0
            text: page.folderPath ? qsTr("No subfolders") : qsTr("No accessible music locations")
        }
        delegate: BackgroundItem {
            onClicked: pageStack.push(Qt.resolvedUrl("LocalFolderPage.qml"), {
                folderPath: modelData.path, folderName: modelData.name, returnPage: page.returnPage
            })
            Label {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                truncationMode: TruncationMode.Fade
                textFormat: Text.PlainText
                text: modelData.name
            }
        }
        VerticalScrollDecorator {}
    }
}
