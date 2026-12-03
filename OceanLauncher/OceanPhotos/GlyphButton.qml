import QtQuick
import QtQuick.Controls
import OpenWave.Fonts 1.0

AbstractButton {
    id: control
    property string kind: "menu"
    property color glyphColor: "white"
    property string caption: ""
    property real glyphSize: 40
    width: 78; height: caption.length ? 92 : 78
    background: Rectangle { radius: 39; color: control.down ? "#20ffffff" : "transparent" }
    contentItem: Item {
        GalleryGlyph {
            anchors.horizontalCenter: parent.horizontalCenter
            y: control.caption.length ? 10 : (parent.height - height) / 2
            width: control.glyphSize; height: control.glyphSize
            kind: control.kind; color: control.glyphColor
        }
        Text {
            visible: control.caption.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom; anchors.bottomMargin: 6
            text: control.caption; color: "white"
            font.family: Fonts.family; font.pixelSize: 22; font.weight: Font.Light
        }
    }
    opacity: enabled ? 1 : 0.4
}
