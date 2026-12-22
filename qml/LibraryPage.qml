import QtQuick 2.0
import Sailfish.Silica 1.0

// Library: Artists, Albums and Playlists tabs with search, docked mini player.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    property int tab: 0 // 0 artists, 1 albums, 2 playlists
    property string filterText
    property int refresh: 0
    onStatusChanged: if (status === PageStatus.Deactivating) search.focus = false
    onTabChanged: if (tab === 2) search.focus = false

    property var rows: {
        if (tab === 2) {
            refresh
            return library.playlists()
        }
        library.trackCount // refresh even when the new index has the same number of tracks
        return tab === 0 ? library.artists(filterText) : library.allAlbums(filterText)
    }

    function itemsFor(row) {
        if (tab === 0) return library.artistItems(row.name)
        if (tab === 1) return library.albumItems(row.albumKey)
        return window.playlistItems(row.id, false)
    }
    // An artist with a single album opens that album directly; the artist page would only list it.
    function openArtist(row) {
        var albums = library.albums(row.name)
        if (albums.length === 1)
            pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                albumKey: albums[0].albumKey, albumLabel: albums[0].label, artistLabel: albums[0].artistLabel
            })
        else
            pageStack.push(Qt.resolvedUrl("AlbumsPage.qml"), { artist: row.name, artistLabel: row.label })
    }
    function openAlbum(row) {
        pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
            albumKey: row.albumKey, albumLabel: row.label, artistLabel: row.artistLabel
        })
    }
    // Tapping the tab that is already open scrolls its list back to the top.
    function selectTab(index) {
        if (index === tab) list.positionViewAtBeginning()
        else tab = index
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
        onSourcesChanged: page.refresh++
    }

    // The pull-down menu belongs to a page-level flickable that never scrolls, so it opens above the tabs and the search
    // field wherever the list is scrolled to. The tabs, the search field and the list are its children.
    SilicaFlickable {
        id: outer
        objectName: "libraryOuter"
        anchors.fill: parent
        contentHeight: height
        quickScroll: false

        PullDownMenu {
            objectName: "libraryMenu"
            MenuItem {
                visible: !selection.active && !!library.downloadFileName
                text: qsTr("Track download status")
                onClicked: pageStack.push(Qt.resolvedUrl("DownloadTrackPage.qml"), { started: true, statusOnly: true })
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Settings")
                onClicked: pageStack.push(Qt.resolvedUrl("PlaybackPreferences.qml"))
            }
            MenuItem {
                visible: !selection.active
                text: qsTr("Sources")
                onClicked: pageStack.push(Qt.resolvedUrl("SourcesPage.qml"))
            }
            MenuItem {
                visible: !selection.active && page.tab === 2
                text: qsTr("New playlist")
                onClicked: page.newPlaylist()
            }
            MenuItem {
                visible: !selection.active && page.tab !== 2 && page.rows.length > 0
                text: selection.startText
                onClicked: selection.active = true
            }
        }

        // Qt Quick recreates a ListView header on model replacement. Keep the editor outside it.
        Column {
            id: browseHeader
            objectName: "libraryBrowseHeader"
            width: page.width
            PageHeader {
                title: qsTr("Library")
                description: library.indexingScan ? qsTr("Updating library…")
                             : library.scanning ? qsTr("Scanning sources…")
                             : qsTr("%1 tracks · %2 sources").arg(library.trackCount).arg(library.activeSourceCount)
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
            SearchField {
                id: search
                objectName: "librarySearch"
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
                        width: browseHeader.width / 3
                        height: Theme.itemSizeSmall
                        onClicked: page.selectTab(index)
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

        SilicaListView {
            id: list
        objectName: "libraryList"
            anchors {
                top: browseHeader.bottom
                left: parent.left
                right: parent.right
                bottom: parent.bottom
            }
            anchors.bottomMargin: miniPlayer.height + selection.height
            clip: true
            quickScroll: true
            model: page.rows

            ViewPlaceholder {
                enabled: !library.scanning && list.count === 0
                text: page.tab === 2 ? qsTr("No playlists yet")
                      : library.trackCount > 0 ? qsTr("Nothing matches")
                      : library.activeSourceCount ? qsTr("No supported music files found")
                      : library.sourceCount ? qsTr("All sources are switched off") : qsTr("No music sources yet")
                hintText: page.tab === 2 ? qsTr("Pull down to create one")
                          : library.trackCount > 0 ? "" : qsTr("Pull down and open Sources")
            }

            delegate: ListItem {
                id: item
                width: list.width
                contentHeight: Theme.itemSizeLarge
                onClicked: {
                    if (selection.active)
                        selection.toggle(index)
                    else if (page.tab === 0)
                        page.openArtist(modelData)
                    else if (page.tab === 1)
                        page.openAlbum(modelData)
                    else
                        pageStack.push(Qt.resolvedUrl("PlaylistPage.qml"), { playlistId: modelData.id })
                }
                menu: selection.active ? null : mediaMenu
                Component {
                    id: mediaMenu
                    MediaMenu {
                        provider: function() { return page.itemsFor(modelData) }
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    visible: selection.contains(index)
                    color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityLow)
                }
                AlbumCover {
                    id: thumb
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.itemSizeMedium - Theme.paddingSmall
                    source: page.tab === 2 ? "" : modelData.cover
                    visible: page.tab !== 2
                }
                Icon {
                    x: thumb.x + (thumb.width - width) / 2
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-m-media-playlists"
                    visible: page.tab === 2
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
                        text: page.tab === 2 ? modelData.name : modelData.label
                    }
                    Label {
                        width: parent.width
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        truncationMode: TruncationMode.Fade
                        textFormat: Text.PlainText
                        text: page.tab === 0 ? qsTr("%n album(s)", "", modelData.albums) + " · " + qsTr("%n track(s)", "", modelData.tracks)
                              : page.tab === 1 ? modelData.artistLabel + " · " + (modelData.year > 0 ? modelData.year : qsTr("%n track(s)", "", modelData.tracks))
                              : qsTr("%n track(s)", "", modelData.count)
                    }
                }
            }
            VerticalScrollDecorator {}
        }
    }
    PlaylistSelection {
        id: selection
        anchors.bottom: miniPlayer.top
        rows: page.rows
        itemsForRow: page.itemsFor
        onAddRequested: pageStack.push(Qt.resolvedUrl("AddToPlaylistPage.qml"), { items: items })
    }
    MiniPlayer { id: miniPlayer }
}
