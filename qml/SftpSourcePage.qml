import QtQuick 2.0
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0

Page {
    id: page
    property string sourceId // empty when adding
    property var draft: library.sourceDraft(sourceId)
    property string testMessage
    property bool testOk: false
    property string reviewHost
    property int reviewPort
    readonly property bool testedEndpointMatches: reviewHost !== "" && hostField.text.trim() === reviewHost && enteredPort() === reviewPort
    property string pendingFingerprint
    property string changedFingerprint // the key the server presents now, when it differs from the trusted one
    property string trustedFingerprint
    property bool changedKey: false
    property string keyMessage
    property string saveError
    property string altMessage // result of testing the alternative address
    property bool altOk: false
    property bool altMismatch: false
    property string altFingerprint // the key the alternative address presents when it differs from the main address's key
    property string altTrustedFingerprint

    function enteredPort() {
        var text = portField.text.trim()
        var port = /^[0-9]+$/.test(text) ? Number(text) : 0
        return port >= 1 && port <= 65535 ? port : 0
    }

    function fields() {
        return {
            id: draft.id,
            name: nameField.text,
            host: hostField.text,
            port: enteredPort(),
            alternative: altField.text,
            user: userField.text,
            root: rootField.text,
            useKey: authBox.currentIndex === 1,
            scanMode: scanBox.currentIndex,
            password: passwordField.text,
            passphrase: passphraseField.text
        }
    }

    Connections {
        target: library
        onTestFinished: {
            page.reviewHost = testedHost
            page.reviewPort = testedPort
            page.testOk = ok
            page.testMessage = message
            page.changedKey = changedKey
            page.pendingFingerprint = needsTrust ? fingerprint : ""
            page.changedFingerprint = changedKey ? fingerprint : ""
            page.trustedFingerprint = changedKey ? library.trustedHostKey(testedHost, testedPort) : ""
        }
    }

    Connections {
        target: library
        onAlternativeTestFinished: {
            page.altOk = ok
            page.altMessage = message
            page.altMismatch = mismatch
            page.altFingerprint = mismatch ? presentedFingerprint : ""
            page.altTrustedFingerprint = mismatch ? mainFingerprint : ""
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge
        PullDownMenu {
            MenuItem {
                visible: draft.existing
                text: qsTr("Remove server")
                onClicked: {
                    var id = draft.id
                    remorse.execute(qsTr("Removing server"), function() { library.removeSftpSource(id); pageStack.pop() })
                }
            }
            MenuItem {
                text: qsTr("Save")
                onClicked: {
                    page.saveError = library.saveSftpSource(page.fields())
                    if (page.saveError === "") pageStack.pop()
                }
            }
        }
        RemorsePopup { id: remorse }
        RemorsePopup { id: replaceRemorse }
        Column {
            id: column
            width: parent.width
            PageHeader { title: draft.existing ? qsTr("Edit SFTP server") : qsTr("Add SFTP server") }
            TextField {
                id: nameField
                width: parent.width
                label: qsTr("Name")
                placeholderText: label
                text: draft.name
                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                EnterKey.onClicked: hostField.focus = true
            }
            Row {
                width: parent.width
                TextField {
                    id: hostField
                    width: parent.width - portField.width
                    label: qsTr("Host")
                    placeholderText: label
                    text: draft.host
                    inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhUrlCharactersOnly
                    EnterKey.iconSource: "image://theme/icon-m-enter-next"
                    EnterKey.onClicked: portField.focus = true
                }
                TextField {
                    id: portField
                    width: Math.max(Theme.itemSizeHuge, parent.width / 4)
                    label: qsTr("Port")
                    placeholderText: label
                    text: draft.port
                    inputMethodHints: Qt.ImhDigitsOnly
                    EnterKey.iconSource: "image://theme/icon-m-enter-next"
                    EnterKey.onClicked: userField.focus = true
                }
            }
            TextField {
                id: altField
                width: parent.width
                label: qsTr("Alternative address")
                placeholderText: label
                description: qsTr("Used when the main address can't be reached, for example over a VPN.")
                text: draft.alternative
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhUrlCharactersOnly
                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                EnterKey.onClicked: userField.focus = true
            }
            TextField {
                id: userField
                width: parent.width
                label: qsTr("User name")
                placeholderText: label
                text: draft.user
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                EnterKey.onClicked: rootField.focus = true
            }
            TextField {
                id: rootField
                width: parent.width
                label: qsTr("Remote music folder")
                placeholderText: label
                text: draft.root
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            ComboBox {
                id: authBox
                width: parent.width
                label: qsTr("Sign in with")
                currentIndex: draft.useKey ? 1 : 0
                menu: ContextMenu {
                    MenuItem { text: qsTr("Password") }
                    MenuItem { text: qsTr("Private key") }
                }
            }
            PasswordField {
                id: passwordField
                visible: authBox.currentIndex === 0
                width: parent.width
                label: qsTr("Password")
                placeholderText: library.hasSecret(draft.id, "password") ? qsTr("Saved (leave empty to keep)") : qsTr("Password")
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            Button {
                visible: authBox.currentIndex === 1
                anchors.horizontalCenter: parent.horizontalCenter
                text: library.hasKey(draft.id) || page.keyMessage !== "" ? qsTr("Replace private key…") : qsTr("Import private key…")
                onClicked: pageStack.push(keyPicker)
            }
            Label {
                visible: authBox.currentIndex === 1
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                text: page.keyMessage !== "" ? page.keyMessage
                      : library.hasKey(draft.id) ? qsTr("A key is stored privately in the app.")
                      : qsTr("Pick a key file from Documents or Downloads. It is copied into the app's private storage.")
            }
            PasswordField {
                id: passphraseField
                visible: authBox.currentIndex === 1
                width: parent.width
                label: qsTr("Key passphrase (optional)")
                placeholderText: library.hasSecret(draft.id, "passphrase") ? qsTr("Saved (leave empty to keep)") : label
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            ComboBox {
                id: scanBox
                width: parent.width
                label: qsTr("Scan mode")
                description: currentIndex === 0 ? qsTr("Use ffprobe on the server when available, otherwise read tags over SFTP.")
                                                : qsTr("Never run commands on the server; read tags over SFTP.")
                currentIndex: draft.scanMode
                menu: ContextMenu {
                    MenuItem { text: qsTr("Automatic") }
                    MenuItem { text: qsTr("SFTP only") }
                }
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                text: library.testing ? qsTr("Testing…") : qsTr("Test connection")
                enabled: !library.testing
                onClicked: {
                    page.testMessage = ""
                    page.pendingFingerprint = ""
                    page.changedFingerprint = ""
                    page.changedKey = false
                    page.altMessage = ""
                    page.altMismatch = false
                    page.altFingerprint = ""
                    library.testConnection(page.fields())
                }
            }
            Label {
                // The test uses what is typed above; an empty field falls back to the saved secret.
                visible: text !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                text: authBox.currentIndex === 0
                      ? (passwordField.text !== "" ? qsTr("Tests with the password typed above")
                         : library.hasSecret(draft.id, "password") ? qsTr("Tests with the saved password") : "")
                      : (passphraseField.text !== "" ? qsTr("Tests with the passphrase typed above")
                         : library.hasSecret(draft.id, "passphrase") ? qsTr("Tests with the saved passphrase") : "")
            }
            Label {
                visible: text !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: page.changedKey ? Theme.highlightColor : page.testOk ? Theme.highlightColor : Theme.secondaryHighlightColor
                font.bold: page.changedKey
                textFormat: Text.PlainText
                text: altField.text.trim() !== "" && page.testMessage !== "" ? qsTr("Main address: %1").arg(page.testMessage) : page.testMessage
            }
            Label {
                visible: page.altMessage !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: page.altMismatch || page.altOk ? Theme.highlightColor : Theme.secondaryHighlightColor
                font.bold: page.altMismatch
                textFormat: Text.PlainText
                text: qsTr("Alternative address: %1").arg(page.altMessage)
            }
            Column {
                visible: page.altFingerprint !== ""
                width: parent.width
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: Theme.fontSizeExtraSmall
                    textFormat: Text.PlainText
                    text: qsTr("Trusted key of the main address:") + "\n" + page.altTrustedFingerprint + "\n\n" + qsTr("Key the alternative address presents:") + "\n" + page.altFingerprint
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.Wrap
                    color: Theme.secondaryHighlightColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: qsTr("The alternative address is only used when it presents the same key as the main address. If this is the same server, fix the key on the main address first; otherwise check the address.")
                }
            }
            Column {
                visible: page.pendingFingerprint !== ""
                width: parent.width
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: Theme.fontSizeExtraSmall
                    textFormat: Text.PlainText
                    text: qsTr("Host key fingerprint:") + "\n" + page.pendingFingerprint
                }
                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Trust this host key")
                    enabled: page.testedEndpointMatches && !library.testing
                    onClicked: {
                        if (!page.testedEndpointMatches) return
                        library.trustHost(page.reviewHost, page.reviewPort, page.pendingFingerprint)
                        page.pendingFingerprint = ""
                        page.testMessage = ""
                        library.testConnection(page.fields())
                    }
                }
            }
            Column {
                visible: page.changedFingerprint !== ""
                width: parent.width
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: Theme.fontSizeExtraSmall
                    textFormat: Text.PlainText
                    text: qsTr("Trusted key:") + "\n" + page.trustedFingerprint + "\n\n" + qsTr("Key the server presents now:") + "\n" + page.changedFingerprint
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.Wrap
                    color: Theme.secondaryHighlightColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: qsTr("Replace the trusted key only if you know why it changed, for example the server was reinstalled. Check the new fingerprint with the server's owner first.")
                }
                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Replace trusted key")
                    enabled: page.testedEndpointMatches && !library.testing
                    onClicked: {
                        if (!page.testedEndpointMatches) return
                        var host = page.reviewHost
                        var port = page.reviewPort
                        var fingerprint = page.changedFingerprint
                        replaceRemorse.execute(qsTr("Replacing trusted key"), function() {
                            if (!page.testedEndpointMatches || page.reviewHost !== host || page.reviewPort !== port
                                    || page.changedFingerprint !== fingerprint || library.testing) return
                            library.replaceTrustedHost(host, port, fingerprint)
                            page.changedFingerprint = ""
                            page.trustedFingerprint = ""
                            page.changedKey = false
                            page.testMessage = ""
                            library.testConnection(page.fields())
                        })
                    }
                }
            }
            Label {
                visible: page.saveError !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                textFormat: Text.PlainText
                text: page.saveError
            }
        }
        VerticalScrollDecorator {}
    }

    Component {
        id: keyPicker
        FilePickerPage {
            title: qsTr("Choose private key")
            onSelectedContentPropertiesChanged: {
                page.keyMessage = library.importKey(draft.id, selectedContentProperties.filePath)
                if (page.keyMessage === "") page.keyMessage = qsTr("Key imported into private storage.")
            }
        }
    }
}
