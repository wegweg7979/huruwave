import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import huruwave

// One row in a list. Uses Item as its root, never ItemView, and lays its content
// out with a RowLayout: the previous hand arithmetic
// (`row.width - 20 - 20 - 22 - 14 - durationText.width - 14 - theme.radius`)
// made the title column's width depend on a corner radius.
//
// Right-click opens the row's own menu, which is where "play next" and "add to
// the queue" live -- the two things a player must be able to do without
// replacing the queue it is already playing from.
Item {
    id: row

    property int index: -1
    property string title: ""
    property string artist: ""
    property string duration: ""
    property bool playing: false
    property bool selected: false
    // False for a catalog row with nothing to play (an Apple track with no
    // preview, a DRM-locked SoundCloud upload): the row still shows, but it offers
    // its web page instead of a play triangle, so the UI never promises audio it
    // cannot deliver.
    property bool playable: true
    // Queue rows can be removed from it; results rows cannot.
    property bool removable: false
    property string webUrl: ""
    // Catalog identity of the row, for the album/radio menu entries. albumId
    // is an Apple catalog id or a YouTube Music playlist (album) id.
    property string albumId: ""
    property string trackSource: ""
    property string trackId: ""

    signal activated()
    signal playNextRequested()
    signal enqueueRequested()
    signal removeRequested()
    signal openPageRequested()
    signal albumRequested()
    signal radioRequested()

    height: 46

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: row.playing ? "#26" + Theme.accent.substring(1)
                           : (hover.hovered || row.selected ? Theme.selection : "transparent")

        // The playing row gets the accent bar too, so the current track is
        // findable at a glance in a long list.
        Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: 2
            height: parent.height - 12
            color: row.playing ? Theme.accent : "transparent"
        }
    }

    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        anchors.verticalCenter: parent.verticalCenter
        spacing: 14

        Text {
            Layout.preferredWidth: 22
            text: row.playing ? "▶" : (row.playable ? (row.index + 1) : "↗")
            color: row.playing ? Theme.accent : Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 11
            horizontalAlignment: Text.AlignRight
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Text {
                Layout.fillWidth: true
                text: row.title
                color: row.playing ? Theme.accent : Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: 13
                elide: Text.ElideRight
            }

            Text {
                Layout.fillWidth: true
                visible: row.artist.length > 0
                text: row.artist
                color: Theme.subtle
                font.family: Theme.fontFamily
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }

        Text {
            text: row.duration
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 11
        }
    }

    Menu {
        id: context

        MenuItem {
            text: qsTr("Play")
            enabled: row.playable
            onTriggered: row.activated()
        }
        MenuItem {
            text: qsTr("Play next")
            enabled: row.playable
            onTriggered: row.playNextRequested()
        }
        MenuItem {
            text: qsTr("Add to queue")
            enabled: row.playable
            onTriggered: row.enqueueRequested()
        }
        MenuItem {
            text: qsTr("Remove from queue")
            visible: row.removable
            onTriggered: row.removeRequested()
        }
        MenuItem {
            text: qsTr("Play radio from here")
            visible: row.playable && row.trackSource === "ytmusic" && row.trackId.length > 0
            onTriggered: row.radioRequested()
        }
        MenuItem {
            text: qsTr("Open album")
            visible: row.albumId.length > 0
            onTriggered: row.albumRequested()
        }
        MenuSeparator { visible: row.webUrl.length > 0 }
        MenuItem {
            text: qsTr("Open its page in the browser")
            visible: row.webUrl.length > 0
            onTriggered: row.openPageRequested()
        }
    }

    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler {
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onTapped: (event) => {
            if (event.button === Qt.RightButton) {
                // Anchored to the click, not to the cursor: a menu opened at the
                // row's own origin lands in the wrong place in a scrolled list.
                context.x = event.position.x
                context.y = event.position.y + row.height
                context.open()
            } else {
                row.activated()
            }
        }
    }
}
