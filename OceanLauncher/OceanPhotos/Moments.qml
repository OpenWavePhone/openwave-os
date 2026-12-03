import QtQuick
import QtQuick.Controls
import OpenWave.Fonts 1.0

Item {
    id: moments
    property var items: []
    property bool open: false
    property bool paused: false
    property bool reducedMotion: false
    property int position: 0
    property real progress: 0
    property bool front: true
    readonly property int period: 3400
    readonly property var photo: items[position] || ({})
    signal closeRequested()
    visible: opacity > 0
    opacity: open ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: moments.reducedMotion ? 0 : 220; easing.type: Easing.InOutQuad } }

    function start(at) {
        position = Math.max(0, at)
        paused = false
        front = true
        first.source = photo.url || ""
        second.source = ""
        first.drift()
        open = true
        clock.restart()
        caption.opacity = 1
        caption.rise = 0
    }
    function show(next) {
        position = (next + items.length) % items.length
        front = !front
        const layer = front ? first : second
        layer.source = photo.url || ""
        layer.drift()
        clock.restart()
        if (!reducedMotion) arrive.restart()
    }
    onOpenChanged: if (!open) { clock.stop(); drift.stop() }
    onPausedChanged: {
        if (paused) { clock.pause(); if (first.motion.running) first.motion.pause(); if (second.motion.running) second.motion.pause() }
        else { if (clock.paused) clock.resume(); if (first.motion.paused) first.motion.resume(); if (second.motion.paused) second.motion.resume() }
    }

    NumberAnimation {
        id: clock
        target: moments; property: "progress"; from: 0; to: 1; duration: moments.period
        onFinished: if (moments.open && moments.items.length > 1) moments.show(moments.position + 1)
    }
    Timer { id: drift }
    Rectangle { anchors.fill: parent; color: "#0c1114" }

    component Layer: Image {
        id: layer
        property bool shown: false
        property alias motion: movement
        property bool alternate: false
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop; asynchronous: true; autoTransform: true
        sourceSize: Qt.size(1600, 1600)
        opacity: shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: moments.reducedMotion ? 0 : 600; easing.type: Easing.InOutQuad } }
        function drift() {
            movement.stop()
            alternate = moments.position % 2 === 1
            scale = alternate ? 1.16 : 1.02
            if (!moments.reducedMotion) movement.start()
            else scale = 1
        }
        NumberAnimation { id: movement; target: layer; property: "scale"; to: layer.alternate ? 1.02 : 1.16; duration: moments.period + 600 }
    }
    Layer { id: first; shown: moments.front }
    Layer { id: second; shown: !moments.front }

    AbstractButton {
        anchors.fill: parent
        Accessible.name: moments.paused ? qsTr("Play slideshow") : qsTr("Pause slideshow")
        onClicked: moments.paused = !moments.paused
        background: null
    }
    Rectangle {
        anchors.centerIn: parent; width: 150; height: 150; radius: 75; color: "#8028302f"
        opacity: moments.paused ? 1 : 0
        scale: moments.paused ? 1 : 0.6
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        GalleryGlyph { anchors.centerIn: parent; width: 70; height: 70; kind: "pause" }
    }
    Row {
        id: bars
        x: 36; y: 24; width: parent.width - 72; spacing: 10
        readonly property int shown: Math.min(12, moments.items.length)
        readonly property int first: Math.max(0, Math.min(moments.position - shown + 1, moments.items.length - shown))
        Repeater {
            model: bars.shown
            Rectangle {
                required property int index
                readonly property int slot: bars.first + index
                width: (bars.width - (bars.shown - 1) * bars.spacing) / bars.shown; height: 3; color: "#4dffffff"
                Rectangle {
                    height: 3; color: "white"
                    width: parent.width * (parent.slot < moments.position ? 1 : parent.slot === moments.position ? moments.progress : 0)
                }
            }
        }
    }
    GlyphButton { x: parent.width - 94; y: 48; kind: "close"; Accessible.name: qsTr("Close slideshow"); onClicked: moments.closeRequested() }
    SequentialAnimation {
        id: arrive
        PropertyAction { target: caption; property: "opacity"; value: 0 }
        PropertyAction { target: caption; property: "rise"; value: 18 }
        PauseAnimation { duration: 200 }
        ParallelAnimation {
            NumberAnimation { target: caption; property: "opacity"; to: 1; duration: 220; easing.type: Easing.InOutQuad }
            NumberAnimation { target: caption; property: "rise"; to: 0; duration: 280; easing.type: Easing.OutCubic }
        }
    }
    Column {
        id: caption
        property real rise: 0
        x: 48; anchors.bottom: parent.bottom; anchors.bottomMargin: 70 - rise; width: parent.width - 96
        Text {
            width: parent.width; elide: Text.ElideRight
            text: moments.photo.album || ""; color: "white"; style: Text.Raised; styleColor: "#80000000"
            font.family: Fonts.family; font.pixelSize: 68; font.weight: Font.ExtraLight
        }
        Text {
            text: moments.photo.timestamp || ""; color: "white"; style: Text.Raised; styleColor: "#80000000"
            font.family: Fonts.family; font.pixelSize: 28; font.weight: Font.Light
        }
    }
}
