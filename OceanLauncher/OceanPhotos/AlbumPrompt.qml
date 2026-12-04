import QtQuick
import OpenWave.Controls 1.0
import OpenWave.Fonts 1.0

Item {
    id: prompt
    property string mode: ""
    property string albumName: ""
    property string error: ""
    property bool reducedMotion: false
    readonly property bool shown: mode.length > 0
    readonly property bool asksName: shownMode !== "delete"
    property string shownMode: "new"
    readonly property int duration: reducedMotion ? 0 : (shown ? 220 : 160)
    signal confirmed(string name)
    signal dismissed()
    signal edited()
    visible: panel.opacity > 0
    onModeChanged: {
        if (!mode.length) { field.focus = false; return }
        shownMode = mode
        field.text = mode === "rename" ? albumName : ""
        if (mode !== "delete") field.forceActiveFocus()
        else field.focus = false
    }
    function confirm() {
        if (!shown || (asksName && !field.text.trim().length)) return
        confirmed(asksName ? field.text.trim() : albumName)
    }

    Rectangle {
        anchors.fill: parent; color: "#80080c0e"
        opacity: panel.opacity
        MouseArea { anchors.fill: parent; enabled: prompt.shown; onClicked: prompt.dismissed() }
    }
    Rectangle {
        id: panel
        objectName: "galleryAlbumPrompt"
        x: 56; width: parent.width - 112
        y: parent.height * 0.16
        height: content.implicitHeight + 64
        radius: 42; color: "#f0485257"
        opacity: prompt.shown ? 1 : 0
        transform: Scale { origin.x: panel.width / 2; origin.y: panel.height / 2; yScale: prompt.shown || prompt.reducedMotion ? 1 : 0.02
            Behavior on yScale { NumberAnimation { duration: prompt.duration; easing.type: prompt.shown ? Easing.OutCubic : Easing.InCubic } } }
        Behavior on opacity { NumberAnimation { duration: prompt.duration; easing.type: prompt.shown ? Easing.OutCubic : Easing.InCubic } }
        MouseArea { anchors.fill: parent }
        Column {
            id: content
            x: 36; y: 32; width: parent.width - 72; spacing: 18
            Text {
                objectName: "galleryAlbumPromptTitle"
                width: parent.width; wrapMode: Text.Wrap
                text: prompt.shownMode === "delete" ? qsTr("Delete “%1”?").arg(prompt.albumName)
                    : prompt.shownMode === "rename" ? qsTr("Rename album") : qsTr("New album")
                color: "white"; font.family: Fonts.family; font.pixelSize: 46; font.weight: Font.ExtraLight
            }
            Text {
                width: parent.width; visible: !prompt.asksName; wrapMode: Text.Wrap
                text: qsTr("Only the album is deleted. Its photos stay in your library.")
                color: "#e4e9eb"; font.family: Fonts.family; font.pixelSize: 28; font.weight: Font.Light
            }
            WRTextField {
                id: field
                objectName: "galleryAlbumName"
                width: parent.width; height: 70; visible: prompt.asksName
                placeholderText: qsTr("Album name"); color: "white"
                fontPixelSize: 32; fontWeight: Font.Light
                maximumLength: 64
                background: Rectangle { color: "transparent"; Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: "#b3ffffff" } }
                onTextChanged: prompt.edited()
                onAccepted: prompt.confirm()
            }
            Text {
                objectName: "galleryAlbumPromptError"
                width: parent.width; visible: prompt.error.length > 0; wrapMode: Text.Wrap
                text: prompt.error
                color: "#ffd2cc"; font.family: Fonts.family; font.pixelSize: 26; font.weight: Font.Light
            }
            Row {
                anchors.right: parent.right; spacing: 14
                PillButton { objectName: "galleryAlbumPromptCancel"; text: qsTr("Cancel"); focusPolicy: Qt.NoFocus; onClicked: prompt.dismissed() }
                PillButton {
                    objectName: "galleryAlbumPromptConfirm"
                    focusPolicy: Qt.NoFocus
                    text: prompt.shownMode === "delete" ? qsTr("Delete") : prompt.shownMode === "rename" ? qsTr("Rename") : qsTr("Next")
                    strong: true; enabled: !prompt.asksName || field.text.trim().length > 0
                    onClicked: prompt.confirm()
                }
            }
        }
    }
}
