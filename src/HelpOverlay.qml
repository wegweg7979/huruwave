import QtQuick
import QtQuick.Layouts
import huruwave

// `?` shows every shortcut, the way the rest of the desktop does it. Clicking
// anywhere closes it.
Rectangle {
    id: overlay

    color: "#e6" + Theme.darkerBackground.substring(1)

    MouseArea {
        anchors.fill: parent
        onClicked: overlay.visible = false
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 120, 560)
        spacing: 14

        Text {
            text: qsTr("KEYS")
            color: Theme.accent
            font.family: Theme.fontFamily
            font.pixelSize: 12
            font.letterSpacing: 3
            font.bold: true
        }

        Repeater {
            model: [
                ["Space", qsTr("play / pause")],
                ["←  →", qsTr("seek 5 seconds")],
                ["Ctrl + ←  →", qsTr("previous / next track")],
                ["↑  ↓", qsTr("move through the list")],
                ["Enter", qsTr("play the selected row")],
                ["Ctrl + L", qsTr("jump to the search box")],
                ["M", qsTr("mute / unmute")],
                ["+  -", qsTr("volume up / down")],
                ["F", qsTr("the full track of an Apple preview, in-window")],
                ["V", qsTr("the Milkdrop visualizer, in its own window (F11 there for full screen)")],
                ["Click a list row", qsTr("play it, and load the list as the queue")],
                ["Right-click a row", qsTr("play next, add to queue, radio, album, its page")],
                ["Load more results", qsTr("next page of an Apple/SoundCloud search")],
                ["Middle-click the queue count", qsTr("empty the queue")],
                ["Drop files", qsTr("queue local files")],
                ["Esc", qsTr("close this, or the Apple panel")],
                ["?", qsTr("this list")],
                ["Ctrl + Q", qsTr("quit")]
            ]

            delegate: RowLayout {
                Layout.fillWidth: true
                spacing: 20

                Text {
                    Layout.preferredWidth: 190
                    text: modelData[0]
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: 12
                }

                Text {
                    Layout.fillWidth: true
                    text: modelData[1]
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }
        }
    }
}
