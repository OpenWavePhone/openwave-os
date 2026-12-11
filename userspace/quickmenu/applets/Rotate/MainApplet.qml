import QtQuick
import OpenWave.QuickMenu as Applets

Applets.Applet {
    title: qsTr("Rotate")
    icon: Qt.resolvedUrl("icon.svg")
    available: true
    active: Applets.System.rotated
    statusText: Applets.System.rotated ? qsTr("Turn the screen upright") : qsTr("Turn the screen sideways")
    onTriggered: Applets.System.rotate()
}
