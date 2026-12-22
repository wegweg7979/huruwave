import QtQuick
import QtQuick.Layouts
import huruwave

// The left rail: what to browse, and which catalog the search box talks to.
// Deliberately words, not icons -- Omarchy's own apps label things and keep the
// typography doing the work.
Rectangle {
    id: sidebar

    signal searchRequested()
    signal providerSelected(string name)
    signal playlistRequested(string id, string title)
    signal queueRequested()

    // Which pane is live, driven from the window so the rail can never disagree
    // with what the list is showing. It used to keep its own index, which meant a
    // queue opened from the transport bar left SEARCH highlighted.
    property string activeView: "search"
    property string activeProvider: "ytmusic"
    property string activePlaylistId: ""
    // Narrow-window rail: labels and the cookie paragraph hide, the rows stay
    // tappable strips. Driven from Main.qml's width.
    property bool compact: false

    color: Theme.darkBackground

    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: Theme.selection
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 0
        spacing: 0

        // Wordmark. The dot is the one piece of motion in the rail: it lights up
        // while something is playing.
        RowLayout {
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            Layout.topMargin: 22
            Layout.bottomMargin: 26
            spacing: 10

            Rectangle {
                width: 8
                height: 8
                radius: 4
                color: Player.playing ? Theme.accent : Theme.muted
                Behavior on color { ColorAnimation { duration: 200 } }
            }

            Text {
                visible: !sidebar.compact
                text: "HURUWAVE"
                color: Theme.brightForeground
                font.family: Theme.fontFamily
                font.pixelSize: 14
                font.letterSpacing: 4
                font.bold: true
            }
        }

        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("SEARCH")
            active: sidebar.activeView === "search"
            onActivated: sidebar.searchRequested()
        }
        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("YOUR LIKES")
            active: sidebar.activeView === "playlist" && sidebar.activePlaylistId === "LM"
            onActivated: sidebar.playlistRequested("LM", qsTr("Liked Music"))
        }
        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("WATCH LATER")
            active: sidebar.activeView === "playlist" && sidebar.activePlaylistId === "WL"
            onActivated: sidebar.playlistRequested("WL", qsTr("Watch Later"))
        }
        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("QUEUE")
            active: sidebar.activeView === "queue"
            onActivated: sidebar.queueRequested()
        }

        // The catalog the search box is pointed at. It lives in the rail rather
        // than in the header because the header has to hold a text field: three
        // more words beside it is what made that row overflow in the first place.
        Item { Layout.preferredHeight: 22 }

        Text {
            visible: !sidebar.compact
            Layout.leftMargin: 22
            Layout.bottomMargin: 8
            text: qsTr("SEARCH IN")
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 10
            font.letterSpacing: 2
        }

        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("YT MUSIC")
            active: sidebar.activeProvider === "ytmusic"
            onActivated: sidebar.providerSelected("ytmusic")
        }
        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("APPLE MUSIC")
            active: sidebar.activeProvider === "apple"
            onActivated: sidebar.providerSelected("apple")
        }
        SidebarItem {
            Layout.fillWidth: true
            compact: sidebar.compact
            label: qsTr("SOUNDCLOUD")
            active: sidebar.activeProvider === "soundcloud"
            onActivated: sidebar.providerSelected("soundcloud")
        }

        Item { Layout.fillHeight: true }

        // Where the account comes from. If the cookie source is empty the app is
        // browsing anonymously, and saying so is better than showing an empty
        // playlist with no explanation. The colour comes from a bool, not from
        // searching this string for "signed in": that broke on translation.
        Text {
            visible: !sidebar.compact
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            Layout.bottomMargin: 6
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            // The truth about the cookie source, worked out by reading it. A
            // cookies file that exists is not a signed-in session: this machine's
            // export held only visitor cookies, every `SID` dropped, so saying
            // "signed in" here is what made a broken account look fine.
            text: YtMusic.cookieStatus
            color: YtMusic.cookieOk ? Theme.subtle : Theme.yellow
            font.family: Theme.fontFamily
            font.pixelSize: 10
            lineHeight: 1.35
        }

        // Re-read the cookie source without restarting: signing in (or
        // exporting cookies) in the browser while huruwave runs used to wait
        // for the next launch to be noticed.
        Text {
            visible: !sidebar.compact
            Layout.leftMargin: 20
            Layout.bottomMargin: 18
            text: qsTr("REFRESH SESSION")
            color: Theme.subtle
            font.family: Theme.fontFamily
            font.pixelSize: 10
            font.letterSpacing: 2
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Refresh cookie session")
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: YtMusic.refreshCookieSource() }
        }
    }

    // Inline component: one rail row. Written here because the rail is the only
    // place that uses it.
    component SidebarItem: Item {
        id: item
        implicitHeight: 38

        property string label: ""
        property bool active: false
        property bool compact: false
        signal activated()

        Accessible.role: Accessible.Button
        Accessible.name: item.label

        Rectangle {
            anchors.fill: parent
            color: hover.hovered ? Theme.selection : "transparent"

            // The active row is marked by a 2px accent bar, the way Omarchy marks
            // the focused item, rather than by a filled block.
            Rectangle {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 2
                height: parent.height - 12
                color: item.active ? Theme.accent : "transparent"
            }
        }

        Text {
            visible: !item.compact
            anchors.left: parent.left
            anchors.leftMargin: 22
            anchors.verticalCenter: parent.verticalCenter
            text: item.label
            color: item.active ? Theme.accent : Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 12
            font.letterSpacing: 2
        }

        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: item.activated() }
    }
}
