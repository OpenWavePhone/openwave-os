import QtQuick
import OpenWave.Fonts 1.0

Rectangle {
    id: key

    property alias text: label.text
    property string name: text
    property color fill: "#14ffffff"
    signal clicked()

    radius: Math.min(width, height) * 0.2
    color: fill
    Accessible.role: Accessible.Button
    Accessible.name: name
    Accessible.onPressAction: key.clicked()

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        color: "white"
        opacity: tap.pressed ? 0.2 : 0
    }
    Text {
        id: label
        anchors.centerIn: parent
        color: "white"
        font.family: Fonts.family
        font.weight: Font.Light
        font.pixelSize: Math.round(Math.min(key.width, key.height) * 0.42)
    }
    TapHandler {
        id: tap
        gesturePolicy: TapHandler.ReleaseWithinBounds
        onTapped: key.clicked()
    }
}
