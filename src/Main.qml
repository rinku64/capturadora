import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Capturadora

ApplicationWindow {
    id: win
    width: 1280
    height: 720
    minimumWidth: 480
    minimumHeight: 270
    visible: true
    // Starts filling the screen like a game would; Super+F (Omarchy's own
    // full-screen key) takes it out and back.
    visibility: Window.FullScreen
    title: "Capturadora"
    color: "black"
    font.family: "monospace"   // Omarchy's font, whatever the user picked (omarchy font)

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool infoVisible: false
    property real shownDelay: 0

    // A panel drawn like Omarchy's own popups: the theme's background, a
    // two-pixel accent border, Hyprland's rounding, 16 px of padding.
    component Card: Rectangle {
        default property alias content: inner.data
        width: inner.childrenRect.width + 32
        height: inner.childrenRect.height + 32
        radius: theme.radius
        color: Qt.alpha(theme.background, 0.97)
        border.color: theme.accent
        border.width: 2
        Item { id: inner; x: 16; y: 16; width: childrenRect.width; height: childrenRect.height }
    }

    // One line of the numbers panel: a Nerd Font glyph and its text. A line
    // whose number changes gets a `sample` with the widest value it can show,
    // so the card keeps its size while the digits change.
    component InfoLine: Row {
        id: line
        property string glyph
        property string text
        property string sample
        property bool strong: false
        spacing: 12
        TextMetrics { id: widest; font: value.font; text: line.sample }
        Label {
            width: 18
            horizontalAlignment: Text.AlignHCenter
            text: parent.glyph
            font.pixelSize: 16
            color: theme.accent
        }
        Label {
            id: value
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(implicitWidth, Math.ceil(widest.advanceWidth))
            text: parent.text
            font.pixelSize: parent.strong ? 14 : 13
            font.bold: parent.strong
            font.features: { "tnum": 1 }
            color: parent.strong ? theme.foreground : Qt.alpha(theme.foreground, 0.8)
        }
    }

    // Keys only work while the window has focus, so none of them collide with
    // Omarchy's: closing and full screen stay on Super+W and Super+F. The
    // volume shows in Omarchy's own on-screen display.
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Esc"; context: Qt.ApplicationShortcut; enabled: win.helpVisible; onActivated: win.helpVisible = false }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "M"; context: Qt.ApplicationShortcut; onActivated: { audio.toggleMute(); audio.showOsd() } }
    Shortcut { sequence: "Up"; context: Qt.ApplicationShortcut; autoRepeat: true; onActivated: { audio.nudge(0.05); audio.showOsd() } }
    Shortcut { sequence: "Down"; context: Qt.ApplicationShortcut; autoRepeat: true; onActivated: { audio.nudge(-0.05); audio.showOsd() } }
    Shortcut { sequence: "I"; context: Qt.ApplicationShortcut; onActivated: win.infoVisible = !win.infoVisible }

    // Measured each time a frame reaches the screen, only while the numbers
    // are showing: how long ago the card captured what is now on screen.
    // Shown as the average of each half second, so it can be read.
    property real delaySum: 0
    property int delayCount: 0
    Connections {
        target: win
        enabled: win.infoVisible && capture.state === "live"
        function onFrameSwapped() { win.delaySum += capture.frameAge(); win.delayCount++ }
    }
    Timer {
        interval: 500
        repeat: true
        running: win.infoVisible
        onTriggered: {
            if (win.delayCount > 0)
                win.shownDelay = win.delaySum / win.delayCount
            win.delaySum = 0
            win.delayCount = 0
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        CaptureView {
            id: video
            anchors.fill: parent
            source: capture
            visible: capture.state === "live"
        }

        // Nothing to show: say why, quietly, in the middle.
        Column {
            anchors.centerIn: parent
            spacing: 14
            visible: capture.state !== "live"

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 10; height: 10; radius: 5
                color: capture.state === "error" || capture.state === "busy" ? "#e5534b" : theme.accent
                SequentialAnimation on opacity {
                    running: capture.state === "searching" || capture.state === "nosignal"
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.25; duration: 900; easing.type: Easing.InOutSine }
                    NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutSine }
                }
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                font.pixelSize: 22
                font.bold: true
                color: theme.foreground
                text: capture.state === "searching" ? qsTr("Capture card not connected")
                    : capture.state === "nosignal" ? qsTr("No signal")
                    : capture.state === "busy" ? qsTr("Capture card in use")
                    : capture.state === "error" ? qsTr("The capture card failed")
                    : ""
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(implicitWidth, win.width - 64)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                font.pixelSize: 13
                color: theme.dimForeground
                text: capture.state === "searching" ? qsTr("Plug in the Elgato HD60 S. It will show up here on its own.")
                    : capture.state === "nosignal" ? qsTr("Turn on the console or check the HDMI cable.")
                    : capture.state === "busy" ? qsTr("Another program is using it. Close it and the picture will come back.")
                    : capture.detail
            }
        }

        // Live numbers, to check it really is real time (I).
        Card {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 24
            visible: win.infoVisible

            Column {
                spacing: 10
                InfoLine { glyph: "󰍹"; strong: true; text: capture.state === "live" ? capture.mode : qsTr("No picture") }
                InfoLine {
                    visible: capture.state === "live"
                    glyph: "󰓅"
                    text: qsTr("%1 fps").arg(capture.fps.toLocaleString(Qt.locale(), 'f', 1))
                    sample: qsTr("%1 fps").arg((888.8).toLocaleString(Qt.locale(), 'f', 1))
                }
                InfoLine {
                    visible: capture.state === "live"
                    glyph: "󰔛"
                    text: qsTr("%1 ms to the screen").arg(win.shownDelay.toLocaleString(Qt.locale(), 'f', 1))
                    sample: qsTr("%1 ms to the screen").arg((88.8).toLocaleString(Qt.locale(), 'f', 1))
                }
                InfoLine {
                    visible: video.path !== ""
                    glyph: "󰢮"
                    text: video.path === "direct" ? qsTr("GPU reads the card directly") : qsTr("Uploading each frame")
                }
                InfoLine {
                    glyph: audio.active ? "" : ""
                    text: !audio.active ? qsTr("Waiting for the card's sound")
                        : audio.muted ? qsTr("Sound muted")
                        : qsTr("Sound at %1%").arg(Math.round(audio.volume * 100).toLocaleString(Qt.locale(), 'f', 0))
                    sample: qsTr("Sound at %1%").arg((100).toLocaleString(Qt.locale(), 'f', 0))
                }
            }
        }

        // Every shortcut (?).
        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: "#99000000"
            MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }

            Card {
                anchors.centerIn: parent
                Grid {
                    id: keys
                    columns: 2
                    columnSpacing: 32
                    rowSpacing: 12
                    property var rows: [
                        ["Super + F", qsTr("Full screen on or off")],
                        ["Super + W", qsTr("Close")],
                        ["Q", qsTr("Close")],
                        ["↑ ↓", qsTr("Volume")],
                        ["M", qsTr("Mute")],
                        ["I", qsTr("Show frame rate and delay")],
                        ["?", qsTr("Show this list")]
                    ]
                    Repeater {
                        model: keys.rows.length * 2
                        Label {
                            font.pixelSize: 14
                            font.bold: index % 2 === 0
                            color: index % 2 === 0 ? theme.accent : theme.foreground
                            text: keys.rows[Math.floor(index / 2)][index % 2]
                        }
                    }
                }
            }
        }

        // The pointer hides while it rests, like in any video player.
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.NoButton
            cursorShape: idle.running ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: idle.restart()
            Timer { id: idle; interval: 1500 }
        }
    }
}
