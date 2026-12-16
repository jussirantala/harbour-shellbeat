import QtQuick 2.0
import QtMultimedia 5.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: app
    property string playingTitle
    property bool playbackFailed: false
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState

    function play(title, row) {
        player.stop()
        playbackFailed = false
        playingTitle = title
        player.source = library.trackUrl(row)
        player.play()
    }
    readonly property int position: player.position
    readonly property int duration: player.duration
    readonly property bool seekable: player.seekable
    function seek(milliseconds) { player.seek(milliseconds) }
    function togglePlayback() {
        if (playing) player.pause()
        else player.play()
    }

    MediaPlayer {
        id: player
        onError: app.playbackFailed = true
    }

    initialPage: Component {
        Page {
            id: libraryPage
            SilicaListView {
                id: artistList
                anchors.fill: parent
                anchors.bottomMargin: miniPlayer.height
                clip: true
                model: { library.trackCount; return library.artists() }
                header: Column {
                    width: parent.width
                    PageHeader { title: qsTr("Shellbeat") }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        wrapMode: Text.Wrap
                        color: Theme.secondaryColor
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
                        text: qsTr("Sources")
                        onClicked: pageStack.push(Qt.resolvedUrl("SourcesPage.qml"))
                    }
                    MenuItem {
                        text: qsTr("Rescan sources")
                        enabled: !library.scanning && library.sourceCount > 0
                        onClicked: library.rescan()
                    }
                }
                ViewPlaceholder {
                    enabled: !library.scanning && library.trackCount === 0
                    text: library.sourceCount ? qsTr("No supported music files found") : qsTr("No music sources yet")
                    hintText: qsTr("Pull down and open Sources")
                }
                delegate: BackgroundItem {
                    onClicked: pageStack.push(Qt.resolvedUrl("AlbumsPage.qml"), { artist: modelData.name, artistLabel: modelData.label })
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        textFormat: Text.PlainText
                        truncationMode: TruncationMode.Fade
                        text: modelData.label
                    }
                }
                VerticalScrollDecorator {}
            }
            MiniPlayer { id: miniPlayer }
        }
    }
}
