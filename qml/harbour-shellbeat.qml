import QtQuick 2.0
import QtMultimedia 5.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: app
    property string playingTitle
    property var nowPlaying: ({})
    property var queue: []      // [{row, title}]
    property int queueIndex: -1
    property bool playbackFailed: false
    readonly property bool hasTrack: playingTitle !== ""
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    readonly property int position: player.position
    readonly property int duration: player.duration > 0 ? player.duration : (nowPlaying.duration || 0) * 1000
    readonly property bool seekable: player.seekable
    readonly property bool hasNext: queueIndex >= 0 && queueIndex + 1 < queue.length
    readonly property bool hasPrevious: queueIndex > 0

    function formatTime(milliseconds) {
        var seconds = Math.max(0, Math.floor(milliseconds / 1000))
        var minutes = Math.floor(seconds / 60)
        var rest = seconds % 60
        return minutes + ":" + (rest < 10 ? "0" : "") + rest
    }

    // items: [{row, title}], index: the one to start with. Next/previous move within this queue.
    function playQueue(items, index) {
        queue = items
        queueIndex = index
        startCurrent()
    }
    function startCurrent() {
        var item = queue[queueIndex]
        player.stop()
        playbackFailed = false
        nowPlaying = library.trackInfo(item.row)
        playingTitle = nowPlaying.title
        player.source = library.trackUrl(item.row)
        player.play()
    }
    function next() {
        if (!hasNext) return
        queueIndex = queueIndex + 1
        startCurrent()
    }
    function previous() {
        if (player.position > 3000 || !hasPrevious) {
            player.seek(0)
            return
        }
        queueIndex = queueIndex - 1
        startCurrent()
    }
    function seek(milliseconds) { player.seek(milliseconds) }
    function togglePlayback() {
        if (playing) player.pause()
        else player.play()
    }

    MediaPlayer {
        id: player
        onError: app.playbackFailed = true
        onStatusChanged: if (status === MediaPlayer.EndOfMedia) app.next()
    }

    initialPage: Component {
        Page {
            id: libraryPage
            property bool showAlbums: false
            property string filterText

            SilicaGridView {
                id: grid
                anchors.fill: parent
                anchors.bottomMargin: miniPlayer.height
                clip: true
                cellWidth: libraryPage.showAlbums ? width / 2 : width
                cellHeight: libraryPage.showAlbums ? cellWidth + Theme.itemSizeSmall + Theme.paddingMedium : Theme.itemSizeLarge
                model: {
                    library.trackCount
                    return libraryPage.showAlbums ? library.allAlbums(libraryPage.filterText) : library.artists(libraryPage.filterText)
                }
                header: Column {
                    width: grid.width
                    PageHeader { title: qsTr("Library") }
                    SearchField {
                        width: parent.width
                        placeholderText: qsTr("Artist, album or track")
                        inputMethodHints: Qt.ImhNoPredictiveText
                        onTextChanged: libraryPage.filterText = text
                        EnterKey.iconSource: "image://theme/icon-m-enter-close"
                        EnterKey.onClicked: focus = false
                    }
                    Row {
                        width: parent.width
                        Repeater {
                            model: [qsTr("Artists"), qsTr("Albums")]
                            delegate: BackgroundItem {
                                width: grid.width / 2
                                height: Theme.itemSizeSmall
                                onClicked: libraryPage.showAlbums = index === 1
                                Label {
                                    anchors.centerIn: parent
                                    text: modelData
                                    color: (index === 1) === libraryPage.showAlbums ? Theme.highlightColor : Theme.primaryColor
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: Theme.paddingSmall / 2
                                    color: Theme.highlightColor
                                    visible: (index === 1) === libraryPage.showAlbums
                                }
                            }
                        }
                    }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        wrapMode: Text.Wrap
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        textFormat: Text.PlainText
                        text: library.scanning ? qsTr("Scanning sources…")
                                : qsTr("%1 tracks · %2 sources").arg(library.trackCount).arg(library.sourceCount)
                                  + (library.unavailableFolders ? "\n" + qsTr("Unavailable folders: %1").arg(library.unavailableFolders) : "")
                    }
                }
                PullDownMenu {
                    MenuItem {
                        text: qsTr("Playback preferences")
                        onClicked: pageStack.push(Qt.resolvedUrl("PlaybackPreferences.qml"))
                    }
                    MenuItem {
                        text: qsTr("Rescan sources")
                        enabled: !library.scanning && library.sourceCount > 0
                        onClicked: library.rescan()
                    }
                    MenuItem {
                        text: qsTr("Sources")
                        onClicked: pageStack.push(Qt.resolvedUrl("SourcesPage.qml"))
                    }
                }
                ViewPlaceholder {
                    enabled: !library.scanning && grid.count === 0
                    text: library.trackCount > 0 ? qsTr("Nothing matches") : library.sourceCount ? qsTr("No supported music files found") : qsTr("No music sources yet")
                    hintText: library.trackCount > 0 ? "" : qsTr("Pull down and open Sources")
                }
                delegate: BackgroundItem {
                    width: grid.cellWidth
                    height: grid.cellHeight
                    onClicked: {
                        if (libraryPage.showAlbums)
                            pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                                artist: modelData.artist, album: modelData.name, albumLabel: modelData.label, artistLabel: modelData.artistLabel
                            })
                        else
                            pageStack.push(Qt.resolvedUrl("AlbumsPage.qml"), { artist: modelData.name, artistLabel: modelData.label })
                    }
                    // Artist row
                    Item {
                        visible: !libraryPage.showAlbums
                        anchors.fill: parent
                        AlbumCover {
                            id: artistThumb
                            x: Theme.horizontalPageMargin
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.itemSizeMedium
                            source: !libraryPage.showAlbums ? modelData.cover : ""
                            label: modelData.label
                        }
                        Column {
                            anchors {
                                left: artistThumb.right
                                leftMargin: Theme.paddingMedium
                                right: parent.right
                                rightMargin: Theme.horizontalPageMargin
                                verticalCenter: parent.verticalCenter
                            }
                            Label {
                                width: parent.width
                                truncationMode: TruncationMode.Fade
                                textFormat: Text.PlainText
                                text: modelData.label
                            }
                            Label {
                                width: parent.width
                                color: Theme.secondaryColor
                                font.pixelSize: Theme.fontSizeExtraSmall
                                text: qsTr("%n album(s)", "", modelData.albums || 0) + " · " + qsTr("%n track(s)", "", modelData.tracks || 0)
                            }
                        }
                    }
                    // Album tile
                    Column {
                        visible: libraryPage.showAlbums
                        anchors {
                            fill: parent
                            margins: Theme.paddingSmall
                        }
                        spacing: Theme.paddingSmall / 2
                        AlbumCover {
                            width: parent.width
                            source: libraryPage.showAlbums ? modelData.cover : ""
                            label: modelData.label
                        }
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeSmall
                            textFormat: Text.PlainText
                            text: modelData.label
                        }
                        Label {
                            width: parent.width
                            color: Theme.secondaryColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            truncationMode: TruncationMode.Fade
                            textFormat: Text.PlainText
                            text: modelData.artistLabel || ""
                        }
                    }
                }
                VerticalScrollDecorator {}
            }
            MiniPlayer { id: miniPlayer }
        }
    }
}
