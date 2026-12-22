import QtQuick 2.0
import Sailfish.Silica 1.0

// Now playing: large cover, title, artist · album, seek slider with elapsed and total time, transport with shuffle and repeat.
Page {
    id: page
    readonly property var window: __silica_applicationwindow_instance
    readonly property var info: window.nowPlaying
    readonly property real playbackInfoSpace: playbackInfoBox.visible ? Theme.paddingMedium + playbackInfoBox.height : 0
    readonly property real portraitArtworkHeight: height - header.height - details.height - transport.height
                                                   - playbackInfoSpace - Theme.paddingMedium - 3 * Theme.paddingLarge
    readonly property real coverSize: isPortrait
        ? Math.min(width - 2 * Theme.horizontalPageMargin, Math.max(height * 0.30, portraitArtworkHeight))
        : Math.min(Math.max(Theme.itemSizeHuge, height - 2 * Theme.paddingLarge), width * 0.4)
    // "Show lyrics" on a track without lyrics shows the empty state in place of the cover until the track changes.
    property bool emptyLyricsShown: false
    // The bitrate being played, from the library (the average for VBR): the original file's, also when Data saver keeps the
    // original because it is already small. A Data saver transcode names its target bitrate in its own label.
    readonly property string bitrateText: {
        var kbps = Math.round((info.bitrate || 0) / 1000)
        if (window.transcodeKbps > 0 || kbps <= 0) return ""
        return qsTr("%1 kbps").arg(Number(kbps).toLocaleString(Qt.locale(), "f", 0))
    }
    readonly property real artworkInset: isPortrait ? Math.max(0, portraitArtworkHeight - coverSize) / 2 : 0

    Connections {
        target: window
        onNowPlayingChanged: page.emptyLyricsShown = false
    }

    SilicaFlickable {
        objectName: "playerFlickable"
        anchors.fill: parent
        contentHeight: content.height
        PullDownMenu {
            DownloadTrackMenuItem {
                trackSource: info.trackSource || ""
                trackPath: info.trackPath || ""
            }
            MenuItem {
                visible: library.onlineTabs
                text: qsTr("Find guitar or bass tabs…")
                onClicked: pageStack.push(Qt.resolvedUrl("WebSearchDialog.qml"), {
                    heading: qsTr("Find tabs"),
                    provider: "Songsterr",
                    baseUrl: "https://www.songsterr.com/?pattern=",
                    baseQuery: ((info.artist || "") + " " + (info.title || "")).trim(),
                    instrumentChoice: true
                })
            }
            MenuItem {
                text: qsTr("Go to album")
                enabled: !!info.albumKey
                onClicked: pageStack.push(Qt.resolvedUrl("TracksPage.qml"), {
                    albumKey: info.albumKey, albumLabel: info.albumLabel, artistLabel: info.albumArtistLabel
                })
            }
            MenuItem {
                text: qsTr("Show queue")
                onClicked: pageStack.push(Qt.resolvedUrl("QueuePage.qml"))
            }
        }

        Item {
            id: content
            width: parent.width
            height: Math.max(page.height, Math.max(transport.y + transport.height + page.playbackInfoSpace, artworkArea.y + artworkArea.height) + Theme.paddingLarge)

            PageHeader {
                id: header
                visible: page.isPortrait
                title: qsTr("Now playing")
            }
            Item {
                id: artworkArea
                x: page.isPortrait ? (parent.width - width) / 2 : Theme.horizontalPageMargin
                y: page.isPortrait ? header.height + Theme.paddingMedium + page.artworkInset : Theme.paddingLarge
                width: page.coverSize
                height: width
                AlbumCover {
                    anchors.fill: parent
                    visible: !lyrics.visible
                    source: info.cover || ""
                    MouseArea {
                        anchors.fill: parent
                        enabled: !!lyrics.result.found
                        onClicked: library.nowPlayingLyrics = true
                    }
                }
                LyricsView {
                    id: lyrics
                    objectName: "playerLyrics"
                    anchors.fill: parent
                    requested: page.status === PageStatus.Active
                    visible: (library.nowPlayingLyrics && !!result.found) || page.emptyLyricsShown
                    centerLyrics: true
                    tapEnabled: true
                    onTapped: {
                        library.nowPlayingLyrics = false
                        page.emptyLyricsShown = false
                    }
                    BusyIndicator {
                        anchors.centerIn: parent
                        size: BusyIndicatorSize.Large
                        running: lyrics.visible && lyrics.loading
                    }
                    ViewPlaceholder {
                        enabled: lyrics.visible && !lyrics.loading && !lyrics.result.found
                        text: qsTr("No lyrics found")
                        hintText: library.onlineLyrics ? qsTr("Nothing embedded, no .lrc or .txt next to the file, and nothing online")
                                                       : qsTr("Looked in the file tags and next to the file. Online lookup is off in Settings.")
                    }
                }
            }
            Column {
                id: details
                x: page.isPortrait ? 0 : artworkArea.x + artworkArea.width + Theme.paddingLarge
                y: page.isPortrait ? artworkArea.y + artworkArea.height + Theme.paddingLarge + page.artworkInset : Theme.paddingLarge
                width: page.isPortrait ? parent.width : parent.width - x
                spacing: Theme.paddingSmall

                Label {
                    visible: lyrics.visible && !!lyrics.sourceText
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    wrapMode: Text.Wrap
                    text: lyrics.sourceText
                }
                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: lyrics.visible ? qsTr("Show cover") : qsTr("Show lyrics")
                    onClicked: {
                        if (lyrics.result.found) library.nowPlayingLyrics = !library.nowPlayingLyrics
                        else page.emptyLyricsShown = !page.emptyLyricsShown
                    }
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: Theme.fontSizeLarge
                    color: Theme.highlightColor
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    textFormat: Text.PlainText
                    text: window.showPlaybackError ? qsTr("Can't play this file") : (info.title || "")
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.secondaryColor
                    truncationMode: TruncationMode.Fade
                    textFormat: Text.PlainText
                    text: (info.artistLabel || "") + (info.albumLabel ? " · " + info.albumLabel : "")
                }
            }
            Column {
                id: transport
                objectName: "transport"
                x: details.x
                y: details.y + details.height + (page.isPortrait ? Theme.paddingLarge : Theme.paddingSmall)
                width: details.width
                spacing: Theme.paddingSmall

                Slider {
                    id: positionSlider
                    width: parent.width
                    enabled: window.seekable && window.duration > 0
                    minimumValue: 0
                    maximumValue: Math.max(1, window.duration)
                    handleVisible: enabled
                    valueText: ""
                    Binding {
                        target: positionSlider
                        property: "value"
                        value: Math.min(window.position, positionSlider.maximumValue)
                        when: !positionSlider.down
                    }
                    onDownChanged: if (!down) window.seek(value)
                }
                Item {
                    width: parent.width
                    height: elapsed.height
                    Label {
                        id: elapsed
                        x: Theme.horizontalPageMargin
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        text: window.formatTime(positionSlider.down ? positionSlider.value : window.position)
                    }
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: window.buffering
                        color: Theme.highlightColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        text: window.bufferingText
                    }
                    Label {
                        anchors {
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                        }
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        text: window.formatTime(window.duration)
                    }
                }
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: Theme.paddingSmall
                    IconButton {
                        anchors.verticalCenter: parent.verticalCenter
                        icon.source: "image://theme/icon-m-shuffle"
                        icon.color: window.shuffle ? Theme.highlightColor : Theme.primaryColor
                        opacity: window.shuffle ? 1.0 : Theme.opacityHigh
                        onClicked: window.setShuffle(!window.shuffle)
                    }
                    IconButton {
                        anchors.verticalCenter: parent.verticalCenter
                        icon.source: "image://theme/icon-m-previous"
                        enabled: window.hasPrevious
                        onClicked: window.previous()
                    }
                    IconButton {
                        anchors.verticalCenter: parent.verticalCenter
                        enabled: !window.playbackFailed
                        icon.source: window.playing ? "image://theme/icon-l-pause" : "image://theme/icon-l-play"
                        onClicked: window.togglePlayback()
                    }
                    IconButton {
                        anchors.verticalCenter: parent.verticalCenter
                        icon.source: "image://theme/icon-m-next"
                        enabled: window.hasNext
                        onClicked: window.next()
                    }
                    IconButton {
                        anchors.verticalCenter: parent.verticalCenter
                        icon.source: window.repeatMode === 2 ? "image://theme/icon-m-repeat-single" : "image://theme/icon-m-repeat"
                        icon.color: window.repeatMode !== 0 ? Theme.highlightColor : Theme.primaryColor
                        opacity: window.repeatMode !== 0 ? 1.0 : Theme.opacityHigh
                        onClicked: window.cycleRepeat()
                    }
                }
            }
            Item {
                id: playbackInfoBox
                objectName: "playbackInfoBox"
                x: transport.x + Theme.horizontalPageMargin
                y: transport.y + transport.height + Theme.paddingMedium
                width: transport.width - 2 * Theme.horizontalPageMargin
                height: visible ? playbackInfo.height + 2 * Theme.paddingMedium : 0
                visible: !!info.source || playbackInfoDetails.text !== ""
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.paddingSmall
                    color: Theme.rgba(Theme.highlightBackgroundColor, Theme.opacityFaint)
                }
                Column {
                    id: playbackInfo
                    objectName: "playbackInfo"
                    x: Theme.paddingMedium
                    y: Theme.paddingMedium
                    width: parent.width - 2 * x
                    spacing: Theme.paddingSmall
                    Label {
                        width: parent.width
                        visible: text !== ""
                        color: Theme.highlightColor
                        font.pixelSize: Theme.fontSizeSmall
                        truncationMode: TruncationMode.Fade
                        textFormat: Text.PlainText
                        text: info.source || ""
                    }
                    Label {
                        id: playbackInfoDetails
                        objectName: "playbackInfoDetails"
                        width: parent.width
                        visible: text !== ""
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeExtraSmall
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: [window.transcodeLabel || info.format || "",
                               page.bitrateText,
                               window.shuffle ? qsTr("Shuffle") : "",
                               window.repeatMode === 1 ? qsTr("Repeat all") : window.repeatMode === 2 ? qsTr("Repeat one") : ""]
                              .filter(function(label) { return label !== "" }).join(" · ")
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
