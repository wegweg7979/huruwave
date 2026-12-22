import QtQuick
import QtQuick.Layouts
import huruwave

// The transport.
//
// State arrives as properties and leaves as signals, because this file cannot see
// Main.qml's ids -- each QML file is its own scope. Every control here has a
// 34-40 px hit area: the glyph is the label, not the target (a 14 px play
// triangle was the whole click target before, and `?` was 8 px wide).
Rectangle {
    id: bar

    property bool shuffle: false
    property int repeatMode: 0
    property int queueCount: 0

    signal previousRequested()
    signal nextRequested()
    // Routed through Main.qml's togglePlayPause() so the button, Space and
    // MPRIS Play all do something when the engine is idle (queue ended,
    // restored queue), where a bare cycle-pause is a no-op.
    signal playPauseRequested()
    signal shuffleToggled()
    signal repeatCycled()
    signal queueRequested()
    signal clearQueueRequested()
    signal helpRequested()
    // The Milkdrop window. A text control like the other secondary actions
    // (shuf/rep/queue/?), so the bar keeps one visual weight.
    signal visualizerRequested()
    property bool visualizerOpen: false

    color: Theme.darkBackground

    function formatTime(seconds) {
        if (!seconds || seconds < 0 || !isFinite(seconds))
            return "0:00"
        const total = Math.floor(seconds)
        const hours = Math.floor(total / 3600)
        const minutes = Math.floor((total % 3600) / 60)
        const secs = total % 60
        const pad = (value) => (value < 10 ? "0" + value : "" + value)
        return hours > 0
               ? hours + ":" + pad(minutes) + ":" + pad(secs)
               : minutes + ":" + pad(secs)
    }

    // The progress line doubles as the bar's top border: click anywhere on it to
    // seek, the way the Omarchy bar handles its own sliders. It lives INSIDE the
    // bar (not above it) so it can never be covered by the list.
    Item {
        id: progressArea
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 4

        Rectangle {
            anchors.fill: parent
            color: Theme.selection
        }

        Rectangle {
            width: parent.width * (Player.duration > 0 ? Math.min(1, Player.position / Player.duration) : 0)
            height: parent.height
            color: Theme.accent
        }

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        TapHandler {
            onTapped: (event) => {
                if (Player.duration > 0)
                    Player.seekAbsolute((event.position.x / progressArea.width) * Player.duration)
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.topMargin: 4
        spacing: 20

        Text {
            Layout.preferredWidth: 96
            Layout.alignment: Qt.AlignVCenter
            text: bar.formatTime(Player.position) + " / " + bar.formatTime(Player.duration)
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 11
        }

        Item { Layout.fillWidth: true }

        Row {
            Layout.alignment: Qt.AlignVCenter
            spacing: 2

            TransportButton {
                glyph: "⏮"
                accessibleName: qsTr("Previous track")
                onActivated: bar.previousRequested()
            }

            TransportButton {
                glyph: Player.playing && !Player.paused ? "⏸" : "▶"
                accent: true
                glyphSize: 20
                accessibleName: Player.playing && !Player.paused ? qsTr("Pause") : qsTr("Play")
                onActivated: bar.playPauseRequested()
            }

            TransportButton {
                glyph: "⏭"
                accessibleName: qsTr("Next track")
                onActivated: bar.nextRequested()
            }
        }

        Item { Layout.fillWidth: true }

        RowLayout {
            spacing: 14

            Text {
                text: bar.shuffle ? "SHUF" : "shuf"
                color: bar.shuffle ? Theme.accent : Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                font.letterSpacing: 1
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Shuffle")
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.shuffleToggled() }
            }

            Text {
                text: ["rep-off", "rep-all", "rep-one"][bar.repeatMode]
                color: bar.repeatMode > 0 ? Theme.accent : Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                font.letterSpacing: 1
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Repeat")
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.repeatCycled() }
            }

            // Volume: a real slider, not just a number you can click. Drag, click
            // or scroll; the number on the right mutes.
            RowLayout {
                spacing: 6

                Text {
                    text: "vol"
                    color: Theme.subtle
                    font.family: Theme.fontFamily
                    font.pixelSize: 11
                }

                Item {
                    id: volumeSlider
                    Layout.preferredWidth: 72
                    Layout.preferredHeight: 22
                    Accessible.role: Accessible.Slider
                    Accessible.name: qsTr("Volume")

                    readonly property real ratio: Math.min(1, Math.max(0, Player.volume / 130))

                    function setFromSceneX(sceneX) {
                        const local = volumeSlider.mapFromItem(null, sceneX, 0)
                        Player.setVolumeFromQml(Math.round(Math.max(0, Math.min(1, local.x / volumeSlider.width)) * 130))
                    }

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        height: 2
                        color: Theme.selection
                    }

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width * volumeSlider.ratio
                        height: 2
                        color: Player.volume > 0 ? Theme.accent : Theme.muted
                    }

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    TapHandler {
                        onTapped: (event) => volumeSlider.setFromSceneX(event.scenePosition.x)
                    }

                    DragHandler {
                        target: null
                        onActiveChanged: {
                            if (active)
                                volumeSlider.setFromSceneX(centroid.scenePosition.x)
                        }
                        onCentroidChanged: {
                            if (active)
                                volumeSlider.setFromSceneX(centroid.scenePosition.x)
                        }
                    }

                    WheelHandler {
                        onWheel: (event) => Player.setVolumeFromQml(Player.volume + (event.angleDelta.y > 0 ? 5 : -5))
                    }
                }

                Text {
                    text: Player.volume
                    color: Player.volume > 0 ? Theme.subtle : Theme.red
                    font.family: Theme.fontFamily
                    font.pixelSize: 11
                    Accessible.role: Accessible.Button
                    Accessible.name: Player.volume > 0 ? qsTr("Mute") : qsTr("Unmute")
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: Player.toggleMute() }
                }
            }

            Text {
                text: "queue " + bar.queueCount
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                    onTapped: (event) => {
                        // Middle click empties the queue, which is the one operation
                        // that needs a confirmation-free shortcut.
                        if (event.button === Qt.MiddleButton)
                            bar.clearQueueRequested()
                        else
                            bar.queueRequested()
                    }
                }
                // Scroll to empty it? No: a scroll on a label that also navigates
                // is how a queue gets wiped by accident.
            }

            // The visualizer, next to the other secondary controls. Accent while
            // its window is open, so the bar says what is on screen.
            Text {
                text: "viz"
                color: bar.visualizerOpen ? Theme.accent : Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                font.letterSpacing: 1
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Milkdrop visualizer")
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.visualizerRequested() }
            }

            Text {
                text: "?"
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 14
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Keyboard shortcuts")
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.helpRequested() }
            }
        }
    }

    // One transport control: a fixed hit area with a glyph centred in it, and a
    // hover block so the target is visible before it is clicked.
    component TransportButton: Item {
        id: button

        property string glyph: ""
        property bool accent: false
        property int glyphSize: 16
        property string accessibleName: ""
        signal activated()

        Accessible.role: Accessible.Button
        Accessible.name: button.accessibleName

        implicitWidth: 34
        implicitHeight: 34

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius
            color: hover.hovered ? Theme.selection : "transparent"
        }

        Text {
            anchors.centerIn: parent
            text: button.glyph
            color: button.accent ? Theme.accent : Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: button.glyphSize
        }

        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: button.activated() }
    }
}
