import QtQuick
import OpenWave.QuickMenu as Applets

Applets.Applet {
    readonly property string state: Applets.System.ethernetState
    title: qsTr("Ethernet")
    icon: Qt.resolvedUrl("icon.svg")
    available: Applets.System.ethernetAvailable
    active: available && state === "Connected"
    busy: available && state === "Connecting"
    interactive: false
    statusText: !available ? qsTr("No Ethernet adapter")
        : state === "Connected" ? qsTr("Connected")
        : state === "Connecting" ? qsTr("Connecting")
        : state === "NoCable" ? qsTr("No cable") : qsTr("Not connected")
}
