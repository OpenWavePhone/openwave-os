import QtQuick
import QtQuick.VirtualKeyboard
import QtQuick.VirtualKeyboard.Settings
import org.openwave.keyboard

LayerPanelWindow {
    id: root
    color: "transparent"

    readonly property real keyboardHeight: inputPanel.height
    readonly property real headroom: keyboardHeight * 0.3

    readonly property bool wanted: listener.shown
    property real slide: 0
    property bool waitingForFrame: false

    requestedHeight: Math.ceil(keyboardHeight + headroom)
    exclusiveZone: wanted ? Math.ceil(keyboardHeight) : 0
    interactiveRegion: Qt.rect(0, height - keyboardHeight, width, keyboardHeight)

    function move() {
        waitingForFrame = false
        motion.stop()
        motion.to = wanted ? 1 : 0
        motion.duration = KeyboardSettings.reduceMotion ? 0 : wanted ? 275 : 340
        motion.easing.bezierCurve = wanted ? [0.2, 0, 0, 1, 1, 1] : [0.3, 0, 1, 1, 1, 1]
        motion.start()
    }

    onWantedChanged: {
        if (wanted && !visible) {
            KeyboardSettings.refresh()
            waitingForFrame = true
            visible = true
        } else if (visible) {
            move()
        }
    }
    onFrameSwapped: if (waitingForFrame) move()
    // A turned phone gives the window another width. The keys need the new screen size at the same moment
    onResizing: KeyboardSettings.refresh()

    Timer {
        interval: 500
        running: root.waitingForFrame
        onTriggered: root.move()
    }

    NumberAnimation {
        id: motion
        target: root
        property: "slide"
        easing.type: Easing.BezierSpline
        onFinished: if (!root.wanted) root.visible = false
    }

    InputListenerItem {
        id: listener
        focus: true
        engine: inputPanel.InputContext.inputEngine
    }

    InputPanel {
        id: inputPanel
        anchors.left: parent.left
        anchors.right: parent.right
        y: root.height - height * root.slide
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
