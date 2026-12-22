import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    property string trackSource
    property string trackPath
    property var folders: []
    readonly property var folder: folders.length > 0 ? folders[folders.length - 1] : null
    readonly property string fileName: statusOnly ? library.downloadFileName : trackPath.substring(trackPath.lastIndexOf("/") + 1)
    property string startError
    property bool started: false
    property bool cancelling: false
    property bool statusOnly: false

    SilicaListView {
        id: folderList
        anchors.fill: parent
        model: page.started ? [] : library.downloadFolders(page.folder ? page.folder.path : "")
        header: Column {
            width: parent.width
            spacing: Theme.paddingMedium
            PageHeader { title: page.started ? qsTranslate("DownloadTrackMenuItem", "Download") : qsTr("Choose download folder") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: page.folder ? page.fileName + "\n" + page.folder.name : page.fileName
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                text: page.started ? (library.downloading ? (page.cancelling ? qsTr("Canceling…") : qsTr("Downloading original…"))
                                                          : library.downloadError || qsTr("Original track saved."))
                                  : page.startError
                visible: text !== ""
            }
            ProgressBar {
                width: parent.width
                visible: page.started && library.downloading
                indeterminate: library.downloadProgress < 0
                maximumValue: 1
                value: Math.max(0, library.downloadProgress)
                valueText: indeterminate ? "" : qsTr("%1%").arg(Math.floor(value * 100))
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !page.started && !!page.folder
                enabled: !!page.folder && page.folder.writable
                text: qsTr("Save here")
                onClicked: {
                    page.startError = library.downloadTrack(page.trackSource, page.trackPath, page.folder.path)
                    page.started = page.startError === ""
                }
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !page.started && !!page.folder
                text: qsTr("Up one level")
                onClicked: {
                    page.startError = ""
                    page.folders = page.folders.slice(0, -1)
                }
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: page.started
                enabled: !page.cancelling || !library.downloading
                text: library.downloading ? qsTr("Cancel download") : qsTr("Done")
                onClicked: {
                    if (library.downloading) {
                        page.cancelling = true
                        library.cancelDownload()
                    } else {
                        pageStack.pop()
                    }
                }
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: page.started && !page.statusOnly && !library.downloading && library.downloadError !== ""
                text: qsTr("Choose another folder")
                onClicked: {
                    page.cancelling = false
                    page.started = false
                }
            }
        }
        delegate: BackgroundItem {
            onClicked: {
                page.startError = ""
                page.folders = page.folders.concat([modelData])
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                truncationMode: TruncationMode.Fade
                textFormat: Text.PlainText
                text: modelData.name
            }
        }
        ViewPlaceholder {
            enabled: !page.started && !page.folder && folderList.count === 0
            text: qsTr("No accessible download folders")
        }
        VerticalScrollDecorator {}
    }
}
