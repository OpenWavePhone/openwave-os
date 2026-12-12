import QtQuick
import QtQuick.VirtualKeyboard
import QtQuick.VirtualKeyboard.Settings
import org.openwave.keyboard

LayerPanelWindow {
    id: root
    color: "transparent"

    readonly property real keyboardHeight: inputPanel.height
    readonly property real headroom: keyboardHeight * 0.3

    requestedHeight: Math.ceil(keyboardHeight + headroom)
    exclusiveZone: Math.ceil(keyboardHeight)
    interactiveRegion: Qt.rect(0, height - keyboardHeight, width, keyboardHeight)

    InputListenerItem {
        focus: true
        engine: inputPanel.InputContext.inputEngine
    }

    InputPanel {
        id: inputPanel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        focusPolicy: Qt.NoFocus

        function updateLocales() {
            if (KeyboardSettings.enabledLocales.length > 0) {
                VirtualKeyboardSettings.activeLocales = KeyboardSettings.enabledLocales
                return
            }
            let locale = Qt.locale().name
            if (locale === "C")
                locale = "en_US"
            VirtualKeyboardSettings.activeLocales = [locale]
        }

        Connections {
            target: VirtualKeyboardSettings
            function onAvailableLocalesChanged() {
                inputPanel.updateLocales()
            }
        }

        Component.onCompleted: {
            if (KeyboardSettings.styleName !== "")
                VirtualKeyboardSettings.styleName = KeyboardSettings.styleName
            VirtualKeyboardSettings.visibleFunctionKeys = QtVirtualKeyboard.KeyboardFunctionKeys.None
            updateLocales()
        }
    }
}
