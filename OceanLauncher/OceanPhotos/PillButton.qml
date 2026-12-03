import QtQuick
import QtQuick.Controls
import OpenWave.Fonts 1.0

AbstractButton {
    id: control
    property bool strong: false
    width: Math.max(170, label.implicitWidth + 48); height: 76
    opacity: enabled ? 1 : 0.5
    background: Rectangle { radius: 24; color: control.strong ? "#dbffffff" : "#33ffffff"; scale: control.down ? 0.96 : 1 }
    contentItem: Text {
        id: label
        text: control.text; color: control.strong ? "#1b2226" : "white"
        font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
    }
}
