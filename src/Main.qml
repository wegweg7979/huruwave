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
    // The three columns need this much: sidebar 232 + panel 344, and a middle
    // column wide enough for the search field, the three provider words and (above
    // 1220) the view's own name. At the old 900 the header could not fit at all.
    minimumWidth: 1140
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
        results.clear()
        resultView.currentIndex = -1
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
        if (track.webUrl && track.webUrl.length > 0) {
            if (window.openAppleWeb(track.webUrl, track.title + " · " + track.artist)) {
                window.statusLine = qsTr("full track — press play in the panel")
                return
            }
            Qt.openUrlExternally(track.webUrl)
            window.statusLine = qsTr("not playable in-app — opened in your browser")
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
            if (window.currentIndex >= 0 && window.currentIndex < queue.count)
                queue.set(window.currentIndex, merged)
            return
        }
    }

    function playTrack(list, index) {
        if (index < 0 || index >= list.count)
            return
        queue.clear()
        let queueIndex = -1
        for (let i = 0; i < list.count; ++i) {
            const row = list.get(i)
            // Rows that cannot play are not queued at all, so the queue never
            // stalls on a track that has no audio behind it.
            if (!row.url || row.url.length === 0)
                continue
            if (i === index)
                queueIndex = queue.count
            queue.append(row)
        }
        if (queueIndex < 0)
            return
        playIndex(queueIndex)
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
        window.statusLine = qsTr("plays next: %1").arg(row.title)
    }

    function removeFromQueue(index) {
        if (index < 0 || index >= queue.count)
            return
        const wasCurrent = index === window.currentIndex
        queue.remove(index)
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
    }

    function clearQueue() {
        Player.stop()
        queue.clear()
        window.currentIndex = -1
        window.currentTrack = null
        window.statusLine = qsTr("queue cleared")
    }

    function playIndex(index) {
        if (index < 0 || index >= queue.count)
            return
        window.currentIndex = index
        window.currentTrack = queue.get(index)
        Player.play(window.currentTrack.url)
        window.statusLine = ""
    }

    function advance(step) {
        if (queue.count === 0)
            return
        if (window.repeatMode === 2) {
            playIndex(window.currentIndex)
            return
        }
        let next
        if (window.shuffle) {
            next = Math.floor(Math.random() * queue.count)
            if (queue.count > 1 && next === window.currentIndex)
                next = (next + 1) % queue.count
        } else {
            next = window.currentIndex + step
            if (next >= queue.count) {
                if (window.repeatMode === 1)
                    next = 0
                else {
                    Player.stop()
                    return
                }
            }
            if (next < 0)
                next = queue.count - 1
        }
        playIndex(next)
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

    Connections {
        target: YtMusic

        function onTracksReady(tracks) {
            results.clear()
            for (let i = 0; i < tracks.length; ++i)
                results.append(tracks[i])
            resultView.currentIndex = tracks.length > 0 ? 0 : -1
            window.statusLine = tracks.length > 0
                ? qsTr("%1 results").arg(tracks.length)
                : qsTr("nothing found")
            window.adoptMetadataForCurrent(tracks)
        }

        function onFailed(message) {
            window.statusLine = message
        }
    }

    Connections {
        target: AppleMusic

        function onTracksReady(tracks) {
            results.clear()
            for (let i = 0; i < tracks.length; ++i)
                results.append(tracks[i])
            resultView.currentIndex = tracks.length > 0 ? 0 : -1
            // Say how many can actually be played: Apple serves a 30-second
            // preview for most tracks and nothing at all for the rest, and the
            // difference matters before you click.
            let playable = 0
            for (let i = 0; i < tracks.length; ++i)
                if (tracks[i].url && tracks[i].url.length > 0)
                    ++playable
            let line = qsTr("%1 songs from Apple Music · %2 with a preview")
                           .arg(tracks.length).arg(playable)
            // The catalog API is the main path; say so when the older one served it.
            if (AppleMusic.transport === "itunes")
                line += qsTr(" · iTunes fallback")
            window.statusLine = line
            window.adoptMetadataForCurrent(tracks)
        }

        function onFailed(message) {
            window.statusLine = message
        }
    }

    Connections {
        target: SoundCloud

        function onTracksReady(tracks) {
            results.clear()
            for (let i = 0; i < tracks.length; ++i)
                results.append(tracks[i])
            resultView.currentIndex = tracks.length > 0 ? 0 : -1
            // Say how many can actually play: licensed label uploads are served
            // as DRM and no engine here can decode them, so "20 tracks" alone
            // would promise more than SoundCloud gives.
            let playable = 0
            for (let i = 0; i < tracks.length; ++i)
                if (tracks[i].url && tracks[i].url.length > 0)
                    ++playable
            window.statusLine = tracks.length > 0
                    ? qsTr("%1 tracks from SoundCloud · %2 playable in-app")
                          .arg(tracks.length).arg(playable)
                    : qsTr("nothing found")
            window.adoptMetadataForCurrent(tracks)
        }

        function onFailed(message) {
            window.statusLine = message
        }
    }

    // ---- the engine ---------------------------------------------------------

    Connections {
        target: Player

        function onFinished() { window.advance(1) }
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
            if (window.currentIndex >= 0 && window.currentIndex < queue.count)
                queue.set(window.currentIndex, updated)
        }
    }

    // The desktop's own controls: playerctl, the Omarchy bar's media module and
    // the media keys all arrive here as MPRIS calls.
    Connections {
        target: Mpris

        function onNextRequested() { window.advance(1) }
        function onPreviousRequested() { window.advance(-1) }
        function onPlayPauseRequested() { Player.togglePause() }
        function onPlayRequested() {
            if (Player.paused)
                Player.resume()
            else if (!Player.playing && queue.count > 0)
                window.playIndex(window.currentIndex >= 0 ? window.currentIndex : 0)
        }
        function onPauseRequested() { Player.pause() }
        function onStopRequested() { Player.stop() }
        function onSeekRequested(seconds) { Player.seekRelative(seconds) }
        function onSeekAbsoluteRequested(seconds) { Player.seekAbsolute(seconds) }
        function onVolumeRequested(percent) { Player.setVolumeFromQml(percent) }
        function onShuffleRequested(value) { window.shuffle = value }
        function onRepeatRequested(mode) { window.repeatMode = mode }
        function onOpenUriRequested(uri) {
            const track = window.trackFromUrl(uri)
            queue.clear()
            queue.append(track)
            window.currentIndex = 0
            window.currentTrack = track
            window.view = "queue"
            window.viewTitle = qsTr("Queue")
            Player.play(track.url)
        }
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
        Player.setVolumeFromQml(State.volume)

        if (Startup.url.length > 0) {
            const track = window.trackFromUrl(Startup.url)
            queue.clear()
            queue.append(track)
            window.currentIndex = 0
            window.currentTrack = track
        }
        if (Startup.playlist.length > 0) {
            window.view = "playlist"
            window.viewTitle = Startup.playlist === "LM"
                    ? qsTr("Liked Music")
                    : (Startup.playlist === "WL" ? qsTr("Watch Later") : qsTr("Playlist"))
            YtMusic.loadPlaylist(Startup.playlist)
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
    }

    // The size the user left is written back, debounced in C++.
    onWidthChanged: State.windowWidth = width
    onHeightChanged: State.windowHeight = height

    RowLayout {
        anchors.fill: parent
        anchors.bottomMargin: transport.height + 1
        spacing: 0

        Sidebar {
            id: sidebar
            Layout.fillHeight: true
            Layout.preferredWidth: 232

            activeView: window.view
            activeProvider: window.provider

            onSearchRequested: {
                window.view = "search"
                window.viewTitle = qsTr("Search")
                searchField.forceActiveFocus()
                searchField.selectAll()
            }
            onProviderSelected: (name) => {
                window.provider = name
                searchField.forceActiveFocus()
            }
            onPlaylistRequested: (id, title) => {
                // Liked Music and Watch Later are YouTube Music's own account
                // views, so asking for one also points the search box at it.
                window.provider = "ytmusic"
                window.view = "playlist"
                window.viewTitle = title
                YtMusic.loadPlaylist(id)
            }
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
                    onActivated: window.playIndex(model.index)
                    onEnqueueRequested: window.enqueue(queue, model.index)
                    onPlayNextRequested: window.playNext(queue, model.index)
                    onRemoveRequested: window.removeFromQueue(model.index)
                    onOpenPageRequested: if (model.webUrl) Qt.openUrlExternally(model.webUrl)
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
                    playing: window.currentTrack !== null
                             && window.currentTrack.url === model.url
                    onActivated: window.activateTrack(results, model.index)
                    onEnqueueRequested: window.enqueue(results, model.index)
                    onPlayNextRequested: window.playNext(results, model.index)
                    onOpenPageRequested: if (model.webUrl) Qt.openUrlExternally(model.webUrl)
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
            Layout.preferredWidth: 344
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
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; enabled: !window.appleWebOpen; onActivated: Player.togglePause() }
    Shortcut { sequence: "Right"; context: Qt.ApplicationShortcut; enabled: !window.appleWebOpen; onActivated: Player.seekRelative(5) }
    Shortcut { sequence: "Left"; context: Qt.ApplicationShortcut; enabled: !window.appleWebOpen; onActivated: Player.seekRelative(-5) }
    Shortcut { sequence: "Ctrl+Right"; context: Qt.ApplicationShortcut; onActivated: window.advance(1) }
    Shortcut { sequence: "Ctrl+Left"; context: Qt.ApplicationShortcut; onActivated: window.advance(-1) }
    Shortcut { sequence: "Ctrl+L"; context: Qt.ApplicationShortcut; enabled: !window.appleWebOpen; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: help.visible = !help.visible }
    // V: the Milkdrop window (the transport has the same control, so the feature
    // is discoverable without reading the key list).
    Shortcut {
        sequence: "V"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen
        onActivated: window.toggleMilkdrop()
    }

    // Walking the list. Guarded on the search field, which owns Return while the
    // caret is in it (searching must not also play a row).
    Shortcut {
        sequence: "Down"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.moveSelection(1)
    }
    Shortcut {
        sequence: "Up"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.moveSelection(-1)
    }
    Shortcut {
        sequence: "Return"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen && !searchField.activeFocus
        onActivated: window.activateSelection()
    }
    // Volume without the mouse, and a mute that says what it did.
    Shortcut {
        sequence: "M"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen
        onActivated: {
            Player.setVolumeFromQml(Player.volume > 0 ? 0 : 100)
            window.statusLine = Player.volume > 0 ? qsTr("volume %1").arg(Player.volume)
                                                 : qsTr("muted")
        }
    }
    Shortcut {
        sequence: "+"
        context: Qt.ApplicationShortcut
        enabled: !window.appleWebOpen
        onActivated: Player.setVolumeFromQml(Player.volume + 5)
    }
    Shortcut {
        sequence: "-"
        context: Qt.ApplicationShortcut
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
        context: Qt.ApplicationShortcut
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
                    "title": url.toString().split("/").pop(),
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
