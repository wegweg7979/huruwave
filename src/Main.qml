import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts
import huruwave

// The app's single window: a sidebar, the current list, now-playing, and the
// transport. Keep layout and keys here; state lives in C++ and in the two models
// this file owns (results and queue).
//
// The C++ objects arrive as registered singletons (Theme, Player, YtMusic, ...),
// not as context properties: a context property is invisible to qmllint and to the
// QML compiler, so `Theme.mutd` compiles and binds to undefined.
ApplicationWindow {
    id: window

    width: 1180
    height: 720
    // The comfortable three-column layout needs 232 + 344 px of rail/panel, but
    // a hard 1140 floor made the app unusable in a tiled half-screen. Below
    // 1020 the rail collapses to a narrow strip and the now-playing panel
    // hides (see the Layout bindings below), so 820 is the real floor: sidebar
    // strip + a middle column wide enough for the search field and status.
    minimumWidth: 820
    minimumHeight: 560
    visible: true
    title: qsTr("huruwave")
    color: Theme.darkerBackground

    Material.theme: Material.Dark
    Material.accent: Theme.accent
    Material.roundedScale: Material.NotRounded

    // The track currently loaded in the engine. The queue holds the entries; this
    // is the one being listened to.
    property var currentTrack: null
    property int currentIndex: -1
    property bool shuffle: false
    property int repeatMode: 0   // 0 = off, 1 = all, 2 = one

    // Which pane the list is showing: "search", "queue" or "playlist". State, not
    // a label -- `visible: viewTitle === qsTr("Queue")` breaks the day somebody
    // translates the app.
    property string view: "search"
    property string viewTitle: qsTr("Search")
    property string statusLine: ""
    // Which catalog the search box talks to: "ytmusic", "apple" or "soundcloud".
    property string provider: "ytmusic"
    // The playlist id the playlist pane is showing ("LM", "WL", an album id…),
    // so the sidebar can highlight exactly one of YOUR LIKES / WATCH LATER.
    // (It used to hardcode WATCH LATER to inactive, so WL lit up YOUR LIKES.)
    property string playlistId: ""
    // True once Component.onCompleted has restored settings; size/move writes
    // are ignored before that, so restoring state does not immediately
    // rewrite itself.
    property bool ready: false
    // Recently played queue indexes, for shuffle-Previous (which used to jump
    // to a random track). Cleared whenever the queue's meaning changes.
    property var playHistory: []
    // "" (none), "continue" (fetch radio when the queue runs out) or "append"
    // (fetch radio now, tack it onto the queue). Set by startRadio().
    property string radioPending: ""
    // True while a load-more page is in flight: results append instead of
    // replacing. Reset by every fresh search/album/playlist load.
    property bool appendResults: false

    // The in-app Apple Music surface. Startup.appleWebAvailable comes from C++ and
    // is true only when this build has QtWebEngine AND a Widevine CDM was found on
    // the machine, so a build with neither keeps the external-browser behaviour
    // instead of opening a page that cannot play.
    property bool appleWebOpen: false
    property url appleWebUrl: ""
    property string appleWebHeading: ""

    // The analyser follows audio the user can SEE. mpv covers YouTube Music and
    // local files; Apple's DRM audio plays in the web surface instead and never
    // reaches mpv — but that surface covers the whole window (see the Loader
    // below), so the bars sit behind it. Leaving the analyser on then spent cava
    // plus a full-window repaint on pixels nobody can see, so it stays off while
    // the surface is up and comes back when it closes. A pause keeps it alive on
    // purpose: real silence is an honest flat line.
    readonly property bool audioActive: !appleWebOpen && Player.playing
    onAudioActiveChanged: Visualizer.active = audioActive

    ListModel { id: results }
    ListModel { id: queue }

    // ---- helpers ------------------------------------------------------------

    // A YouTube id in a URL is enough to build the artwork URL, so a track
    // started from the command line still shows cover art.
    function youtubeId(url) {
        const match = /[?&]v=([A-Za-z0-9_-]{11})/.exec(url)
        return match ? match[1] : ""
    }

    // True for a filename or a URL, and false for a real song title. Needed
    // because mpv's media-title is whatever the container says: for an Apple
    // preview it is the m4a's name, and adopting that would replace "Xtal" with
    // "mzaf_282027520707936830.plus.aac.p.m4a".
    function looksLikePath(text) {
        return text.indexOf("/") >= 0
                || text.indexOf("?") >= 0
                || /\.(m4a|mp3|flac|opus|ogg|wav|webm|aac|m4b|mp4)$/i.test(text)
    }

    function trackFromUrl(url) {
        const id = window.youtubeId(url)
        const name = url.split("/").pop()
        return {
            "title": name,
            "artist": "",
            "duration": "",
            "thumbnail": id ? "https://i.ytimg.com/vi/" + id + "/mqdefault.jpg" : "",
            "url": url
        }
    }

    // Play/pause that does something in every state. The bare togglePause()
    // cycles mpv's pause — on an idle engine (queue ended, Apple surface just
    // closed, restored queue) that is a no-op and the play button looks dead.
    function togglePlayPause() {
        if (Player.playing) {
            Player.togglePause()
        } else if (queue.count > 0) {
            window.playIndex(window.currentIndex >= 0 && window.currentIndex < queue.count
                             ? window.currentIndex : 0)
        }
    }

    function clearResults() {
        results.clear()
        resultView.currentIndex = -1
    }

    // Snapshot the queue for State (debounced there). Capped so a 5000-track
    // Liked Music queue does not turn every save into a megabyte; the first
    // 1000 entries and the position within them are what a restart resumes.
    function persistQueue() {
        // Every role the queue delegate reads, written out by hand: a ListModel
        // row is a JS object, and handing it to a QVariantList property stores it
        // as an opaque variant that QJsonArray::fromVariantList serialises as
        // JSON null -- which is how a saved queue came back as [null, null, ...].
        // A plain object of role keys converts to a QVariantMap properly. Keys the
        // row does not carry are skipped rather than written as undefined.
        const keys = ["id", "title", "artist", "album", "albumId", "duration", "thumbnail",
                      "url", "webUrl", "playable", "source", "playlistId", "kind"]
        const rows = []
        const n = Math.min(queue.count, 1000)
        for (let i = 0; i < n; ++i) {
            const row = queue.get(i)
            const plain = {}
            for (let k = 0; k < keys.length; ++k)
                if (row[keys[k]] !== undefined && row[keys[k]] !== null)
                    plain[keys[k]] = row[keys[k]]
            rows.push(plain)
        }
        if (queue.count > rows.length)
            console.warn("huruwave: queue truncated for State: " + queue.count
                         + " rows, saving " + rows.length)
        State.queue = rows
        // Past the cap the position describes a row that was not saved, so it is
        // "no current track" rather than a silent wrong one.
        State.queueIndex = window.currentIndex < rows.length ? window.currentIndex : -1
    }

    // Re-apply the provider's cookie source to the engine (after a refresh).
    function applyCookieSource() {
        if (YtMusic.cookieKind === "file")
            Player.setCookieSourceQml(YtMusic.cookieSource, "")
        else
            Player.setCookieSourceQml("", YtMusic.cookieSource)
    }

    // The list the keyboard is walking. The queue pane and the results pane share
    // one set of keys, so Up/Down/Enter mean the same thing wherever you are.
    function activeList() {
        return window.view === "queue" ? queueView : resultView
    }

    function moveSelection(step) {
        const list = window.activeList()
        if (list.count === 0)
            return
        let next
        if (list.currentIndex < 0)
            next = step > 0 ? 0 : list.count - 1
        else
            next = list.currentIndex + step
        next = Math.max(0, Math.min(list.count - 1, next))
        list.currentIndex = next
        list.positionViewAtIndex(next, ListView.Contain)
    }

    function activateSelection() {
        const list = window.activeList()
        if (list.currentIndex < 0 || list.currentIndex >= list.count)
            return
        if (window.view === "queue")
            window.playIndex(list.currentIndex)
        else
            window.activateTrack(results, list.currentIndex)
    }

    // Search whichever catalog is selected. Switching provider clears the list
    // rather than leaving one catalog's rows under the other's heading.
    function runSearch(text) {
        window.view = "search"
        window.viewTitle = qsTr("Search")
        window.playlistId = ""
        window.appendResults = false
        window.radioPending = ""
        window.clearResults()
        window.statusLine = qsTr("searching…")
        if (window.provider === "apple")
            AppleMusic.search(text)
        else if (window.provider === "soundcloud")
            SoundCloud.search(text)
        else
            YtMusic.search(text)
    }

    // Open Apple's own web player in-window for a track the catalog API only
    // offers a preview of. Returns false when this build or machine cannot do it,
    // so the caller can fall back to the browser instead of showing nothing.
    function openAppleWeb(webUrl, heading) {
        if (!Startup.appleWebAvailable || !webUrl || webUrl.length === 0)
            return false
        // The borrowed jar is read at launch; re-reading on open means signing
        // in in the browser takes effect without restarting the app.
        AppleMusic.refreshSession()
        // One stream at a time: leaving the preview playing under the full track
        // would put two copies of the same song in the speakers.
        Player.stop()
        appleWebHeading = heading
        appleWebUrl = webUrl
        appleWebOpen = true
        return true
    }

    function closeAppleWeb() {
        appleWebOpen = false
        appleWebUrl = ""
        appleWebHeading = ""
    }

    // The full track for whatever is playing, when it is an Apple preview. Bound
    // to F, and to the preview line in the now-playing panel.
    function openFullTrackForCurrent() {
        if (window.currentTrack === null)
            return
        if (!window.currentTrack.webUrl || window.currentTrack.webUrl.length === 0)
            return
        if (window.openAppleWeb(window.currentTrack.webUrl,
                                window.currentTrack.title + " · " + window.currentTrack.artist))
            window.statusLine = qsTr("full track — press play in the panel")
    }

    // A row with nothing to play (an Apple track with no preview, a DRM-locked
    // SoundCloud upload) opens its catalog page rather than pretending to play.
    function activateTrack(list, index) {
        if (index < 0 || index >= list.count)
            return
        const track = list.get(index)
        if (track.url && track.url.length > 0) {
            playTrack(list, index)
            return
        }
        // An album row (no audio of its own): open the album in-app rather
        // than in a browser.
        const albumKey = track.source === "apple" ? track.albumId : track.playlistId
        if (albumKey && albumKey.length > 0) {
            window.openAlbum(track.source, albumKey, track.album && track.album.length > 0 ? track.album : track.title)
            return
        }
        if (track.webUrl && track.webUrl.length > 0) {
            if (window.openAppleWeb(track.webUrl, track.title + " · " + track.artist)) {
                window.statusLine = qsTr("full track — press play in the panel")
                return
            }
            Qt.openUrlExternally(track.webUrl)
            window.statusLine = qsTr("not playable in-app — opened in your browser")
        }
    }

    // Open an album in-app: Apple's catalog path for Apple rows, the playlist
    // path (yt-dlp) for YouTube Music album rows.
    function openAlbum(source, key, title) {
        if (!key || key.length === 0)
            return
        if (source === "apple") {
            window.view = "search"
            window.viewTitle = title !== undefined && title !== null && title.length > 0 ? title : qsTr("Album")
            window.playlistId = ""
            window.appendResults = false
            window.radioPending = ""
            window.clearResults()
            window.statusLine = qsTr("loading album…")
            AppleMusic.loadAlbum(key)
        } else {
            window.showPlaylist(key, title !== undefined && title !== null && title.length > 0 ? title : qsTr("Album"))
        }
    }

    // Liked Music / Watch Later / an album id, in the playlist pane. One path
    // for the sidebar, --playlist, a second launch and album rows, so the
    // highlight and the title can never disagree with what was loaded.
    function showPlaylist(id, title) {
        window.provider = "ytmusic"
        window.playlistId = id
        window.view = "playlist"
        window.viewTitle = title
        window.appendResults = false
        window.radioPending = ""
        YtMusic.loadPlaylist(id)
    }

    // Next page of the current Apple/SoundCloud search. YouTube Music's inner
    // API pages by continuation token, which needs a live payload to parse
    // against; until that fixture exists the footer hides for it instead of
    // offering a button that cannot work.
    function loadMoreResults() {
        if (YtMusic.busy || AppleMusic.busy || SoundCloud.busy)
            return
        if (window.provider === "apple") {
            window.appendResults = true
            window.statusLine = qsTr("loading more…")
            AppleMusic.loadMore()
        } else if (window.provider === "soundcloud") {
            window.appendResults = true
            window.statusLine = qsTr("loading more…")
            SoundCloud.loadMore()
        } else {
            window.statusLine = qsTr("YouTube Music search can't page further yet")
        }
    }

    // ---- radio -------------------------------------------------------------
    // YouTube Music's radio for a track, fetched flat via yt-dlp. "continue"
    // tacks it on when the queue runs out (the end of a queue used to be a
    // dead stop); "append" tacks it on now, from a row's context menu.

    function startRadio(track, mode) {
        if (!track || track.source !== "ytmusic" || !track.id || track.id.length === 0)
            return false
        window.radioPending = mode
        window.statusLine = qsTr("finding radio…")
        YtMusic.loadRadio(track.id)
        return true
    }

    function startRadioFrom(list, index) {
        const row = list.get(index)
        if (!row || !row.id)
            return
        const alreadyCurrent = window.currentTrack !== null && window.currentTrack.url === row.url
        if (row.url && row.url.length > 0 && !alreadyCurrent)
            window.playTrack(list, index)
        window.startRadio(row, "append")
    }

    function appendRadioTracks(tracks, mode) {
        const seen = {}
        for (let i = 0; i < queue.count; ++i)
            seen[queue.get(i).url] = true
        const fresh = []
        for (let i = 0; i < tracks.length; ++i) {
            const t = tracks[i]
            if (t.url && t.url.length > 0 && !seen[t.url]) {
                fresh.push(t)
                seen[t.url] = true
            }
        }
        if (fresh.length === 0) {
            window.statusLine = qsTr("radio found nothing new")
            if (mode === "continue")
                Player.stop()
            return
        }
        queue.append(fresh)
        // A days-long radio session must not grow the queue without bound:
        // drop played history well behind the playhead.
        while (window.currentIndex > 50) {
            queue.remove(0)
            window.currentIndex -= 1
        }
        window.persistQueue()
        if (mode === "continue") {
            window.advance(1, true)
        } else {
            window.statusLine = qsTr("radio queued (%1 tracks)").arg(fresh.length)
        }
    }

    // A track that arrived as a bare URL (from the command line, or a desktop-file
    // launch) has only a filename for a title and no artwork. When a catalog
    // search returns the very same URL, take its metadata: the real name, artist,
    // album and cover art. Nothing about playback changes -- the URL is the same.
    function adoptMetadataForCurrent(tracks) {
        if (window.currentTrack === null || !window.looksLikePath(window.currentTrack.title))
            return
        for (let i = 0; i < tracks.length; ++i) {
            const row = tracks[i]
            if (!row.url || row.url !== window.currentTrack.url)
                continue
            const merged = {
                "id": row.id,
                "title": row.title,
                "artist": row.artist,
                "album": row.album !== undefined ? row.album : "",
                "duration": row.duration,
                "thumbnail": row.thumbnail,
                "url": row.url,
                "webUrl": row.webUrl !== undefined ? row.webUrl : "",
                "source": row.source !== undefined ? row.source : "",
            }
            window.currentTrack = merged
            if (window.currentIndex >= 0 && window.currentIndex < queue.count) {
                queue.set(window.currentIndex, merged)
                window.persistQueue()
            }
            return
        }
    }

    function playTrack(list, index) {
        if (index < 0 || index >= list.count)
            return
        // Build the new queue as one array and append it once: appending row
        // by row fires a model change (and, at playlist scale, a persist) per
        // track.
        const rows = []
        let queueIndex = -1
        for (let i = 0; i < list.count; ++i) {
            const row = list.get(i)
            // Rows that cannot play are not queued at all, so the queue never
            // stalls on a track that has no audio behind it.
            if (!row.url || row.url.length === 0)
                continue
            if (i === index)
                queueIndex = rows.length
            rows.push(row)
        }
        if (queueIndex < 0)
            return
        window.playHistory = []
        queue.clear()
        if (rows.length > 0)
            queue.append(rows)
        window.currentIndex = -1
        window.playIndex(queueIndex, false)
    }

    // Queue editing. Clicking a row still loads that list as the queue (that is
    // what the README promises); these are the two things a player must also be
    // able to do without throwing the queue away.
    function enqueue(list, index) {
        if (index < 0 || index >= list.count)
            return
        const row = list.get(index)
        if (!row.url || row.url.length === 0)
            return
        queue.append(row)
        window.statusLine = qsTr("queued: %1").arg(row.title)
    }

    function playNext(list, index) {
        if (index < 0 || index >= list.count)
            return
        const row = list.get(index)
        if (!row.url || row.url.length === 0)
            return
        const at = window.currentIndex >= 0 ? window.currentIndex + 1 : queue.count
        queue.insert(at, row)
        window.playHistory = []  // insertion shifts indexes the history names
        window.statusLine = qsTr("plays next: %1").arg(row.title)
    }

    function removeFromQueue(index) {
        if (index < 0 || index >= queue.count)
            return
        const wasCurrent = index === window.currentIndex
        queue.remove(index)
        window.playHistory = []
        if (queue.count === 0) {
            Player.stop()
            window.currentIndex = -1
            window.currentTrack = null
        } else if (wasCurrent) {
            // The entry that was playing is gone. Stop rather than sliding onto a
            // neighbour the user did not ask for.
            Player.stop()
            window.currentIndex = Math.min(index, queue.count - 1)
            window.currentTrack = queue.get(window.currentIndex)
        } else if (index < window.currentIndex) {
            window.currentIndex = window.currentIndex - 1
        }
        window.persistQueue()
    }

    function playUrlList(urls) {
        if (!urls || urls.length === 0)
            return
        window.playHistory = []
        window.appendResults = false
        window.radioPending = ""
        queue.clear()
        for (let i = 0; i < urls.length; ++i)
            queue.append(window.trackFromUrl(urls[i]))
        window.view = "queue"
        window.viewTitle = qsTr("Queue")
        window.playIndex(0, false)
    }

    function clearQueue() {
        Player.stop()
        window.playHistory = []
        window.radioPending = ""
        queue.clear()
        window.currentIndex = -1
        window.currentTrack = null
        window.statusLine = qsTr("queue cleared")
        window.persistQueue()
    }

    // record=false when the move is not user navigation history (replays,
    // shuffle-Previous consuming history, a fresh queue's first track).
    function playIndex(index, record) {
        if (record === undefined)
            record = true
        if (index < 0 || index >= queue.count)
            return
        if (record && window.currentIndex >= 0 && window.currentIndex !== index) {
            window.playHistory.push(window.currentIndex)
            if (window.playHistory.length > 50)
                window.playHistory.shift()
        }
        window.currentIndex = index
        window.currentTrack = queue.get(index)
        Player.play(window.currentTrack.url)
        window.statusLine = ""
        window.persistQueue()
    }

    // step ±1. automatic=true only for natural end-of-track (Player.finished):
    // repeat-one and radio-continue apply to that path only. A manual Next
    // used to replay the same track forever under repeat-one, and Previous
    // mid-track jumped backwards instead of restarting — both fixed here.
    function advance(step, automatic) {
        automatic = automatic === true
        if (queue.count === 0)
            return
        if (automatic && window.repeatMode === 2 && window.currentIndex >= 0) {
            window.playIndex(window.currentIndex, false)
            return
        }
        // Previous pressed a few seconds in restarts the track (every other
        // player does this); pressed at the start it goes back.
        if (!automatic && step < 0 && Player.position > 3 && window.currentIndex >= 0) {
            Player.seekAbsolute(0)
            return
        }
        if (window.shuffle) {
            if (!automatic && step < 0) {
                // Back through where shuffle actually took you.
                let target = window.playHistory.length > 0 ? window.playHistory.pop() : undefined
                while (target !== undefined && (target < 0 || target >= queue.count))
                    target = window.playHistory.length > 0 ? window.playHistory.pop() : undefined
                if (target !== undefined) {
                    window.playIndex(target, false)
                    return
                }
                Player.seekAbsolute(0)
                return
            }
            let next = Math.floor(Math.random() * queue.count)
            if (queue.count > 1 && next === window.currentIndex)
                next = (next + 1) % queue.count
            window.playIndex(next)
            return
        }
        let next = window.currentIndex + step
        if (next >= queue.count) {
            if (window.repeatMode === 1) {
                next = 0
            } else if (automatic && window.currentTrack !== null
                       && window.startRadio(window.currentTrack, "continue")) {
                return  // radio fetch in flight; appendRadioTracks advances
            } else {
                Player.stop()
                return
            }
        }
        if (next < 0) {
            if (window.repeatMode === 1) {
                next = queue.count - 1
            } else {
                // Symmetric with running off the end: stay (restart) rather
                // than wrapping to the last track unasked.
                Player.seekAbsolute(0)
                return
            }
        }
        window.playIndex(next)
    }

    // ---- what the desktop sees (MPRIS) --------------------------------------

    function pushNowPlaying() {
        const track = window.currentTrack
        if (track === null) {
            Mpris.setNowPlaying("", "", "", "", 0, "")
            return
        }
        Mpris.setNowPlaying(track.title || "", track.artist || "", track.album || "",
                            track.thumbnail || "", Player.duration, track.url || "")
    }

    function pushCapabilities() {
        // CanGoNext is honest about the queue; CanGoPrevious allows the wrap a
        // repeat mode gives you.
        Mpris.setQueueCapabilities(queue.count > 0,
                                   window.currentIndex > 0 || window.repeatMode > 0)
    }

    onCurrentTrackChanged: {
        window.pushNowPlaying()
        window.pushCapabilities()
        if (window.view === "queue" && window.currentIndex >= 0) {
            queueView.positionViewAtIndex(window.currentIndex, ListView.Contain)
            return
        }
        // Keep the playing row in view when the queue advances, instead of leaving
        // the reader looking at the top of a thirty-row list.
        if (window.currentTrack === null)
            return
        for (let i = 0; i < results.count; ++i) {
            if (results.get(i).url === window.currentTrack.url) {
                resultView.positionViewAtIndex(i, ListView.Contain)
                break
            }
        }
    }

    onShuffleChanged: {
        Mpris.setShuffle(shuffle)
        State.shuffle = shuffle
        window.pushCapabilities()
    }
    onRepeatModeChanged: {
        Mpris.setRepeatMode(repeatMode)
        State.repeatMode = repeatMode
        window.pushCapabilities()
    }
    onProviderChanged: State.provider = provider

    // ---- provider results ---------------------------------------------------
    // One path for all three catalogs (this used to be three near-identical
    // Connections blocks, each looping append() per row). appendResults says
    // "this page joins the list" (load more) instead of replacing it. Each
    // handler first checks the reply belongs to the catalog the window is
    // currently showing: without that, a slow YTM search answered after the
    // user switched to Apple overwrote Apple's rows under its heading.
    function applyResults(kind, tracks) {
        const append = window.appendResults
        window.appendResults = false
        // tracks arrives from C++ as a QVariantList, not a JS array: handing it
        // to ListModel.append() directly makes Qt insert the whole list as ONE
        // empty row ("1 results", blank title, not playable). Append row by row.
        if (!append) {
            results.clear()
            for (let i = 0; i < tracks.length; ++i)
                results.append(tracks[i])
            resultView.currentIndex = tracks.length > 0 ? 0 : -1
        } else {
            for (let i = 0; i < tracks.length; ++i)
                results.append(tracks[i])
        }
        // Playable counts matter before a click: Apple serves a 30-second
        // preview for most tracks and nothing for the rest; SoundCloud's
        // licensed uploads are DRM the engine cannot decode. Counted over
        // the whole list so load-more pages keep the totals honest.
        let playable = 0
        for (let i = 0; i < results.count; ++i) {
            const row = results.get(i)
            if (row.url && row.url.length > 0)
                ++playable
        }
        if (kind === "apple") {
            let line = qsTr("%1 songs from Apple Music · %2 with a preview")
                           .arg(results.count).arg(playable)
            // The catalog API is the main path; say so when the older one served it.
            if (AppleMusic.transport === "itunes")
                line += qsTr(" · iTunes fallback")
            window.statusLine = line
        } else if (kind === "soundcloud") {
            window.statusLine = results.count > 0
                    ? qsTr("%1 tracks from SoundCloud · %2 playable in-app")
                          .arg(results.count).arg(playable)
                    : qsTr("nothing found")
        } else {
            window.statusLine = results.count > 0
                    ? qsTr("%1 results").arg(results.count)
                    : qsTr("nothing found")
        }
        window.adoptMetadataForCurrent(tracks)
    }

    Connections {
        target: YtMusic

        function onTracksReady(tracks) {
            if (window.radioPending !== "") {
                const mode = window.radioPending
                window.radioPending = ""
                window.appendRadioTracks(tracks, mode)
                return
            }
            if (window.provider !== "ytmusic" && window.view !== "playlist")
                return
            window.applyResults("ytmusic", tracks)
        }

        function onFailed(message) {
            window.appendResults = false
            if (window.radioPending !== "") {
                const mode = window.radioPending
                window.radioPending = ""
                if (mode === "continue")
                    Player.stop()
            }
            if (window.provider !== "ytmusic" && window.view !== "playlist")
                return
            window.statusLine = message
        }

        function onCookieSourceChanged() { window.applyCookieSource() }
    }

    Connections {
        target: AppleMusic

        function onTracksReady(tracks) {
            if (window.provider !== "apple")
                return
            window.applyResults("apple", tracks)
        }

        function onFailed(message) {
            window.appendResults = false
            if (window.provider !== "apple")
                return
            window.statusLine = message
        }
    }

    Connections {
        target: SoundCloud

        function onTracksReady(tracks) {
            if (window.provider !== "soundcloud")
                return
            window.applyResults("soundcloud", tracks)
        }

        function onFailed(message) {
            window.appendResults = false
            if (window.provider !== "soundcloud")
                return
            window.statusLine = message
        }
    }

    // A second launch (huruwave <file>, --search, --playlist, --apple-web)
    // forwards its payload here instead of just raising the window.
    Connections {
        target: Startup

        function onRemoteUrlsRequested(urls) { window.playUrlList(urls) }
        function onRemoteSearchRequested(query, providerName) {
            if (providerName && providerName.length > 0)
                window.provider = providerName
            searchField.text = query
            window.runSearch(query)
        }
        function onRemotePlaylistRequested(id) {
            window.showPlaylist(id, id === "LM" ? qsTr("Liked Music")
                                                : (id === "WL" ? qsTr("Watch Later") : qsTr("Playlist")))
        }
        function onRemoteAppleWebRequested(url) {
            if (!window.openAppleWeb(url, qsTr("opened by a second launch")))
                Qt.openUrlExternally(url)
        }
    }

    // ---- the engine ---------------------------------------------------------

    Connections {
        target: Player

        function onFinished() { window.advance(1, true) }
        function onLastErrorChanged() {
            if (Player.lastError)
                window.statusLine = Player.lastError
        }
        function onStateChanged() {
            Mpris.setPlaybackState(Player.playing, Player.paused)
            window.pushCapabilities()
        }
        function onPositionChanged() { Mpris.setPosition(Player.position) }
        function onDurationChanged() { window.pushNowPlaying() }
        function onVolumeChanged() {
            Mpris.setVolumePercent(Player.volume)
            State.volume = Player.volume
        }

        // mpv knows the real title once it has resolved the stream, which is how
        // a local file or a bare URL gets a proper name instead of a filename.
        // It is only adopted when the current title IS a filename or URL: a title
        // that came from a provider is better than the container's metadata.
        function onMediaTitleChanged() {
            if (Player.mediaTitle.length === 0 || window.currentTrack === null)
                return
            if (window.currentTrack.title === Player.mediaTitle)
                return
            if (!window.looksLikePath(window.currentTrack.title))
                return
            const updated = {
                "title": Player.mediaTitle,
                "artist": window.currentTrack.artist,
                "duration": window.currentTrack.duration,
                "thumbnail": window.currentTrack.thumbnail,
                "url": window.currentTrack.url
            }
            window.currentTrack = updated
            if (window.currentIndex >= 0 && window.currentIndex < queue.count) {
                queue.set(window.currentIndex, updated)
                window.persistQueue()
            }
        }
    }

    // Any queue shape change (add/remove/clear/radio-append) persists it.
    Connections {
        target: queue
        // Gated on `ready`, and never in persistQueue() itself: onCompleted calls
        // that function explicitly (after playUrlList/playIndex and after the
        // restore), and those writes must still land. What must not land is an
        // intermediate one -- append() emits countChanged synchronously, so during
        // the restore loop this handler used to rewrite State.queue/State.queueIndex
        // while the loop was still reading them.
        function onCountChanged() { if (window.ready) window.persistQueue() }
    }

    // The desktop's own controls: playerctl, the Omarchy bar's media module and
    // the media keys all arrive here as MPRIS calls.
    Connections {
        target: Mpris

        function onNextRequested() { window.advance(1) }
        function onPreviousRequested() { window.advance(-1) }
        function onPlayPauseRequested() { window.togglePlayPause() }
        function onPlayRequested() {
            // Play is not PlayPause: it must never pause a playing track.
            if (Player.paused)
                Player.resume()
            else if (!Player.playing)
                window.togglePlayPause()
        }
        function onPauseRequested() { Player.pause() }
        function onStopRequested() { Player.stop() }
        function onSeekRequested(seconds) { Player.seekRelative(seconds) }
        function onSeekAbsoluteRequested(seconds) { Player.seekAbsolute(seconds) }
        function onVolumeRequested(percent) { Player.setVolumeFromQml(percent) }
        function onShuffleRequested(value) { window.shuffle = value }
        function onRepeatRequested(mode) { window.repeatMode = mode }
        function onOpenUriRequested(uri) { window.playUrlList([uri]) }
        function onRaiseRequested() {
            window.show()
            window.raise()
            window.requestActivate()
        }
        function onQuitRequested() { Qt.quit() }
    }

    // A query from the command line runs as soon as the window exists, so
    // `huruwave --search 'boards of canada'` shows real results instead of an
    // empty list. A URL from the command line is adopted as the current track,
    // because otherwise the panel says "Nothing playing" over audible playback.
    Component.onCompleted: {
        // Remembered settings first, then whatever the command line overrode.
        window.provider = Startup.provider.length > 0 ? Startup.provider : State.provider
        window.shuffle = State.shuffle
        window.repeatMode = State.repeatMode
        window.width = Math.max(window.minimumWidth, State.windowWidth)
        window.height = Math.max(window.minimumHeight, State.windowHeight)
        if (State.windowX !== -1)
            window.x = State.windowX
        if (State.windowY !== -1)
            window.y = State.windowY
        if (State.windowMaximized)
            window.visibility = Window.Maximized
        Player.setVolumeFromQml(State.volume)

        // Command-line URLs win over the restored queue; a restored queue is
        // adopted paused (playback never auto-starts on launch — the first
        // Space/click starts it via togglePlayPause/playIndex).
        if (Startup.urls && Startup.urls.length > 0) {
            window.playUrlList(Startup.urls)
        } else if (Startup.url.length > 0) {
            const track = window.trackFromUrl(Startup.url)
            queue.clear()
            queue.append(track)
            window.currentIndex = 0
            window.currentTrack = track
        } else if (State.queue && State.queue.length > 0) {
            // Read out of the State properties BEFORE the model is touched: the
            // appends below fire countChanged, and a handler that writes State.queue
            // here truncates the very list this loop is walking (it used to stop
            // after one row and then read back a clobbered queueIndex of -1).
            const saved = State.queue
            const savedIndex = State.queueIndex
            for (let i = 0; i < saved.length; ++i)
                queue.append(saved[i])
            const restored = Math.max(-1, Math.min(queue.count - 1, savedIndex))
            if (restored >= 0) {
                window.currentIndex = restored
                window.currentTrack = queue.get(restored)
            }
        }
        if (Startup.playlist.length > 0) {
            window.showPlaylist(Startup.playlist, Startup.playlist === "LM"
                    ? qsTr("Liked Music")
                    : (Startup.playlist === "WL" ? qsTr("Watch Later") : qsTr("Playlist")))
        }
        if (Startup.query.length > 0) {
            searchField.text = Startup.query
            window.runSearch(Startup.query)
        }
        // --apple-web: open the DRM surface straight away. If this build has no
        // surface (or this machine has no CDM), fall back to the browser rather than
        // doing nothing.
        if (Startup.appleWeb.length > 0) {
            if (!window.openAppleWeb(Startup.appleWeb, qsTr("opened from the command line")))
                Qt.openUrlExternally(Startup.appleWeb)
        }
        window.pushCapabilities()
        // Settle the restored queue/index into State as-is (the appends above
        // persisted intermediate indexes; this writes the final ones).
        window.persistQueue()
        window.ready = true
    }

    // The size/place the user left is written back, debounced in C++. Guarded
    // on `ready` so restoring state in onCompleted does not immediately
    // rewrite itself, and on windowed visibility for position: a maximized
    // window's x/y are the screen's, not the user's windowed geometry.
    onWidthChanged: if (window.ready) State.windowWidth = width
    onHeightChanged: if (window.ready) State.windowHeight = height
    onXChanged: if (window.ready && window.visibility === Window.Windowed) State.windowX = x
    onYChanged: if (window.ready && window.visibility === Window.Windowed) State.windowY = y
    onVisibilityChanged: if (window.ready) State.windowMaximized = visibility === Window.Maximized

    RowLayout {
        anchors.fill: parent
        anchors.bottomMargin: transport.height + 1
        spacing: 0

        Sidebar {
            id: sidebar
            Layout.fillHeight: true
            // Collapses to a narrow strip on a narrow window (see Sidebar's
            // `compact`): the labels and cookie text hide, the rail stays.
            Layout.preferredWidth: window.width >= 1020 ? 232 : 64
            compact: window.width < 1020

            activeView: window.view
            activeProvider: window.provider
            activePlaylistId: window.playlistId

            onSearchRequested: {
                window.view = "search"
                window.viewTitle = qsTr("Search")
                window.playlistId = ""
                searchField.forceActiveFocus()
                searchField.selectAll()
            }
            onProviderSelected: (name) => {
                window.provider = name
                // The rows on screen belong to the previous catalog; leaving
                // them under the new placeholder (and next to its results
                // when they land) reads as one mixed list. Clear them.
                window.clearResults()
                window.appendResults = false
                window.radioPending = ""
                window.statusLine = ""
                searchField.forceActiveFocus()
            }
            onPlaylistRequested: (id, title) => window.showPlaylist(id, title)
            onQueueRequested: {
                window.view = "queue"
                window.viewTitle = qsTr("Queue")
            }
        }

        // ---- middle column: the list ----------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Header, in two strips. The single row this replaced could not fit
            // its children: the status Text was the only fillWidth item in a
            // RowLayout that ran out of room, so the layout squeezed it to zero
            // pixels -- "searching…", "nothing found" and every provider error
            // were never displayed -- and the fixed 320 px search field was laid
            // out PAST the column edge, under the now-playing panel. A spacer
            // absorbs the slack now, the field's width is bounded, and the status
            // has a line of its own.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 56
                color: Theme.darkBackground

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 20
                    anchors.rightMargin: 20
                    spacing: 16

                    // The pane's own name, only when there is room for it: the
                    // sidebar already marks where you are with an accent bar.
                    Text {
                        visible: window.width >= 1220
                        Layout.maximumWidth: 200
                        text: window.viewTitle.toUpperCase()
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: 13
                        font.letterSpacing: 3
                        font.bold: true
                        elide: Text.ElideRight
                    }

                    // Everything that is not fixed lives here, so an
                    // over-constrained row can never push a child out of the
                    // window again.
                    Item { Layout.fillWidth: true }

                    // The search field, bounded: 150 px keeps "Search SoundCloud"
                    // and a real query legible, 280 is where it stops growing.
                    Item {
                        Layout.preferredWidth: 280
                        Layout.minimumWidth: 150
                        Layout.maximumWidth: 280
                        Layout.preferredHeight: 28

                        // A flat TextInput, not a Material TextField: Material
                        // floats its placeholder up as a label, which collides with
                        // whatever is beside it and reads as ghosted double text.
                        // This is also closer to how the rest of the desktop looks:
                        // no Material chrome, one accent underline.
                        TextInput {
                            id: searchField
                            anchors.fill: parent
                            anchors.bottomMargin: 4
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: 13
                            selectByMouse: true
                            clip: true
                            verticalAlignment: TextInput.AlignVCenter
                            onAccepted: window.runSearch(text)
                        }

                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: searchField.verticalCenter
                            width: parent.width
                            visible: searchField.text.length === 0 && !searchField.activeFocus
                            text: window.provider === "apple"
                                  ? qsTr("Search Apple Music")
                                  : (window.provider === "soundcloud"
                                     ? qsTr("Search SoundCloud")
                                     : qsTr("Search YouTube Music"))
                            color: Theme.subtle
                            font.family: Theme.fontFamily
                            font.pixelSize: 13
                            elide: Text.ElideRight
                        }

                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 1
                            color: searchField.activeFocus ? Theme.accent : Theme.selection
                        }
                    }
                }
            }

            // The status strip: what is happening, what failed, how many rows can
            // actually play. This line used to have no width at all.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                color: Theme.darkBackground

                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: Theme.selection
                }

                Text {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 20
                    anchors.rightMargin: 20
                    anchors.verticalCenter: parent.verticalCenter
                    text: window.statusLine
                    color: Theme.subtle
                    font.family: Theme.fontFamily
                    font.pixelSize: 11
                    elide: Text.ElideRight
                }
            }

            // Queue view, when the sidebar asked for it.
            ListView {
                id: queueView
                visible: window.view === "queue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: queue
                currentIndex: -1
                boundsBehavior: Flickable.StopAtBounds
                delegate: TrackDelegate {
                    width: queueView.width
                    index: model.index
                    title: model.title
                    artist: model.artist
                    duration: model.duration
                    playable: model.url !== undefined && model.url.length > 0
                    playing: model.index === window.currentIndex
                    selected: ListView.isCurrentItem
                    removable: true
                    webUrl: model.webUrl !== undefined ? model.webUrl : ""
                    albumId: model.playlistId !== undefined && model.playlistId ? model.playlistId
                             : (model.albumId !== undefined ? model.albumId : "")
                    trackSource: model.source !== undefined ? model.source : ""
                    trackId: model.id !== undefined ? model.id : ""
                    onActivated: window.playIndex(model.index)
                    onEnqueueRequested: window.enqueue(queue, model.index)
                    onPlayNextRequested: window.playNext(queue, model.index)
                    onRemoveRequested: window.removeFromQueue(model.index)
                    onOpenPageRequested: if (model.webUrl) Qt.openUrlExternally(model.webUrl)
                    onAlbumRequested: window.openAlbum(trackSource, albumId, model.album !== undefined ? model.album : model.title)
                    onRadioRequested: window.startRadio(queue.get(model.index), "append")
                }

                Text {
                    anchors.centerIn: parent
                    visible: queueView.count === 0
                    width: parent.width - 80
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("Queue is empty — click a track, enqueue some rows, or drop files here.")
                    color: Theme.subtle
                    font.family: Theme.fontFamily
                    font.pixelSize: 13
                }
            }

            ListView {
                id: resultView
                visible: window.view !== "queue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: results
                currentIndex: -1
                boundsBehavior: Flickable.StopAtBounds
                delegate: TrackDelegate {
                    width: resultView.width
                    index: model.index
                    title: model.title
                    artist: model.artist
                    duration: model.duration
                    playable: model.url !== undefined && model.url.length > 0
                    selected: ListView.isCurrentItem
                    webUrl: model.webUrl !== undefined ? model.webUrl : ""
                    albumId: model.playlistId !== undefined && model.playlistId ? model.playlistId
                             : (model.albumId !== undefined ? model.albumId : "")
                    trackSource: model.source !== undefined ? model.source : ""
                    trackId: model.id !== undefined ? model.id : ""
                    playing: window.currentTrack !== null
                             && window.currentTrack.url === model.url
                    onActivated: window.activateTrack(results, model.index)
                    onEnqueueRequested: window.enqueue(results, model.index)
                    onPlayNextRequested: window.playNext(results, model.index)
                    onOpenPageRequested: if (model.webUrl) Qt.openUrlExternally(model.webUrl)
                    onAlbumRequested: window.openAlbum(trackSource, albumId, model.album !== undefined ? model.album : model.title)
                    onRadioRequested: window.startRadioFrom(results, model.index)
                }

                // Next page of an Apple/SoundCloud search (YouTube Music pages
                // by continuation token; see loadMoreResults).
                footer: Item {
                    height: loadMoreText.visible ? loadMoreText.implicitHeight + 18 : 0
                    width: resultView.width
                    Text {
                        id: loadMoreText
                        anchors.centerIn: parent
                        visible: resultView.count > 0 && window.provider !== "ytmusic"
                                 && !(YtMusic.busy || AppleMusic.busy || SoundCloud.busy)
                        text: qsTr("LOAD MORE RESULTS")
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: 11
                        font.letterSpacing: 2
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: window.loadMoreResults() }
                    }
                }

                // A list with nothing in it says why, rather than looking broken.
                Text {
                    anchors.centerIn: parent
                    visible: resultView.count === 0
                    width: parent.width - 80
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: (YtMusic.busy || AppleMusic.busy || SoundCloud.busy)
                          ? qsTr("working…")
                          : qsTr("Type a search above, or pick Your Likes in the sidebar.")
                    color: Theme.subtle
                    font.family: Theme.fontFamily
                    font.pixelSize: 13
                }
            }
        }

        NowPlaying {
            id: nowPlaying
            Layout.fillHeight: true
            // Hidden on a narrow window instead of forcing the old 1140 floor:
            // the list is the app, the panel is chrome.
            Layout.preferredWidth: window.width >= 1020 ? 344 : 0
            visible: window.width >= 1020
            track: window.currentTrack
            playing: Player.playing && !Player.paused
            surfaceOpen: window.appleWebOpen
            fullTrackAvailable: Startup.appleWebAvailable
            onFullTrackRequested: window.openFullTrackForCurrent()
        }
    }

    TransportBar {
        id: transport
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 64

        shuffle: window.shuffle
        repeatMode: window.repeatMode
        queueCount: queue.count
        visualizerOpen: Milkdrop.open

        onPreviousRequested: window.advance(-1)
        onNextRequested: window.advance(1)
        onPlayPauseRequested: window.togglePlayPause()
        onShuffleToggled: window.shuffle = !window.shuffle
        onRepeatCycled: window.repeatMode = (window.repeatMode + 1) % 3
        onQueueRequested: {
            window.view = "queue"
            window.viewTitle = qsTr("Queue")
        }
        onClearQueueRequested: window.clearQueue()
        onHelpRequested: help.visible = !help.visible
        onVisualizerRequested: window.toggleMilkdrop()
    }

    HelpOverlay {
        id: help
        anchors.fill: parent
        visible: false
    }

    // The DRM surface, created only while it is open: closing it destroys the view
    // (which stops its audio) while its persistent profile keeps the sign-in. It
    // sits above the app and below nothing, so it covers the transport too.
    Loader {
        id: appleWebLoader
        anchors.fill: parent
        active: window.appleWebOpen
        source: "AppleWeb.qml"
        onLoaded: {
            item.targetUrl = window.appleWebUrl
            item.heading = window.appleWebHeading
            item.closed.connect(window.closeAppleWeb)
        }
    }

    // The visualizer's own window. Declared here so it follows the app's lifetime
    // and the current track; `visible` follows Milkdrop.open, so a window that is
    // never opened costs no GL context and no audio capture.
    MilkdropWindow {
        id: milkdropWindow
        trackTitle: window.currentTrack ? window.currentTrack.title : ""
        trackArtist: window.currentTrack ? window.currentTrack.artist : ""
        onPlayPauseRequested: window.togglePlayPause()
    }

    // Opening it is one gate: a box without projectM (or without the preset set)
    // gets the reason in the status line instead of an empty black window.
    function toggleMilkdrop() {
        if (!Milkdrop.available) {
            window.statusLine = Milkdrop.status
            return
        }
        Milkdrop.toggle()
    }

    // ---- keys ---------------------------------------------------------------
    // Every plain-key shortcut is switched off while the DRM surface is up: the
    // panel is a web page with a sign-in form, and an application-wide Space or F
    // would eat the keystroke the user is typing into Apple's own fields.
    // Window-scoped, not application-scoped: with the Milkdrop window focused,
    // an application Space here AND the visualizer window's own Space both
    // fired togglePause — pause and unpause in the same keypress. Window
    // shortcuts fire only under their own window, so each surface's keys mean
    // one thing. Ctrl+Q and Escape stay application-wide below (quit/close
    // must work from any surface).
    Shortcut { sequence: "Space"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: window.togglePlayPause() }
    Shortcut { sequence: "Right"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: Player.seekRelative(5) }
    Shortcut { sequence: "Left"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: Player.seekRelative(-5) }
    Shortcut { sequence: "Ctrl+Right"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: window.advance(1) }
    Shortcut { sequence: "Ctrl+Left"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: window.advance(-1) }
    Shortcut { sequence: "Ctrl+L"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: { searchField.forceActiveFocus(); searchField.selectAll() } }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "?"; context: Qt.WindowShortcut; enabled: !window.appleWebOpen; onActivated: help.visible = !help.visible }
    // V: the Milkdrop window (the transport has the same control, so the feature
    // is discoverable without reading the key list).
    Shortcut {
        sequence: "V"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen
        onActivated: window.toggleMilkdrop()
    }

    // Walking the list. Guarded on the search field, which owns Return while the
    // caret is in it (searching must not also play a row).
    Shortcut {
        sequence: "Down"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.moveSelection(1)
    }
    Shortcut {
        sequence: "Up"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.moveSelection(-1)
    }
    Shortcut {
        sequence: "Return"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.activateSelection()
    }
    // Volume without the mouse, and a mute that remembers the level it took.
    Shortcut {
        sequence: "M"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen
        onActivated: {
            Player.toggleMute()
            window.statusLine = Player.volume > 0 ? qsTr("volume %1").arg(Player.volume)
                                                 : qsTr("muted")
        }
    }
    Shortcut {
        sequence: "+"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen
        onActivated: Player.setVolumeFromQml(Player.volume + 5)
    }
    Shortcut {
        sequence: "-"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen
        onActivated: Player.setVolumeFromQml(Player.volume - 5)
    }

    // Escape closes the DRM surface first when it is up, then the help overlay.
    // One handler, not two: two application shortcuts on the same key are
    // ambiguous, and only one of them would ever fire.
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (window.appleWebOpen)
                window.closeAppleWeb()
            else
                help.visible = false
        }
    }
    // F: the full track for what is playing (an Apple preview), in-window.
    Shortcut {
        sequence: "F"
        context: Qt.WindowShortcut
        enabled: !window.appleWebOpen
        onActivated: window.openFullTrackForCurrent()
    }

    // Local files dropped on the window are queued, which is the fastest way to
    // get a folder of music in without a file dialog.
    DropArea {
        anchors.fill: parent
        onDropped: (drop) => {
            for (let i = 0; i < drop.urls.length; ++i) {
                const url = drop.urls[i]
                queue.append({
                    // file:// URLs percent-encode spaces etc; decode for the
                    // title the user reads (the url itself stays encoded).
                    "title": decodeURIComponent(url.toString().split("/").pop()),
                    "artist": "",
                    "duration": "",
                    "thumbnail": "",
                    "url": url.toString()
                })
            }
            window.view = "queue"
            window.viewTitle = qsTr("Queue")
            if (window.currentIndex < 0)
                window.playIndex(0)
        }
    }
}
