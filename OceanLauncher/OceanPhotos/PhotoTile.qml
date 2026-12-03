import QtQuick
import OpenWave.Theme 1.0
import QtQuick.Controls
import QtQuick.Effects

AbstractButton {
    id: tile
    required property url photoSource
    property string label: ""
    property bool selecting: false
    property bool selected: false
    property real radius: 12
    property int decodeSize: 480
    property bool reducedMotion: false
    readonly property int popDuration: reducedMotion ? 0 : 160
    Accessible.name: selected ? qsTr("%1, selected").arg(label) : label
    Accessible.role: Accessible.Button
    background: null
    contentItem: Item {
        Rectangle {
            anchors.fill: parent
            radius: frame.radius
            color: "transparent"
            border.width: 5; border.color: Theme.selectionColor
            opacity: tile.selected ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: tile.popDuration } }
        }
        Item {
            id: frame
            property real radius: tile.selected ? 22 : tile.radius
            Behavior on radius { NumberAnimation { duration: tile.popDuration; easing.type: Easing.OutCubic } }
            anchors.fill: parent
            scale: tile.selected ? 0.88 : 1
            Behavior on scale { NumberAnimation { duration: tile.popDuration; easing.type: Easing.OutCubic } }
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software && image.status === Image.Ready
            layer.smooth: true
            layer.effect: MultiEffect { maskEnabled: true; maskSource: roundedMask }
            Rectangle { anchors.fill: parent; color: "#24454e53"; visible: image.status !== Image.Ready }
            Image {
                id: image
                anchors.fill: parent
                source: tile.photoSource
                sourceSize: Qt.size(tile.decodeSize, tile.decodeSize)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true; smooth: true; autoTransform: true
                opacity: tile.down ? 0.75 : 1
                Behavior on opacity { NumberAnimation { duration: 100 } }
            }
        }
        Rectangle {
            x: 14; y: 14; width: 44; height: 44; radius: 22
            color: tile.selected ? Theme.selectionColor : "#59000000"
            border.color: "white"; border.width: 2
            opacity: tile.selecting ? 1 : 0
            scale: tile.selecting ? 1 : 0.4
            Behavior on opacity { NumberAnimation { duration: tile.popDuration } }
            Behavior on scale { NumberAnimation { duration: tile.popDuration; easing.type: Easing.OutBack } }
            GalleryGlyph { anchors.centerIn: parent; width: 32; height: 32; kind: "check"; color: "#12181b"; visible: tile.selected }
        }
    }
    Item {
        id: roundedMask
        width: tile.width; height: tile.height
        visible: false; layer.enabled: true; layer.smooth: true
        Rectangle { anchors.fill: parent; radius: frame.radius; color: "white" }
    }
}
