import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    property string trackSource
    property string trackPath
    property var folders: []
    readonly property var folder: folders.length > 0 ? folders[folders.length - 1] : null
    property var options: library.downloadOptions(trackSource, trackPath)
    // Download as MP3 is chosen in the format selector, which only exists when the server can convert the track.
    property int formatIndex: 0 // the format selector lives in the list header, whose ids the page cannot see
    readonly property bool asMp3: !statusOnly && !!options.mp3 && formatIndex === 1
    readonly property string fileName: statusOnly ? library.downloadFileName
                                                  : (asMp3 ? options.mp3FileName : trackPath.substring(trackPath.lastIndexOf("/") + 1))
    property string startError
    property bool started: false
    property bool cancelling: false
    property bool statusOnly: false

    Component.onCompleted: {
        if (!statusOnly && trackSource !== "") library.checkMp3Encoder(trackSource)
    }

    Connections {
        target: library
        onDownloadOptionsChanged: if (!page.statusOnly) page.options = library.downloadOptions(page.trackSource, page.trackPath)
        onSourcesChanged: if (!page.statusOnly) page.options = library.downloadOptions(page.trackSource, page.trackPath)
    }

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
            ComboBox {
                id: formatChoice
                objectName: "formatChoice"
                width: parent.width
                visible: !page.started && !page.statusOnly && !!page.options.mp3
                label: qsTr("Format")
                description: qsTr("The server converts the track to MP3. The original stays unchanged.")
                onCurrentIndexChanged: page.formatIndex = currentIndex
                menu: ContextMenu {
                    MenuItem { text: page.options.originalLabel }
                    MenuItem { text: page.options.mp3Label }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                visible: !page.started && !page.statusOnly && !!page.options.checking
                text: qsTr("Checking whether the server can convert to MP3…")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                text: page.started ? (library.downloading ? (page.cancelling ? qsTr("Canceling…")
                                                                           : library.downloadAsMp3 ? qsTr("Downloading MP3…") : qsTr("Downloading original…"))
                                                          : library.downloadError || (library.downloadAsMp3 ? qsTr("MP3 saved.") : qsTr("Original track saved.")))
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
                    page.startError = library.downloadTrack(page.trackSource, page.trackPath, page.folder.path, page.asMp3)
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
