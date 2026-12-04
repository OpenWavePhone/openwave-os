import QtQuick
import QtQuick.Shapes

FocusScope {
    id: root

    property url wallpaperSource
    property int wallpaperFillMode: Image.PreserveAspectCrop
    property string fontFamily: "Source Sans Pro"
    property color accent: "#00b2ff"
    property bool reduceMotion: false

    property bool open: false
    property bool dragging: false
    property bool committed: false
    property string committedAction: ""
    property real level: restLevel

    readonly property real restLevel: 150
    readonly property real maximumLevel: 540
    readonly property real offscreenLevel: 720
    readonly property real unit: Math.min(width / 390, height / 694)
    readonly property real verticalUnit: height / 694
    readonly property var stops: [
        { action: "lock", label: qsTr("Lock"), release: qsTr("Let go to lock"), at: 270 },
        { action: "reboot", label: qsTr("Restart"), release: qsTr("Let go to restart"), at: 395 },
        { action: "poweroff", label: qsTr("Power off"), release: qsTr("Let go to power off"), at: 520 }
    ]
    readonly property int stopIndex: {
        let index = -1
        for (let i = 0; i < stops.length; ++i)
            if (level >= stops[i].at - 12)
                index = i
        return index
    }
    readonly property color accentInk: accent.hslLightness > 0.55 ? "#08161f" : "white"

    signal chosen(string action)
    signal dismissed()

    visible: open
    enabled: open

    function show() {
        if (open)
            return
        commitTimer.stop()
        committed = false
        committedAction = ""
        dragging = false
        level = restLevel
        open = true
        forceActiveFocus()
    }

    function close() {
        if (!open || committed)
            return
        reset()
        dismissed()
    }

    function reset() {
        commitTimer.stop()
        open = false
        committed = false
        committedAction = ""
        dragging = false
        level = restLevel
    }

    function step(delta) {
        if (!open || committed || dragging)
            return
        const index = Math.max(-1, Math.min(stops.length - 1, stopIndex + delta))
        level = index < 0 ? restLevel : stops[index].at
    }

    function release() {
        dragging = false
        if (committed)
            return
        if (stopIndex < 0) {
            level = restLevel
            return
        }
        committed = true
        committedAction = stops[stopIndex].action
        level = offscreenLevel
        commitTimer.restart()
    }

    Keys.onEscapePressed: close()
    Keys.onPressed: event => event.accepted = true

    Timer {
        id: commitTimer
        interval: root.reduceMotion ? 80 : 520
        onTriggered: root.chosen(root.committedAction)
    }

    Behavior on level {
        enabled: root.open && !root.dragging && !root.reduceMotion
        NumberAnimation {
            duration: 420
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.22, 0.8, 0.3, 1, 1, 1]
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }

    Image {
        anchors.fill: parent
        source: root.wallpaperSource
        fillMode: root.wallpaperFillMode
        asynchronous: true
        cache: true
    }

    Rectangle {
        anchors.fill: parent
        color: "#73040c16"
    }

    Rectangle {
        objectName: "powerSheet"
        width: parent.width
        height: root.level * root.verticalUnit
        color: "#eb05101e"
    }

    Item {
        y: root.level * root.verticalUnit
        width: parent.width
        height: 30 * root.unit
        clip: true

        Shape {
            id: wave
            width: parent.width * 2
            height: parent.height
            preferredRendererType: Shape.CurveRenderer
            transform: Scale {
                xScale: root.width / 390
                yScale: root.unit
            }

            ShapePath {
                strokeWidth: -1
                fillColor: "#eb05101e"
                PathSvg {
                    path: "M0 0H780V12q-48.75 18-97.5 0t-97.5 0t-97.5 0t-97.5 0t-97.5 0t-97.5 0t-97.5 0t-97.5 0Z"
                }
            }

            NumberAnimation on x {
                from: 0
                to: -root.width
                duration: 5000
                loops: Animation.Infinite
                running: root.open && !root.reduceMotion
            }
        }
    }

    Text {
        objectName: "powerHint"
        y: 64 * root.verticalUnit
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        visible: !root.committed
        text: root.stopIndex < 0 ? qsTr("Pull the tide down") : root.stops[root.stopIndex].release
        color: "white"
        font.family: root.fontFamily
        font.pixelSize: 18 * root.unit
        font.weight: Font.Light
    }

    Repeater {
        model: root.stops

        Item {
            id: mark
            required property var modelData
            required property int index
            readonly property bool current: root.stopIndex === index
            anchors.fill: parent
            visible: !root.committed

            Shape {
                x: 24 * root.unit
                y: (mark.modelData.at + 38) * root.verticalUnit
                width: root.width - 48 * root.unit
                height: 2

                ShapePath {
                    strokeColor: "#8cffffff"
                    strokeWidth: 1.5 * root.unit
                    strokeStyle: ShapePath.DashLine
                    dashPattern: [3, 3]
                    fillColor: "transparent"
                    PathLine { x: root.width - 48 * root.unit; y: 0 }
                }
            }

            Rectangle {
                objectName: "powerStop_" + mark.modelData.action
                x: parent.width - width - 24 * root.unit
                y: (mark.modelData.at + 38) * root.verticalUnit - height / 2
                width: Math.max(116 * root.unit, chipText.implicitWidth + 32 * root.unit)
                height: 44 * root.unit
                radius: height / 2
                color: mark.current ? root.accent : "#1b2f42"

                Text {
                    id: chipText
                    anchors.centerIn: parent
                    text: mark.modelData.label
                    color: mark.current ? root.accentInk : "white"
                    font.family: root.fontFamily
                    font.pixelSize: 15 * root.unit
                }
            }
        }
    }

    Rectangle {
        id: handle
        objectName: "powerHandle"
        x: 44 * root.unit
        y: (root.level + 38) * root.verticalUnit - height / 2
        width: 76 * root.unit
        height: width
        radius: width / 2
        color: root.accent
        visible: !root.committed

        Shape {
            width: 24
            height: 24
            anchors.centerIn: parent
            scale: 30 * root.unit / 24
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeColor: root.accentInk
                strokeWidth: 2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg { path: "M5 8l7 6 7-6M5 14l7 6 7-6" }
            }
        }

        MouseArea {
            id: pull
            objectName: "powerPull"
            property real startPointer: 0
            property real startLevel: 0
            anchors.fill: parent
            preventStealing: true

            onPressed: mouse => {
                startPointer = pull.mapToItem(root, mouse.x, mouse.y).y
                startLevel = root.level
                root.dragging = true
            }
            onPositionChanged: mouse => {
                if (!root.dragging)
                    return
                const moved = pull.mapToItem(root, mouse.x, mouse.y).y - startPointer
                root.level = Math.max(root.restLevel, Math.min(root.maximumLevel,
                    startLevel + moved / root.verticalUnit))
            }
            onReleased: root.release()
            onCanceled: {
                root.dragging = false
                if (!root.committed)
                    root.level = root.restLevel
            }
        }
    }

    Rectangle {
        objectName: "powerClose"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24 * root.unit
        width: 120 * root.unit
        height: 48 * root.unit
        radius: height / 2
        visible: !root.committed
        color: "#b305101e"
        border.width: Math.max(1, root.unit)
        border.color: "#b7c8d6"

        Text {
            anchors.centerIn: parent
            text: qsTr("Close")
            color: "white"
            font.family: root.fontFamily
            font.pixelSize: 15 * root.unit
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.close()
        }
    }

    Text {
        objectName: "powerResult"
        anchors.centerIn: parent
        visible: root.committed && root.committedAction !== "lock"
        text: root.committedAction === "reboot" ? qsTr("Restarting") : qsTr("Powering off")
        color: "#c8d6e2"
        font.family: root.fontFamily
        font.pixelSize: 24 * root.unit
        font.weight: Font.Light
    }
}
