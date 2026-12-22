import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    id: page
    // Re-read the lists whenever sources or scan progress change.
    property var folders: { library.sourceCount; return library.localFolders() }
    property var servers: { library.sourceCount; library.scanning; return library.sftpSources() }

    Connections {
        target: library
        onSourceProgressChanged: page.servers = library.sftpSources()
        onSourcesChanged: {
            page.folders = library.localFolders()
            page.servers = library.sftpSources()
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        contentHeight: content.height + Theme.paddingLarge
        PullDownMenu {
            MenuItem {
                text: qsTr("Scan all sources")
                enabled: !library.scanning && library.activeSourceCount > 0
                onClicked: library.rescan()
            }
            MenuItem {
                text: qsTr("Add local folder")
                enabled: !library.scanning
                onClicked: pageStack.push(Qt.resolvedUrl("LocalFolderPage.qml"), { returnPage: page })
            }
            MenuItem {
                text: qsTr("Add SFTP server")
                enabled: !library.scanning
                onClicked: pageStack.push(Qt.resolvedUrl("SftpSourcePage.qml"))
            }
        }
        Column {
            id: content
            width: parent.width
            PageHeader {
                title: qsTr("Sources")
                description: library.indexingScan ? qsTr("Updating library…") : ""
            }
            SectionHeader { text: qsTr("SFTP servers") }
            Label {
                visible: page.servers.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                text: qsTr("No servers yet. Pull down to add one.")
            }
            Repeater {
                model: page.servers
                delegate: BackgroundItem {
                    id: serverItem
                    width: content.width
                    height: serverColumn.height + 2 * Theme.paddingLarge + Theme.paddingSmall
                    Rectangle {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        height: parent.height - Theme.paddingSmall
                        radius: Theme.paddingSmall
                        color: Theme.rgba(Theme.highlightBackgroundColor, serverItem.highlighted ? Theme.opacityLow : Theme.opacityFaint)
                    }
                    onClicked: pageStack.push(Qt.resolvedUrl("SftpSourcePage.qml"), { sourceId: modelData.id })
                    Switch {
                        id: serverSwitch
                        anchors {
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        automaticCheck: false
                        checked: modelData.enabled
                        onClicked: library.setSourceEnabled(modelData.id, !modelData.enabled)
                    }
                    Column {
                        id: serverColumn
                        x: Theme.horizontalPageMargin + Theme.paddingMedium
                        y: Theme.paddingLarge
                        width: parent.width - 2 * x - serverSwitch.width
                        opacity: modelData.enabled ? 1.0 : Theme.opacityHigh
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            textFormat: Text.PlainText
                            text: modelData.name
                        }
                        Label {
                            width: parent.width
                            color: Theme.secondaryColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            truncationMode: TruncationMode.Fade
                            textFormat: Text.PlainText
                            text: modelData.user + "@" + modelData.host + ":" + modelData.port + " · " + modelData.root
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: Theme.highlightColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            textFormat: Text.PlainText
                            visible: text !== ""
                            text: !modelData.enabled ? qsTr("Switched off")
                                  : modelData.progress !== "" ? modelData.progress
                                  : modelData.scanning ? qsTr("Waiting to scan…")
                                  : modelData.modeLabel !== "" ? modelData.modeLabel + " · " + qsTr("%n track(s)", "", modelData.tracks)
                                                                 + (modelData.lastScan !== "" ? " · " + modelData.lastScan : "")
                                  : qsTr("Not scanned yet")
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: Theme.secondaryHighlightColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            textFormat: Text.PlainText
                            visible: modelData.enabled && modelData.error !== "" && modelData.progress === ""
                            text: qsTr("Error: %1").arg(modelData.error)
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: Theme.secondaryHighlightColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            textFormat: Text.PlainText
                            visible: modelData.enabled && modelData.warning !== ""
                            text: modelData.warning
                        }
                    }
                }
            }
            SectionHeader { text: qsTr("Local folders") }
            Label {
                visible: page.folders.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                text: qsTr("No local folders yet.")
            }
            Repeater {
                model: page.folders
                delegate: ListItem {
                    id: folderItem
                    width: content.width
                    contentHeight: Theme.itemSizeLarge
                    Rectangle {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        height: parent.height - Theme.paddingSmall
                        radius: Theme.paddingSmall
                        color: Theme.rgba(Theme.highlightBackgroundColor, folderItem.highlighted ? Theme.opacityLow : Theme.opacityFaint)
                    }
                    menu: ContextMenu {
                        MenuItem {
                            text: qsTr("Remove")
                            onClicked: folderItem.remorseAction(qsTr("Removing"), function() { library.removeFolder(modelData.path) })
                        }
                    }
                    Switch {
                        id: folderSwitch
                        anchors {
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        automaticCheck: false
                        checked: modelData.enabled
                        onClicked: library.setFolderEnabled(modelData.path, !modelData.enabled)
                    }
                    Column {
                        x: Theme.horizontalPageMargin + Theme.paddingMedium
                        width: parent.width - 2 * x - folderSwitch.width
                        opacity: modelData.enabled ? 1.0 : Theme.opacityHigh
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            textFormat: Text.PlainText
                            text: modelData.path
                        }
                        Label {
                            width: parent.width
                            color: Theme.secondaryColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            text: !modelData.enabled ? qsTr("Switched off") : modelData.available ? qsTr("Local") : qsTr("Unavailable")
                        }
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
