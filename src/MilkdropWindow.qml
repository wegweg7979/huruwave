import QtQuick
import huruwave

// The visualizer's own window.
//
// It is a separate top-level window rather than a pane: projectM wants the whole
// surface and a real GL context, and the point of the feature is to have the
// music filling the screen while the player stays where it is. Created only when
// asked for (Main.qml builds it on first use), so nothing holds a GL context or
// an audio stream until the user opens it.
//
// The surface is behind everything: the caption is a thin overlay that fades out,
// the way a media player's OSD does, so the visuals are never permanently framed.
Window {
    id: root

    // The preset name and the track are what the fade-out caption shows.
    property string trackTitle: ""
    property string trackArtist: ""

    width: 1100
    height: 660
    minimumWidth: 480
    minimumHeight: 270
    visible: Milkdrop.open
    color: "black"
    title: qsTr("huruwave · milkdrop")

    // Closing the window and switching it off are the same act: the state object
    // owns whether the audio tap should be running.
    onClosing: Milkdrop.setOpen(false)
    onTrackTitleChanged: caption.flash()
    onVisibleChanged: {
        if (!visible)
            Milkdrop.setOpen(false)
    }

    MilkdropItem {
        id: surface
        anchors.fill: parent
        milkdrop: Milkdrop
    }

    // A build/host without projectM gets an explanation instead of a black
    // rectangle: the same reason lands in the main window's status line, but a
    // window that opens empty needs to say it here.
    Text {
        anchors.centerIn: parent
        width: parent.width - 96
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        visible: !Milkdrop.available
        text: Milkdrop.status
        color: Theme.subtle
        font.family: Theme.fontFamily
        font.pixelSize: 13
    }

    // No audio is NOT the same as no visualizer: the presets still render, they
    // are simply still. A small line in the corner, never over the middle of the
    // screen -- the first version painted this across the visuals.
    Text {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 18
        visible: Milkdrop.available && Milkdrop.audioStatus.length > 0
        text: Milkdrop.audioStatus
        color: Theme.subtle
        font.family: Theme.fontFamily
        font.pixelSize: 11
    }

    // ---- caption ------------------------------------------------------------
    // Fades in when the window opens, on a track change and on a preset change,
    // then gets out of the way.
    Item {
        id: caption
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 28
        width: Math.min(parent.width - 56, 640)
        height: captionColumn.height
        opacity: captionOpacity.value

        SequentialAnimation {
            id: captionFade
            NumberAnimation { target: captionOpacity; property: "value"; to: 1; duration: 220 }
            PauseAnimation { duration: 2600 }
            NumberAnimation { target: captionOpacity; property: "value"; to: 0; duration: 900 }
        }

        QtObject { id: captionOpacity; property real value: 0 }

        function flash() { captionFade.restart() }

        Component.onCompleted: flash()

        Column {
            id: captionColumn
            width: parent.width
            spacing: 6

            Text {
                width: parent.width
                text: root.trackTitle.length > 0 ? root.trackTitle : qsTr("nothing playing")
                color: Theme.brightForeground
                font.family: Theme.fontFamily
                font.pixelSize: 19
                font.bold: true
                elide: Text.ElideRight
            }

            Text {
                width: parent.width
                text: root.trackArtist
                color: Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: 13
                elide: Text.ElideRight
                visible: text.length > 0
            }

            Text {
                width: parent.width
                // The preset name is the visualizer's own identity, so it is worth
                // showing; the key hint is what makes the window usable without
                // reading the help list.
                text: Milkdrop.presetName.length > 0
                      ? Milkdrop.presetName + qsTr("  ·  N next preset · P previous · Esc close")
                      : qsTr("N next preset · P previous · Esc close")
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }
    }

    // ---- keys ---------------------------------------------------------------
    // Window-scoped, not application-wide: the player's own keys keep working in
    // the main window while this one is focused.
    Shortcut {
        sequence: "Escape"
        context: Qt.WindowShortcut
        onActivated: Milkdrop.setOpen(false)
    }
    Shortcut {
        sequence: "N"
        context: Qt.WindowShortcut
        onActivated: { Milkdrop.nextPreset(); caption.flash() }
    }
    Shortcut {
        sequence: "P"
        context: Qt.WindowShortcut
        onActivated: { Milkdrop.previousPreset(); caption.flash() }
    }
    Shortcut {
        sequence: "Space"
        context: Qt.WindowShortcut
        onActivated: Player.togglePause()
    }
    // Clicking the visuals steps the preset, which is the gesture Milkdrop users
    // expect and the only mouse interaction this window needs.
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: {
            Milkdrop.nextPreset()
            caption.flash()
        }
    }

    Connections {
        target: Milkdrop
        function onPresetNameChanged() { caption.flash() }
    }
}
