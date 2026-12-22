import QtQuick
import QtQuick.Layouts
import huruwave

// The right-hand panel: what is playing, and what it looks like.
Rectangle {
    id: panel

    property var track: null
    property bool playing: false
    // True when this build can play a DRM-protected full track in-window (built
    // with QtWebEngine and a Widevine CDM was found on the machine).
    property bool fullTrackAvailable: false
    // True while the Apple DRM surface is up: it fills the window, so this panel —
    // the spectrum bars included — is behind it and there is nothing to animate.
    property bool surfaceOpen: false
    signal fullTrackRequested()
    color: Theme.darkBackground

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: Theme.selection
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        // Cover art: a hairline frame so a missing thumbnail still looks
        // deliberate, and the theme's own window rounding.
        Rectangle {
            Layout.preferredWidth: 296
            Layout.preferredHeight: 296
            color: Theme.darkerBackground
            radius: Theme.radius
            border.width: 1
            border.color: Theme.selection

            Image {
                id: art
                anchors.fill: parent
                anchors.margins: 1
                source: panel.track && panel.track.thumbnail ? panel.track.thumbnail : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                // Decode at display size, not catalog size: Apple serves
                // 900px art for a 296px box, and the full decode is paid on
                // every track change.
                sourceSize.width: 600
                sourceSize.height: 600
                visible: status === Image.Ready
            }

            Text {
                anchors.centerIn: parent
                visible: !art.visible
                text: panel.track ? "♪" : "—"
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: panel.track ? 48 : 28
            }
        }

        Column {
            Layout.fillWidth: true
            spacing: 6

            Text {
                width: parent.width
                text: panel.track ? panel.track.title : qsTr("Nothing playing")
                color: panel.track ? Theme.brightForeground : Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 16
                font.bold: true
                wrapMode: Text.WordWrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }

            Text {
                width: parent.width
                // Strictly boolean: `track && track.artist` hands an empty string
                // to a bool property, which Qt reports as "Unable to assign
                // [undefined] to bool" the moment a row lacks the field.
                visible: panel.track !== null && panel.track.artist !== undefined
                         && panel.track.artist.length > 0
                text: panel.track !== null && panel.track.artist !== undefined ? panel.track.artist : ""
                color: Theme.accent
                font.family: Theme.fontFamily
                font.pixelSize: 12
                elide: Text.ElideRight
            }

            Text {
                width: parent.width
                visible: panel.track !== null && panel.track.album !== undefined
                         && panel.track.album.length > 0
                text: panel.track !== null && panel.track.album !== undefined ? panel.track.album : ""
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }

        PulseWave {
            Layout.fillWidth: true
            Layout.preferredHeight: 84
            // Nothing to animate while the DRM surface covers this panel — and the
            // fallback must not take over in the analyser's place, or the app would
            // keep repainting the window for bars behind it (Main.qml's audioActive).
            playing: panel.playing && !panel.surfaceOpen
            colour: Theme.accent
            // Real bands while cava is feeding us frames; empty means the panel
            // falls back to its synthetic animation (see PulseWave.qml).
            values: panel.surfaceOpen ? [] : Visualizer.values
        }

        Item { Layout.fillHeight: true }

        // Apple serves a 30-second preview unless the track is owned outright, and
        // saying so stops a 0:30 running time from looking like a bug. The test is
        // the row's source, not a substring of its URL: "AudioPreview" is a
        // mzstatic URL path, and a URL shape is not the provider's identity.
        Text {
            Layout.fillWidth: true
            visible: panel.track !== null && panel.track.source === "apple"
            text: panel.fullTrackAvailable && panel.track && panel.track.webUrl
                  ? qsTr("Apple Music preview · F plays the full track here")
                  : qsTr("Apple Music preview · the full track opens in your browser")
            color: Theme.yellow
            font.family: Theme.fontFamily
            font.pixelSize: 10
            wrapMode: Text.WordWrap
            HoverHandler {
                cursorShape: panel.fullTrackAvailable && panel.track && panel.track.webUrl
                             ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            TapHandler {
                enabled: panel.fullTrackAvailable && panel.track !== null
                         && panel.track.webUrl !== undefined && panel.track.webUrl.length > 0
                onTapped: panel.fullTrackRequested()
            }
        }

        // Why there is no in-window full track, when there is none: the CDM
        // line from --widevine-status (or the build line), instead of the
        // generic "opens in your browser" alone.
        Text {
            Layout.fillWidth: true
            visible: panel.track !== null && panel.track.source === "apple"
                     && !panel.fullTrackAvailable && Startup.appleWebCdm.length > 0
            text: Startup.appleWebCdm
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        // The engine's current complaint, held here until playback succeeds
        // again (Player clears it on a new attempt) instead of vanishing with
        // the next status-line update.
        Text {
            Layout.fillWidth: true
            visible: Player.lastError.length > 0
            text: Player.lastError
            color: Theme.red
            font.family: Theme.fontFamily
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        // Where this came from, which is the one piece of provenance the panel can
        // honestly report (the queue itself lives in Main.qml).
        Text {
            Layout.fillWidth: true
            visible: Player.lastError.length === 0
            text: panel.sourceLabel()
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 10
            elide: Text.ElideRight
        }
    }

    function sourceLabel() {
        if (panel.track === null)
            return panel.playing ? qsTr("playing") : qsTr("huruwave · idle")
        const source = panel.track.source
        if (source === "apple")
            return qsTr("Apple Music · 30 s preview")
        if (source === "soundcloud")
            return qsTr("SoundCloud")
        if (panel.track.url && panel.track.url.indexOf("music.youtube.com") >= 0)
            return qsTr("YouTube Music")
        return qsTr("local file")
    }
}
