import QtQuick 2.0
import Sailfish.Silica 1.0

// Library: Artists, Albums and Playlists tabs with search, docked mini player.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    property int tab: 0 // 0 artists, 1 albums, 2 playlists
    property string filterText
    property int refresh: 0

    // One normalised row list for all tabs: {kind, title, subtitle, cover, artist, album, artistLabel, id, count}
    function build() {
        refresh
        library.trackCount
        var rows = []
        var i
        if (tab === 0) {
            var artists = library.artists(filterText)
            for (i = 0; i < artists.length; ++i) {
                rows.push({
                    kind: 0, title: artists[i].label, cover: artists[i].cover, artist: artists[i].name,
                    subtitle: qsTr("%n album(s)", "", artists[i].albums) + " · " + qsTr("%n track(s)", "", artists[i].tracks)
                })
            }
        } else if (tab === 1) {
            var albums = library.allAlbums(filterText)
            for (i = 0; i < albums.length; ++i) {
                rows.push({
                    kind: 1, title: albums[i].label, cover: albums[i].cover, artist: albums[i].artist, album: albums[i].name,
                    artistLabel: albums[i].artistLabel,
                    subtitle: albums[i].artistLabel + " · " + qsTr("%n track(s)", "", albums[i].tracks)
                })
            }
        } else {
            var lists = library.playlists()
            for (i = 0; i < lists.length; ++i) {
                rows.push({ kind: 2, title: lists[i].name, id: lists[i].id, count: lists[i].count, cover: "",
                            subtitle: qsTr("%n track(s)", "", lists[i].count) })
            }
        }
        return rows
    }
    property var rows: build()

    function itemsFor(row) {
        if (row.kind === 0) return library.artistItems(row.artist)
        if (row.kind === 1) return library.albumItems(row.artist, row.album)
        return window.playlistItems(row.id, false)
    }
    function countText() {
        var n = rows.length
        if (tab === 0) return qsTr("%n artist(s)", "", n)
        if (tab === 1) return qsTr("%n album(s)", "", n)
        return qsTr("%n playlist(s)", "", n)
    }
    function newPlaylist() {
        var dialog = pageStack.push(Qt.resolvedUrl("NewPlaylistDialog.qml"))
        dialog.accepted.connect(function() { library.createPlaylist(dialog.name) })
    }

    Connections {
        target: library
        onPlaylistsChanged: page.refresh++
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: miniPlayer.height
        clip: true
        model: page.rows

        PullDownMenu {
            MenuItem {
                text: qsTr("Settings")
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
            MenuItem {
                visible: page.tab === 2
                text: qsTr("New playlist")
                onClicked: page.newPlaylist()
            }
        }

        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Library")
                description: library.scanning ? qsTr("Scanning sources…")
                             : qsTr("%1 tracks · %2 sources").arg(library.trackCount).arg(library.sourceCount)
                BusyIndicator {
                    anchors {
                        left: parent.left
                        leftMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    size: BusyIndicatorSize.Small
                    running: library.scanning
                }
            }
            Label {
                visible: library.hideDuplicates
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                horizontalAlignment: Text.AlignRight
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                text: qsTr("%n duplicate(s) hidden", "", library.duplicatesHidden)
            }
            SearchField {
                visible: page.tab !== 2
                width: parent.width
                height: visible ? implicitHeight : 0
                placeholderText: qsTr("Artist, album or track")
                inputMethodHints: Qt.ImhNoPredictiveText
                onTextChanged: page.filterText = text
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            Row {
                width: parent.width
                Repeater {
                    model: [qsTr("Artists"), qsTr("Albums"), qsTr("Playlists")]
                    delegate: BackgroundItem {
                        width: list.width / 3
                        height: Theme.itemSizeSmall
                        onClicked: page.tab = index
                        Label {
                            anchors.centerIn: parent
                            text: modelData
                            color: index === page.tab ? Theme.highlightColor : Theme.primaryColor
                        }
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: Theme.paddingSmall / 2
                            color: Theme.highlightColor
                            visible: index === page.tab
                        }
                    }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                height: implicitHeight + Theme.paddingSmall
                wrapMode: Text.Wrap
                verticalAlignment: Text.AlignVCenter
                color: Theme.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                textFormat: Text.PlainText
                text: page.countText()
                      + (page.filterText !== "" && page.tab !== 2 ? " · " + qsTr("matching “%1”").arg(page.filterText) : "")
                      + (library.unavailableFolders ? "\n" + qsTr("Unavailable folders: %1").arg(library.unavailableFolders) : "")
            }
        }

        ViewPlaceholder {
            enabled: !library.scanning && list.count === 0
            text: page.tab === 2 ? qsTr("No playlists yet")
                  : library.trackCount > 0 ? qsTr("Nothing matches")
                  : library.sourceCount ? qsTr("No supported music files found") : qsTr("No music sources yet")
            hintText: page.tab === 2 ? qsTr("Pull down to create one")
                      : library.trackCount > 0 ? "" : qsTr("Pull down and open Sources")
        }

        delegate: ListItem {
            id: item
            width: list.width
            contentHeight: Theme.itemSizeLarge
            onClicked: {
                if (modelData.kind === 0)
                    pageStack.push(Qt.resolvedUrl("AlbumsPage.qml"), { artist: modelData.artist, artistLabel: modelData.title })
                else if (modelData.kind === 1)
                    pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                        artist: modelData.artist, album: modelData.album, albumLabel: modelData.title, artistLabel: modelData.artistLabel
                    })
                else
                    pageStack.push(Qt.resolvedUrl("PlaylistPage.qml"), { playlistId: modelData.id })
            }
            menu: Component {
                MediaMenu {
                    provider: function() { return page.itemsFor(modelData) }
                }
            }
            AlbumCover {
                id: thumb
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeMedium
                source: modelData.cover
                label: modelData.title
                visible: modelData.kind !== 2
            }
            Icon {
                x: Theme.horizontalPageMargin + (Theme.itemSizeMedium - width) / 2
                anchors.verticalCenter: parent.verticalCenter
                source: "image://theme/icon-m-media-playlists"
                visible: modelData.kind === 2
            }
            Column {
                anchors {
                    left: thumb.right
                    leftMargin: Theme.paddingMedium
                    right: parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    textFormat: Text.PlainText
                    color: item.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: modelData.title
                }
                Label {
                    width: parent.width
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    truncationMode: TruncationMode.Fade
                    textFormat: Text.PlainText
                    text: modelData.subtitle
                }
            }
        }
        VerticalScrollDecorator {}
    }
    MiniPlayer { id: miniPlayer }
}
