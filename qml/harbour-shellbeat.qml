import QtQuick 2.0
import QtMultimedia 5.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: app

    // Current track. Queue items are track references {source, path, title, artist}; they survive rescans.
    property string playingTitle
    property var nowPlaying: ({})
    property int queueIndex: -1
    property bool shuffle: false
    property int repeatMode: 0 // 0 off, 1 all, 2 one
    property bool playbackFailed: false
    readonly property bool showPlaybackError: playbackFailed || playbackErrorNotice.running
    property bool sourceLoaded: false  // false after a restart until the user presses play
    property int restoredPosition: 0
    property int pendingSeek: -1
    property bool restored: false
    readonly property var queueModel: queueData
    readonly property int queueCount: queueData.count
    readonly property bool hasTrack: queueIndex >= 0 && queueIndex < queueData.count
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    readonly property int position: sourceLoaded ? player.position : restoredPosition
    readonly property int duration: (sourceLoaded && player.duration > 0) ? player.duration : (nowPlaying.duration || 0) * 1000
    readonly property bool seekable: !sourceLoaded || player.seekable
    readonly property bool hasNext: queueCount > 0 && (repeatMode !== 0 || queueIndex + 1 < queueCount)
    readonly property bool hasPrevious: queueCount > 0

    cover: Component { CoverPage { window: app } }
    initialPage: Component { LibraryPage {} }

    ListModel { id: queueData }

    function formatTime(milliseconds) {
        var seconds = Math.max(0, Math.floor(milliseconds / 1000))
        var minutes = Math.floor(seconds / 60)
        var rest = seconds % 60
        return minutes + ":" + (rest < 10 ? "0" : "") + rest
    }

    // ---- queue helpers
    function toRef(item) {
        return { source: item.source || "", path: item.path, title: item.title || "", artist: item.artist || "", orig: item.orig || 0 }
    }
    function queueArray() {
        var result = []
        for (var i = 0; i < queueData.count; ++i) result.push(queueData.get(i))
        return result
    }
    function isCurrent(source, path) {
        var current = nowPlaying // re-evaluate bindings when the current item is replaced
        if (!hasTrack || !current) return false
        var item = queueData.get(queueIndex)
        return item.source === (source || "") && item.path === path
    }
    // Track references of a playlist that are in the library (missing ones are skipped).
    function playlistItems(id, includeMissing) {
        var entries = library.playlistEntries(id)
        var result = []
        for (var i = 0; i < entries.length; ++i) {
            if (includeMissing || entries[i].available) result.push(entries[i])
        }
        return result
    }
    function fillQueue(refs) {
        queueData.clear()
        for (var i = 0; i < refs.length; ++i) queueData.append(toRef(refs[i]))
    }

    // Shuffled copy of `items` with the item at `keep` first; every item remembers its original position (orig, 1-based).
    function shuffledRefs(items, keep) {
        var perm = library.shufflePermutation(items.length, keep)
        var result = []
        for (var k = 0; k < perm.length; ++k) {
            var ref = toRef(items[perm[k]])
            ref.orig = perm[k] + 1
            result.push(ref)
        }
        return result
    }
    // items: track references, index: the one to start with. With shuffle on, the rest is shuffled.
    function playQueue(items, index) {
        if (items.length === 0) return
        var refs = items
        if (shuffle) {
            refs = shuffledRefs(items, index)
            index = 0
        }
        fillQueue(refs)
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }
    function playShuffled(items) {
        if (items.length === 0) return
        shuffle = true
        playQueue(items, Math.floor(Math.random() * items.length))
    }
    function playNext(items) {
        if (items.length === 0) return
        if (!hasTrack) { addToQueue(items); return }
        for (var i = 0; i < items.length; ++i) queueData.insert(queueIndex + 1 + i, toRef(items[i]))
        saveSoon()
    }
    function addToQueue(items) {
        if (items.length === 0) return
        var wasEmpty = queueData.count === 0
        for (var i = 0; i < items.length; ++i) queueData.append(toRef(items[i]))
        if (wasEmpty) {
            queueIndex = 0
            prepareCurrent(0)
        }
        saveSoon()
    }
    // Turning shuffle on keeps the playing track first and shuffles the rest; turning it off restores the original order.
    function setShuffle(on) {
        if (on === shuffle) return
        shuffle = on
        if (queueCount > 1 && hasTrack) {
            var items = queueArray()
            var current = queueIndex
            var refs = []
            var k
            if (on) {
                refs = shuffledRefs(items, current)
                queueIndex = 0
            } else {
                var positions = []
                for (k = 0; k < items.length; ++k) positions.push(items[k].orig)
                var perm = library.unshufflePermutation(positions)
                for (k = 0; k < perm.length; ++k) {
                    var ref = toRef(items[perm[k]])
                    ref.orig = 0
                    refs.push(ref)
                    if (perm[k] === current) queueIndex = k
                }
            }
            fillQueue(refs)
        }
        saveSoon()
    }
    function cycleRepeat() { repeatMode = (repeatMode + 1) % 3; saveSoon() }
    function removeAt(index) {
        if (index < 0 || index >= queueData.count) return
        var wasCurrent = index === queueIndex
        var wasPlaying = playing
        queueData.remove(index)
        if (queueData.count === 0) { clearQueue(); return }
        if (index < queueIndex) {
            queueIndex = queueIndex - 1
        } else if (wasCurrent) {
            if (queueIndex >= queueData.count) queueIndex = 0
            if (wasPlaying) startCurrent(true, 0)
            else { player.stop(); prepareCurrent(0) }
        }
        saveSoon()
    }
    function moveItem(from, to) {
        if (from === to || from < 0 || to < 0 || from >= queueData.count || to >= queueData.count) return
        queueData.move(from, to, 1)
        if (from === queueIndex) queueIndex = to
        else if (from < queueIndex && to >= queueIndex) queueIndex = queueIndex - 1
        else if (from > queueIndex && to <= queueIndex) queueIndex = queueIndex + 1
        saveSoon()
    }
    function clearQueue() {
        skipFailedTrack.stop()
        playbackErrorNotice.stop()
        sourceLoaded = false
        player.stop()
        queueData.clear()
        queueIndex = -1
        nowPlaying = ({})
        playingTitle = ""
        restoredPosition = 0
        playbackFailed = false
        saveSoon()
    }
    function jumpTo(index) {
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }

    // ---- playback
    function infoOf(item) {
        var info = library.infoFor(item.source, item.path)
        if (!info.title) info = { title: item.title || item.path, artistLabel: item.artist, albumLabel: "", cover: "", duration: 0, missing: true }
        return info
    }
    // Shows the current queue item without touching the player (nothing is loaded or streamed yet).
    function prepareCurrent(position) {
        skipFailedTrack.stop()
        if (!hasTrack) return
        nowPlaying = infoOf(queueData.get(queueIndex))
        playingTitle = nowPlaying.title
        playbackFailed = false
        sourceLoaded = false
        restoredPosition = position
    }
    function startCurrent(autoPlay, seekMs) {
        skipFailedTrack.stop()
        if (!hasTrack) return
        sourceLoaded = false
        var item = queueData.get(queueIndex)
        if (!library.isAvailable(item.source, item.path)) {
            var skip = library.advance(queueArray(), queueIndex, 1, repeatMode, true)
            if (skip < 0) {
                player.stop()
                prepareCurrent(0)
                playbackFailed = true
                return
            }
            queueIndex = skip
            item = queueData.get(queueIndex)
        }
        player.stop()
        playbackFailed = false
        nowPlaying = infoOf(item)
        playingTitle = nowPlaying.title
        pendingSeek = seekMs > 0 ? seekMs : -1
        var url = library.urlFor(item.source, item.path)
        if (!url.toString()) { failPlayback(); return }
        sourceLoaded = true
        player.source = url
        if (playbackFailed) return
        if (autoPlay) player.play()
        else player.pause()
    }
    function failPlayback() {
        if (!hasTrack || playbackFailed) return
        sourceLoaded = false
        restoredPosition = 0
        pendingSeek = -1
        playbackFailed = true
        playbackErrorNotice.restart()
        skipFailedTrack.restart()
    }
    function advanceAfterFailure() {
        if (!hasTrack || !playbackFailed) return
        player.stop()
        player.source = ""
        // Don't wrap or repeat a failed file, even with Repeat enabled.
        var index = library.advance(queueArray(), queueIndex, 1, 0, true)
        if (index >= 0) {
            queueIndex = index
            startCurrent(true, 0)
        }
        saveSoon()
    }
    function next() {
        var index = library.advance(queueArray(), queueIndex, 1, repeatMode, true)
        if (index < 0) return
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }
    function previous() {
        if (position > 3000 || queueCount === 0) { seek(0); return }
        var index = library.advance(queueArray(), queueIndex, -1, repeatMode, true)
        if (index < 0) { seek(0); return }
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }
    function seek(milliseconds) {
        if (!sourceLoaded) restoredPosition = milliseconds
        else player.seek(milliseconds)
    }
    function togglePlayback() {
        if (!hasTrack) return
        if (!sourceLoaded) startCurrent(true, restoredPosition)
        else if (playing) player.pause()
        else player.play()
    }
    function trackEnded() {
        var index = library.advance(queueArray(), queueIndex, 1, repeatMode, false)
        if (index < 0) { saveNow(); return }
        queueIndex = index
        startCurrent(true, 0) // index may equal the current one: the track repeats
        saveSoon()
    }

    // ---- persistence: queue, current index and position are restored paused after a restart
    function saveNow() {
        if (!restored) return
        library.saveQueue(queueArray(), queueIndex, position, shuffle, repeatMode)
    }
    function saveSoon() { saveTimer.restart() }
    function tryRestore() {
        if (restored || library.scanning) return
        restored = true
        var saved = library.loadQueue()
        if (saved.items.length === 0) return
        fillQueue(saved.items)
        shuffle = saved.shuffle
        repeatMode = saved.repeat
        queueIndex = saved.index
        prepareCurrent(saved.position)
    }

    // Change the source outside the backend error callback.
    Timer { id: skipFailedTrack; interval: 0; onTriggered: app.advanceAfterFailure() }
    Timer { id: playbackErrorNotice; interval: 3000 }
    Timer { id: saveTimer; interval: 1000; onTriggered: app.saveNow() }
    Timer { interval: 15000; repeat: true; running: app.playing; onTriggered: app.saveNow() }
    Connections {
        target: library
        onScanChanged: {
            app.tryRestore()
            if (!library.scanning && app.hasTrack)
                app.nowPlaying = app.infoOf(queueData.get(app.queueIndex))
        }
    }
    Connections {
        target: Qt.application
        onStateChanged: if (Qt.application.state !== Qt.ApplicationActive) app.saveNow()
    }
    onPlayingChanged: saveNow()
    Component.onCompleted: tryRestore()

    MediaPlayer {
        id: player
        onError: if (app.sourceLoaded) app.failPlayback()
        onStatusChanged: {
            if (!app.sourceLoaded) return
            if (status === MediaPlayer.EndOfMedia) {
                app.trackEnded()
            } else if (app.pendingSeek > 0 && (status === MediaPlayer.Loaded || status === MediaPlayer.Buffered || status === MediaPlayer.Buffering)) {
                var target = app.pendingSeek
                app.pendingSeek = -1
                player.seek(target)
            }
        }
    }
}
