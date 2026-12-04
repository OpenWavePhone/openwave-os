import QtQuick
import QtQuick.Shapes

Item {
    id: root

    property int volume: 0
    property string fontFamily: "Source Sans Pro"
    property color accent: "#00b2ff"
    property bool reduceMotion: false
    property bool shown: false
    property real unit: 2

    readonly property int filledSegments: Math.ceil(Math.max(0, Math.min(100, volume)) / 10)

    width: 52 * unit
    height: column.implicitHeight + 20 * unit
    opacity: shown ? 1 : 0
    visible: opacity > 0

    function show() {
        shown = true
        hideTimer.restart()
    }

    function hide() {
        hideTimer.stop()
        shown = false
    }

    Behavior on opacity {
        enabled: !root.reduceMotion
        NumberAnimation { duration: 140 }
    }

    Timer {
        id: hideTimer
        interval: 1800
        onTriggered: root.shown = false
    }

    Rectangle {
        anchors.fill: parent
        radius: 18 * root.unit
        color: "#e0081624"
    }

    Column {
        id: column
        x: 8 * root.unit
        y: 10 * root.unit
        width: 36 * root.unit
        spacing: 3 * root.unit

        Text {
            objectName: "volumePercent"
            width: parent.width
            height: implicitHeight + 5 * root.unit
            horizontalAlignment: Text.AlignHCenter
            text: root.volume + "%"
            color: "white"
            font.family: root.fontFamily
            font.pixelSize: 13 * root.unit
        }

        Repeater {
            model: 10

            Rectangle {
                required property int index
                objectName: "volumeSegment_" + index
                width: column.width
                height: 22 * root.unit
                radius: 4 * root.unit
                color: 10 - index <= root.filledSegments ? root.accent : "#33485a"
            }
        }

        Item {
            width: parent.width
            height: 30 * root.unit

            Shape {
                width: 24
                height: 24
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                scale: 22 * root.unit / 24
                transformOrigin: Item.Bottom
                preferredRendererType: Shape.CurveRenderer

                ShapePath {
                    strokeColor: "white"
                    strokeWidth: 1.8
                    fillColor: "transparent"
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    PathSvg { path: "M11 5 6 9H3v6h3l5 4zM15.5 8.5a5 5 0 0 1 0 7M18.5 5.5a9 9 0 0 1 0 13" }
                }
            }
        }
    }
}
