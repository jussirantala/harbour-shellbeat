import QtQuick 2.0
import QtMultimedia 5.0
import Amber.Mpris 1.0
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
    // Data saver: the server sends an Ogg Opus stream that cannot seek, so a seek restarts it at a new start time.
    property int transcodeKbps: 0     // 0: the original file is playing
    property string transcodeLabel: ""
    property int streamOffset: 0      // start of the transcoded stream within the track, in ms
    property bool waitingForEncoder: false
    property bool restored: false
    property bool stopped: false      // Stop pressed (or the queue ended): reported as Stopped until playback starts again
    // queueModel holds every stored entry; visibleQueue only the entries the pages show (see syncVisibleQueue).
    readonly property var queueModel: queueData
    readonly property var visibleQueue: visibleQueueData
    property int queueCount: 0              // entries shown in the queue (those of switched-off sources are hidden)
    property var visibleRows: []            // stored index of each row of visibleQueue
    property var shownUids: []              // uid of each row of visibleQueue
    property int lastVisibleRow: -1         // stored index of the last shown entry
    property int offEntryCount: 0           // stored entries whose source is switched off
    property int uidCounter: 0
    readonly property bool hasTrack: queueIndex >= 0 && queueIndex < queueData.count
    // Remote tracks: the player is paused while the read-ahead refills (see pollBuffer); the app still counts as playing.
    property bool buffering: false
    property real bufferProgress: 0   // 0..1 of the reserve that resumes playback
    readonly property string bufferingText: qsTr("Buffering… %1 %").arg(Math.round(bufferProgress * 100))
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState || buffering
    readonly property int position: sourceLoaded ? streamOffset + player.position : restoredPosition
    // Qt can report only the first segment's duration for indexed local M4A.
    readonly property int duration: nowPlaying.indexedDurationMs ||
                                    ((sourceLoaded && transcodeKbps === 0 && player.duration > 0) ? player.duration : (nowPlaying.duration || 0) * 1000)
    readonly property bool seekable: !sourceLoaded || transcodeKbps > 0 || player.seekable
    readonly property bool hasNext: hasTrack && queueCount > 0 && (repeatMode !== 0 || lastVisibleRow > queueIndex)
    readonly property bool hasPrevious: hasTrack && queueCount > 0

    cover: Component { CoverPage { window: app } }
    initialPage: Component { LibraryPage {} }

    ListModel { id: queueData }
    ListModel { id: visibleQueueData }

    function formatTime(milliseconds) {
        var seconds = Math.max(0, Math.floor(milliseconds / 1000))
        var minutes = Math.floor(seconds / 60)
        var rest = seconds % 60
        return minutes + ":" + (rest < 10 ? "0" : "") + rest
    }

    // ---- queue helpers
    // uid identifies a stored entry for as long as it is in the queue (the shown rows are matched to the stored ones by it).
    function newUid() { uidCounter = uidCounter + 1; return uidCounter }
    function toRef(item) {
        return { source: item.source || "", path: item.path, title: item.title || "", artist: item.artist || "", orig: item.orig || 0,
                 uid: item.uid || newUid() }
    }
    // Plain objects: ListModel items passed to C++ arrive as empty maps (advance() and saveQueue() would see no paths).
    // The array is cached until the list changes (every change goes through queueChanged()), so next() and the periodic
    // save do not rebuild thousands of objects.
    property var queueArrayCache: null
    property int queueRevision: 0
    property int savedRevision: -1
    property int savedCount: -1
    function queueChanged() { queueArrayCache = null; ++queueRevision; syncVisibleQueue() }
    function queueArray() {
        if (queueArrayCache !== null) return queueArrayCache
        var result = []
        for (var i = 0; i < queueData.count; ++i) result.push(toRef(queueData.get(i)))
        queueArrayCache = result
        return result
    }
    // Key of the playing queue item as a plain string, set together with nowPlaying. List delegates compare against it
    // instead of reading queueData items: a delegate binding that watches a ListModel item crashes Qt 5.6
    // ("pure virtual method called") when its page is popped.
    property string currentKey: ""
    function keyOf(item) { return (item.source || "") + "\n" + item.path }
    function isCurrent(source, path) {
        return currentKey !== "" && currentKey === (source || "") + "\n" + path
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
    // Every track of the library as track references (used by the cover's idle action).
    function allLibraryItems() {
        return library.allItems()
    }
    // One append call with an array; a model that notifies per item is what froze the UI on big libraries.
    function refsOf(items) {
        var result = new Array(items.length)
        for (var i = 0; i < items.length; ++i) result[i] = toRef(items[i])
        return result
    }
    function fillQueue(refs) {
        queueData.clear()
        if (refs.length > 0) queueData.append(refsOf(refs))
        queueChanged()
    }

    // ---- entries of switched-off sources
    // They stay in the stored queue (queueData) but are not shown: visibleQueue lists the other entries, and visibleRows maps
    // each shown row to its stored index. The playing track stays shown while it plays, even if its source was just switched off.
    function visibleRef(ref) {
        return { uid: ref.uid, source: ref.source, path: ref.path, title: ref.title, artist: ref.artist }
    }
    function storedRow(row) { return row >= 0 && row < visibleRows.length ? visibleRows[row] : -1 }
    function syncVisibleQueue() {
        var refs = queueArray()
        var pinned = hasTrack && (playing || advanceAtEnd.running) ? queueIndex : -1
        var rows = []
        var uids = []
        var off = 0
        var i
        for (i = 0; i < refs.length; ++i) {
            var hidden = library.isSwitchedOff(refs[i].source, refs[i].path)
            if (hidden) ++off
            if (hidden && i !== pinned) continue
            rows.push(i)
            uids.push(refs[i].uid)
        }
        offEntryCount = off
        applyVisibleRows(refs, rows, uids)
        visibleRows = rows
        lastVisibleRow = rows.length > 0 ? rows[rows.length - 1] : -1
        queueCount = rows.length
    }
    // Brings visibleQueue to the wanted rows with as few model changes as possible (the list keeps its scroll position).
    function applyVisibleRows(refs, rows, uids) {
        var shown = shownUids.slice()
        var wanted = {}
        var k
        for (k = 0; k < uids.length; ++k) wanted[uids[k]] = true
        var kept = 0
        for (k = 0; k < shown.length; ++k) kept += wanted[shown[k]] === true ? 1 : 0
        if (shown.length === 0 || (shown.length - kept) + (uids.length - kept) > 64) {
            visibleQueueData.clear()
            if (rows.length > 0) {
                var items = new Array(rows.length)
                for (k = 0; k < rows.length; ++k) items[k] = visibleRef(refs[rows[k]])
                visibleQueueData.append(items)
            }
            shownUids = uids
            return
        }
        for (k = shown.length - 1; k >= 0; --k) {
            if (wanted[shown[k]] === true) continue
            visibleQueueData.remove(k)
            shown.splice(k, 1)
        }
        for (k = 0; k < uids.length; ++k) {
            if (shown[k] === uids[k]) continue
            var from = shown.indexOf(uids[k], k + 1)
            if (from >= 0) {
                visibleQueueData.move(from, k, 1)
                shown.splice(k, 0, shown.splice(from, 1)[0])
            } else {
                visibleQueueData.insert(k, visibleRef(refs[rows[k]]))
                shown.splice(k, 0, uids[k])
            }
        }
        shownUids = shown
    }
    // The queue page works with shown rows; these map them to stored entries.
    function jumpToVisible(row) { var index = storedRow(row); if (index >= 0) jumpTo(index) }
    function removeVisible(row) { var index = storedRow(row); if (index >= 0) removeAt(index) }
    function moveVisible(from, to) {
        var source = storedRow(from)
        var target = storedRow(to)
        if (source >= 0 && target >= 0) moveItem(source, target)
    }
    function playNextVisible(row) {
        var index = storedRow(row)
        if (index >= 0 && hasTrack) moveItem(index, index < queueIndex ? queueIndex : queueIndex + 1)
    }
    function isSwitchedOffAt(index) {
        var item = queueData.get(index)
        return library.isSwitchedOff(item.source, item.path)
    }
    // The next entry after the current one that is available and whose source is on; -1 if there is none.
    function nextOnIndex() {
        var refs = queueArray()
        var index = queueIndex
        for (var n = 0; n < refs.length; ++n) {
            index = library.advance(refs, index, 1, repeatMode, true)
            if (index < 0 || index === queueIndex) return -1
            if (!library.isSwitchedOff(refs[index].source, refs[index].path)) return index
        }
        return -1
    }
    // The empty player (as with an empty queue) while the stored entries stay in the queue.
    function showEmptyPlayer() {
        startAfterIndex = null
        pendingQualityAsk = null
        waitingForEncoder = false
        advanceAtEnd.stop()
        skipFailedTrack.stop()
        playbackErrorNotice.stop()
        sourceLoaded = false
        player.stop()
        library.stopStreaming()
        queueIndex = -1
        nowPlaying = ({})
        currentKey = ""
        playingTitle = ""
        restoredPosition = 0
        playbackFailed = false
    }
    // A current entry that is not playing and whose source is switched off moves the selection to the next available
    // entry (nothing starts playing), or shows the empty player. A playing track plays on and is skipped afterwards.
    // With the empty player, the first available entry is selected again when one appears (a source switched on).
    function settleCurrent() {
        settleTimer.stop()
        if (queueData.count === 0 || advanceAtEnd.running || skipFailedTrack.running) return
        var i
        if (queueIndex < 0) {
            var refs = queueArray()
            for (i = 0; i < refs.length; ++i) {
                if (library.isAvailable(refs[i].source, refs[i].path) && !library.isSwitchedOff(refs[i].source, refs[i].path)) {
                    queueIndex = i
                    prepareCurrent(0)
                    saveSoon()
                    return
                }
            }
            return
        }
        if (!hasTrack || playing || !isSwitchedOffAt(queueIndex)) return
        var target = nextOnIndex()
        if (target < 0 && library.scanning) return // the index is still being built: settle again when it is complete
        if (sourceLoaded) { player.stop(); library.stopStreaming() }
        if (target < 0) {
            showEmptyPlayer()
        } else {
            queueIndex = target
            prepareCurrent(0)
        }
        saveSoon()
    }
    Timer { id: settleTimer; interval: 0; onTriggered: app.settleCurrent() }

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
        queueChanged()
        saveSoon()
    }
    function addToQueue(items) {
        if (items.length === 0) return
        var wasEmpty = queueData.count === 0
        queueData.append(refsOf(items))
        queueChanged()
        if (wasEmpty) {
            queueIndex = 0
            prepareCurrent(0)
        } else if (!hasTrack) {
            settleCurrent() // the empty player: the new entries may be the first available ones
        }
        saveSoon()
    }
    // Turning shuffle on keeps the playing track first and shuffles the rest; turning it off restores the original order.
    function setShuffle(on) {
        if (on === shuffle) return
        shuffle = on
        if (queueData.count > 1 && hasTrack) {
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
    function setRepeatMode(mode) {
        if (mode === repeatMode) return
        repeatMode = mode
        saveSoon()
    }
    function cycleRepeat() { setRepeatMode((repeatMode + 1) % 3) }
    function removeAt(index) {
        if (index < 0 || index >= queueData.count) return
        var wasCurrent = index === queueIndex
        var wasPlaying = playing
        queueData.remove(index)
        queueChanged()
        if (queueData.count === 0) { clearQueue(); return }
        if (index < queueIndex) {
            queueIndex = queueIndex - 1
        } else if (wasCurrent) {
            if (queueIndex >= queueData.count) queueIndex = 0
            if (wasPlaying) startCurrent(true, 0)
            else { player.stop(); library.stopStreaming(); prepareCurrent(0) }
        }
        saveSoon()
        settleCurrent() // the entry that moved up may belong to a switched-off source
    }
    function moveItem(from, to) {
        if (from === to || from < 0 || to < 0 || from >= queueData.count || to >= queueData.count) return
        queueData.move(from, to, 1)
        queueArrayCache = null
        if (from === queueIndex) queueIndex = to
        else if (from < queueIndex && to >= queueIndex) queueIndex = queueIndex - 1
        else if (from > queueIndex && to <= queueIndex) queueIndex = queueIndex + 1
        queueChanged()
        saveSoon()
    }
    function clearQueue() {
        showEmptyPlayer()
        queueData.clear()
        queueChanged()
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
        info.trackSource = item.source
        info.trackPath = item.path
        return info
    }
    // Shows the current queue item without touching the player (nothing is loaded or streamed yet).
    function prepareCurrent(position) {
        skipFailedTrack.stop()
        if (!hasTrack) return
        nowPlaying = infoOf(queueData.get(queueIndex))
        currentKey = keyOf(queueData.get(queueIndex))
        playingTitle = nowPlaying.title
        playbackFailed = false
        stopped = false
        sourceLoaded = false
        startAfterIndex = null
        restoredPosition = position
        transcodeKbps = 0
        transcodeLabel = ""
        streamOffset = 0
    }
    function startCurrent(autoPlay, seekMs) {
        advanceAtEnd.stop()
        skipFailedTrack.stop()
        waitingForEncoder = false
        startAfterIndex = null
        pendingQualityAsk = null
        if (!hasTrack) return
        stopped = false
        sourceLoaded = false
        var item = queueData.get(queueIndex)
        var switchedOff = library.isSwitchedOff(item.source, item.path)
        var available = library.isAvailable(item.source, item.path)
        if (!switchedOff && !available && library.scanning) {
            // The saved queue is restored before the library index is complete: wait for it instead of skipping the track.
            prepareCurrent(seekMs > 0 ? seekMs : 0)
            startAfterIndex = { autoPlay: autoPlay, seekMs: seekMs }
            return
        }
        if (switchedOff || !available) {
            var skip = nextOnIndex()
            if (skip < 0) {
                if (switchedOff) {
                    // Nothing playable is left and no file is at fault: the empty player, not an error.
                    showEmptyPlayer()
                    saveSoon()
                    return
                }
                player.stop()
                prepareCurrent(0)
                playbackFailed = true
                return
            }
            queueIndex = skip
            item = queueData.get(queueIndex)
        }
        player.stop()
        if (!item.source) library.stopStreaming() // a local track: nothing may keep downloading for the previous remote one
        playbackFailed = false
        audioReconnects = 0
        nowPlaying = infoOf(item)
        currentKey = keyOf(item)
        playingTitle = nowPlaying.title
        var plan = library.playbackPlan(item.source, item.path)
        pendingSeek = -1
        streamOffset = 0
        transcodeKbps = 0
        transcodeLabel = ""
        if (plan.mode === "check" || plan.mode === "ask") {
            // Never play the original quality in Data saver mode without the encoder check or the user's consent.
            player.source = ""
            restoredPosition = seekMs > 0 ? seekMs : 0
            if (plan.mode === "check") {
                waitingForEncoder = true
                pendingStartAutoPlay = autoPlay
                library.checkEncoder(item.source)
            } else {
                askOriginalQuality(item, plan, autoPlay, seekMs)
            }
            return
        }
        var url
        if (plan.mode === "transcode") {
            url = library.transcodedUrl(item.source, item.path, plan.kbps, seekMs / 1000)
            streamOffset = seekMs > 0 ? seekMs : 0
            transcodeKbps = plan.kbps
            transcodeLabel = plan.label
        } else {
            pendingSeek = seekMs > 0 ? seekMs : -1
            transcodeLabel = plan.label
            url = library.urlFor(item.source, item.path)
        }
        if (!url.toString()) { failPlayback(); return }
        sourceLoaded = true
        player.source = url
        if (playbackFailed) return
        if (autoPlay) player.play()
        else player.pause()
    }
    property var startAfterIndex: null // {autoPlay, seekMs}: Play was pressed while the index was still being built
    property bool pendingStartAutoPlay: false
    // The question is asked once at a time and only while the app is in the foreground: a track change in the
    // background neither raises the app nor stacks dialogs. It is asked when the user comes back.
    property bool qualityDialogOpen: false
    property var pendingQualityAsk: null
    function askOriginalQuality(item, plan, autoPlay, seekMs) {
        if (qualityDialogOpen) return
        if (Qt.application.state !== Qt.ApplicationActive) {
            pendingQualityAsk = { item: item, plan: plan, autoPlay: autoPlay, seekMs: seekMs }
            return
        }
        pendingQualityAsk = null
        qualityDialogOpen = true
        var dialog = pageStack.push(Qt.resolvedUrl("TranscodeFallbackDialog.qml"), { serverName: plan.sourceName, reason: plan.reason })
        dialog.statusChanged.connect(function () {
            if (dialog.status === PageStatus.Inactive || dialog.status === PageStatus.Deactivating) qualityDialogOpen = false
        })
        dialog.accepted.connect(function () {
            library.allowOriginal(item.source)
            if (hasTrack && queueData.get(queueIndex).source === item.source && queueData.get(queueIndex).path === item.path)
                startCurrent(autoPlay, seekMs)
        })
    }
    // The audio sink can disappear (a Bluetooth headset reconnects). The GStreamer pipeline then keeps "playing" without
    // output and never reconnects to PulseAudio, so the pipeline is rebuilt at the same position, a few times at most.
    readonly property int maxAudioReconnects: 3
    property int audioReconnects: 0
    property int stuckSeconds: 0
    property int stuckPosition: -1
    property int reconnectResumeAt: 0
    property bool reconnectResumePlaying: false
    function reconnectAudio(resumeAt, wasPlaying) {
        if (!hasTrack || !sourceLoaded || audioReconnects >= maxAudioReconnects) return false
        audioReconnects++
        stuckSeconds = 0
        resumeAt = Math.max(0, Math.floor(resumeAt))
        if (transcodeKbps > 0) {
            restartTranscodeAt(resumeAt, wasPlaying)
            return true
        }
        var item = queueData.get(queueIndex)
        var url = library.urlFor(item.source, item.path)
        if (!url.toString()) return false
        buffering = false
        player.stop() // may report a status change, which must not consume the seek of the new source
        player.source = ""
        pendingSeek = resumeAt > 0 ? resumeAt : -1
        player.source = url
        if (wasPlaying) player.play()
        else player.pause()
        return true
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
    // With no network every remote track fails at once; skipping on would run through the whole queue and lose the
    // listening position. After this many failures in a row from one source the app stays on the last track.
    readonly property int maxFailuresInRow: 5
    property int failureStreak: 0
    property string failureSource: ""
    function advanceAfterFailure() {
        if (!hasTrack || !playbackFailed) return
        var failedSource = queueData.get(queueIndex).source || ""
        failureStreak = failedSource === failureSource ? failureStreak + 1 : 1
        failureSource = failedSource
        player.stop()
        player.source = ""
        if (failureStreak >= maxFailuresInRow) {
            failureStreak = 0
            saveSoon()
            return
        }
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
        if (index < 0) { stopPlayback(); return }
        if (index === queueIndex) { restartCurrent(); return }
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }
    // The player waited for data: pause it until about ten seconds of audio are buffered, then play on.
    function pollBuffer() {
        if (!sourceLoaded || !hasTrack || !queueData.get(queueIndex).source) { buffering = false; return } // only remote tracks buffer
        var state = library.streamState()
        var progress = state.reserve > 0 ? Math.min(1, state.ahead / state.reserve) : 1
        if (!buffering) {
            if (player.playbackState !== MediaPlayer.PlayingState || !state.active || state.complete || state.ahead >= state.reserve) return
            if (!state.underrun && player.status !== MediaPlayer.Stalled) return
            bufferProgress = progress
            buffering = true
            player.pause()
        } else if (!state.active || state.complete || state.ahead >= state.reserve) {
            buffering = false
            player.play()
        } else {
            bufferProgress = progress
        }
    }
    Timer {
        interval: 400
        repeat: true
        running: app.sourceLoaded && app.playing
        onTriggered: app.pollBuffer()
    }
    onSourceLoadedChanged: if (!sourceLoaded) buffering = false
    // Next on a one-track queue with Repeat restarts from 0 (including Data saver).
    function restartCurrent() {
        advanceAtEnd.stop()
        if (!sourceLoaded) { startCurrent(true, 0); return }
        seek(0)
        player.play()
    }
    // Stop: playback ends and the track is rewound; Play starts the current track again from 0.
    function stopPlayback() {
        advanceAtEnd.stop()
        startAfterIndex = null
        if (!hasTrack) return
        buffering = false
        player.stop()
        library.stopStreaming()
        prepareCurrent(0)
        stopped = true
        mpris.position = 0
        saveSoon()
    }
    function previous() {
        if (position > 3000 || !hasTrack) { seek(0); return }
        var index = library.advance(queueArray(), queueIndex, -1, repeatMode, true)
        if (index < 0) { seek(0); return }
        queueIndex = index
        startCurrent(true, 0)
        saveSoon()
    }
    function seek(milliseconds) {
        mpris.position = Math.max(0, milliseconds)
        mpris.seeked(mpris.position)
        if (!sourceLoaded) {
            restoredPosition = milliseconds
        } else if (transcodeKbps > 0) {
            restartTranscodeAt(Math.max(0, Math.floor(milliseconds)), playing)
        } else {
            player.seek(milliseconds)
        }
    }
    function restartTranscodeAt(milliseconds, resume) {
        var item = queueData.get(queueIndex)
        var url = library.transcodedUrl(item.source, item.path, transcodeKbps, milliseconds / 1000)
        if (!url.toString()) { failPlayback(); return }
        buffering = false
        player.stop()
        streamOffset = milliseconds
        player.source = url
        if (resume) player.play()
        else player.pause()
    }
    function togglePlayback() {
        if (!hasTrack) return
        if (advanceAtEnd.running) { advanceAtEnd.stop(); return }
        if (!sourceLoaded) startCurrent(true, restoredPosition)
        else if (playing) { buffering = false; player.pause() }
        else player.play()
    }
    function trackEnded() {
        var index = library.advance(queueArray(), queueIndex, 1, repeatMode, false)
        if (index < 0) { stopPlayback(); saveNow(); return }
        queueIndex = index
        startCurrent(true, 0) // index may equal the current one: the track repeats
        saveSoon()
    }

    // ---- persistence: queue, current index and position are restored paused after a restart
    function saveNow() {
        if (!restored) return
        // The list is written in full only when it changed; otherwise a small file holds the position and flags.
        if (savedRevision === queueRevision && savedCount === queueData.count) {
            library.saveQueuePosition(queueData.count, queueIndex, position, shuffle, repeatMode)
            return
        }
        library.saveQueue(queueArray(), queueIndex, position, shuffle, repeatMode)
        savedRevision = queueRevision
        savedCount = queueData.count
    }
    function saveSoon() { saveTimer.restart() }
    function tryRestore() {
        if (restored) return
        restored = true
        var saved = library.loadQueue()
        if (saved.items.length === 0) return
        fillQueue(saved.items)
        shuffle = saved.shuffle
        repeatMode = saved.repeat
        queueIndex = saved.index
        prepareCurrent(saved.position)
        settleCurrent() // the saved current entry may belong to a source that is now switched off
    }

    // Let Qt finish processing end-of-media before starting or stopping playback again.
    Timer {
        id: advanceAtEnd
        interval: 0
        onTriggered: if (app.sourceLoaded && player.status === MediaPlayer.EndOfMedia) app.trackEnded()
    }
    // Change the source outside the backend error callback.
    Timer { id: reconnectAudioLater; interval: 0; onTriggered: if (!app.reconnectAudio(app.reconnectResumeAt, app.reconnectResumePlaying)) app.failPlayback() }
    // Playing, not waiting for the network, yet the position stands still: the audio output is gone.
    Timer {
        interval: 1000
        repeat: true
        running: app.sourceLoaded && player.playbackState === MediaPlayer.PlayingState && !app.buffering
        onTriggered: {
            var now = player.position
            var waiting = player.status === MediaPlayer.Stalled || player.status === MediaPlayer.Buffering || player.status === MediaPlayer.Loading
                          || player.status === MediaPlayer.EndOfMedia || advanceAtEnd.running
            if (now !== app.stuckPosition || waiting) {
                if (now !== app.stuckPosition) app.audioReconnects = 0
                app.stuckPosition = now
                app.stuckSeconds = 0
            } else if (++app.stuckSeconds >= 5) {
                app.reconnectAudio(app.position, true)
            }
        }
    }
    Timer { id: skipFailedTrack; interval: 0; onTriggered: app.advanceAfterFailure() }
    Timer { id: playbackErrorNotice; interval: 3000 }
    Timer { id: saveTimer; interval: 1000; onTriggered: app.saveNow() }
    Timer { interval: 15000; repeat: true; running: app.playing; onTriggered: app.saveNow() }
    Connections {
        target: library
        onScanChanged: {
            app.tryRestore()
            if (library.scanning) return
            app.settleCurrent()
            if (app.startAfterIndex) {
                var pending = app.startAfterIndex
                app.startAfterIndex = null
                app.startCurrent(pending.autoPlay, pending.seekMs)
            } else if (app.hasTrack) {
                // A track that is still loaded keeps its details when its source was just switched off.
                var info = app.infoOf(queueData.get(app.queueIndex))
                if (!info.missing || !app.sourceLoaded) app.nowPlaying = info
            }
        }
    }
    Connections {
        target: library
        onSourcesChanged: {
            app.syncVisibleQueue()
            app.settleCurrent()
        }
        onSourceAddressChanged: {
            if (!app.hasTrack || (queueData.get(app.queueIndex).source || "") !== sourceId) return
            var info = app.infoOf(queueData.get(app.queueIndex))
            if (!info.missing) app.nowPlaying = info
        }
        onEncoderChanged: {
            if (!app.waitingForEncoder || !app.hasTrack || queueData.get(app.queueIndex).source !== source) return
            app.waitingForEncoder = false
            app.startCurrent(app.pendingStartAutoPlay, app.restoredPosition)
        }
    }
    Connections {
        target: Qt.application
        onStateChanged: {
            if (Qt.application.state !== Qt.ApplicationActive) {
                app.saveNow()
            } else if (app.pendingQualityAsk) {
                var ask = app.pendingQualityAsk
                app.pendingQualityAsk = null
                app.askOriginalQuality(ask.item, ask.plan, ask.autoPlay, ask.seekMs)
            }
        }
    }
    onPlayingChanged: {
        saveNow()
        mpris.position = position
        if (offEntryCount > 0) { syncVisibleQueue(); settleTimer.restart() }
    }
    onQueueIndexChanged: if (offEntryCount > 0) syncVisibleQueue()
    Component.onCompleted: tryRestore()

    // ---- system media controls (lock screen, headset and Bluetooth buttons) via MPRIS
    // Amber.Mpris takes and reports durations, positions and seek offsets in milliseconds and converts to D-Bus microseconds.
    property int trackSerial: 0
    onCurrentKeyChanged: { trackSerial = trackSerial + 1; updateMprisMetadata() }
    function updateMprisMetadata() {
        var track = hasTrack ? nowPlaying : ({})
        mpris.metaData.trackId = hasTrack ? "/io/github/jussirantala/shellbeat/track/" + trackSerial : "/org/mpris/MediaPlayer2/TrackList/NoTrack"
        mpris.metaData.title = track.title || ""
        mpris.metaData.contributingArtist = track.artistLabel ? [track.artistLabel] : []
        mpris.metaData.albumTitle = track.albumLabel || ""
        mpris.metaData.duration = duration
        mpris.metaData.artUrl = track.cover ? library.coverFileUrl(track.cover) : ""
        mpris.position = position
    }
    onNowPlayingChanged: updateMprisMetadata()
    onDurationChanged: updateMprisMetadata()

    MprisPlayer {
        id: mpris
        objectName: "mpris"
        serviceName: "harbour-shellbeat"
        identity: "Shellbeat"
        desktopEntry: "harbour-shellbeat"
        canControl: true
        hasLoopStatus: true
        hasShuffle: true
        loopStatus: app.repeatMode === 2 ? Mpris.LoopTrack : app.repeatMode === 1 ? Mpris.LoopPlaylist : Mpris.LoopNone
        shuffle: app.shuffle
        onLoopStatusRequested: {
            if (loopStatus === Mpris.LoopTrack) app.setRepeatMode(2)
            else if (loopStatus === Mpris.LoopPlaylist) app.setRepeatMode(1)
            else if (loopStatus === Mpris.LoopNone) app.setRepeatMode(0)
        }
        onShuffleRequested: app.setShuffle(shuffle)
        canPlay: app.hasTrack
        canPause: app.hasTrack
        canGoNext: app.hasNext
        canGoPrevious: app.hasPrevious
        canSeek: app.hasTrack && app.seekable
        playbackStatus: !app.hasTrack ? Mpris.Stopped : (app.playing ? Mpris.Playing : (app.stopped ? Mpris.Stopped : Mpris.Paused))
        onPlayRequested: if (!app.playing && !advanceAtEnd.running) app.togglePlayback()
        onPauseRequested: if (app.playing || advanceAtEnd.running) app.togglePlayback()
        onPlayPauseRequested: app.togglePlayback()
        onStopRequested: app.stopPlayback()
        onNextRequested: app.next()
        onPreviousRequested: app.previous()
        onSeekRequested: if (app.hasTrack) app.seek(Math.min(Math.max(0, app.position + offset), app.duration))
        onSetPositionRequested: {
            if (app.hasTrack && trackId === mpris.metaData.trackId) app.seek(Math.min(Math.max(0, position), app.duration))
        }
    }
    // The cover file for MPRIS only exists once the cover provider has loaded the image, so load it invisibly.
    Item {
        visible: false
        Image {
            source: app.hasTrack ? (app.nowPlaying.cover || "") : ""
            sourceSize: Qt.size(64, 64)
            asynchronous: true
            onStatusChanged: if (status === Image.Ready) app.updateMprisMetadata()
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: app.playing
        onTriggered: mpris.position = app.position
    }

    MediaPlayer {
        id: player
        objectName: "player"
        onError: {
            if (!app.sourceLoaded) return
            if (error === MediaPlayer.ResourceError && app.audioReconnects < app.maxAudioReconnects) {
                // The backend may already have left the playing state or reset its position when the deferred rebuild runs.
                app.reconnectResumeAt = app.position
                app.reconnectResumePlaying = app.playing
                reconnectAudioLater.restart()
            } else app.failPlayback()
        }
        onStatusChanged: {
            if (!app.sourceLoaded) return
            if (status === MediaPlayer.Loaded || status === MediaPlayer.Buffered) app.failureStreak = 0
            if (status === MediaPlayer.EndOfMedia) {
                advanceAtEnd.restart()
            } else if (app.pendingSeek > 0 && (status === MediaPlayer.Loaded || status === MediaPlayer.Buffered || status === MediaPlayer.Buffering)) {
                var target = app.pendingSeek
                app.pendingSeek = -1
                player.seek(target)
            }
        }
    }
}
