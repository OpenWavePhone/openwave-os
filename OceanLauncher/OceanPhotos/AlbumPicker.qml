import QtQuick
import QtQuick.Controls
import OpenWave.Controls 1.0
import OpenWave.Fonts 1.0

Item {
    id: picker
    property bool shown: false
    property var names: []
    property bool reducedMotion: false
    readonly property int duration: reducedMotion ? 0 : (shown ? 220 : 160)
    signal picked(string name)
    signal dismissed()
    visible: panel.opacity > 0
    onShownChanged: if (shown) field.text = ""

    Rectangle {
        anchors.fill: parent; color: "#80080c0e"
        opacity: panel.opacity
        MouseArea { anchors.fill: parent; enabled: picker.shown; onClicked: picker.dismissed() }
    }
    Rectangle {
        id: panel
        x: 56; width: parent.width - 112
        height: content.implicitHeight + 64
        anchors.verticalCenter: parent.verticalCenter
        radius: 42; color: "#80969fa6"
        opacity: picker.shown ? 1 : 0
        transform: Scale { origin.x: panel.width / 2; origin.y: panel.height / 2; yScale: picker.shown || picker.reducedMotion ? 1 : 0.02
            Behavior on yScale { NumberAnimation { duration: picker.duration; easing.type: picker.shown ? Easing.OutCubic : Easing.InCubic } } }
        Behavior on opacity { NumberAnimation { duration: picker.duration; easing.type: picker.shown ? Easing.OutCubic : Easing.InCubic } }
        MouseArea { anchors.fill: parent }
        Column {
            id: content
            x: 36; y: 32; width: parent.width - 72; spacing: 12
            Text { text: qsTr("Add to album"); color: "white"; font.family: Fonts.family; font.pixelSize: 46; font.weight: Font.ExtraLight }
            ListView {
                width: parent.width; height: Math.min(contentHeight, 360); clip: true
                model: picker.names; boundsBehavior: Flickable.StopAtBounds
                delegate: AbstractButton {
                    required property string modelData
                    width: ListView.view.width; height: 72
                    Accessible.name: modelData
                    onClicked: picker.picked(modelData)
                    background: Rectangle { radius: 20; color: parent.down ? "#20ffffff" : "transparent" }
                    contentItem: Text { text: modelData; color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; leftPadding: 12 }
                }
            }
            WRTextField {
                id: field
                objectName: "galleryNewAlbumName"
                width: parent.width; height: 70
                placeholderText: qsTr("New album name"); color: "white"
                fontPixelSize: 32; fontWeight: Font.Light
                maximumLength: 64
                background: Rectangle { color: "transparent"; Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: "#b3ffffff" } }
                onAccepted: if (text.trim().length) picker.picked(text.trim())
            }
            Row {
                anchors.right: parent.right; spacing: 14
                PillButton { text: qsTr("Cancel"); onClicked: picker.dismissed() }
                PillButton { text: qsTr("Create"); strong: true; enabled: field.text.trim().length > 0; onClicked: picker.picked(field.text.trim()) }
            }
        }
    }
}
