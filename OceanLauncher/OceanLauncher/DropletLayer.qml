import QtQuick
import OpenWave.QuickMenu as Applets

Item {
    id: layer

    property var input: null
    property bool allowed: true
    property bool reduceMotion: false
    property string fontFamily: "Source Sans Pro"
    property real reveal: 0
    property real surfaceScale: 1
    property real surfaceTop: 0
    readonly property real keyboardHeight: keyboard.height
    readonly property real coverage: keyboardHeight * reveal
    readonly property bool wanted: input !== null && input.open && allowed

    function accentPermille() {
        Applets.Appearance.refresh()
        const accent = Applets.Appearance.accent
        return [Math.round(Math.max(0, accent.hslHue) % 1 * 1000),
                Math.round(Math.max(0, Math.min(1, accent.hslSaturation)) * 1000)]
    }

    function dismiss() {
        if (input && input.open) {
            input.dismiss()
            return true
        }
        return false
    }

    function reportRect() {
        if (!input || width <= 0 || height <= 0) return
        input.setKeyboardRect(Qt.rect(0, (height - keyboardHeight - surfaceTop) / surfaceScale,
                                      width / surfaceScale, keyboardHeight / surfaceScale))
    }

    onWidthChanged: reportRect()
    onHeightChanged: reportRect()
    onSurfaceScaleChanged: reportRect()
    onSurfaceTopChanged: reportRect()
    onInputChanged: reportRect()
    onAllowedChanged: if (!allowed) dismiss()
    onWantedChanged: {
        slide.stop()
        slide.to = wanted ? 1 : 0
        slide.duration = reduceMotion ? 0 : wanted ? 275 : 340
        slide.easing.bezierCurve = wanted ? [0.2, 0, 0, 1, 1, 1] : [0.3, 0, 1, 1, 1, 1]
        if (wanted) {
            Applets.Appearance.refresh()
            keyboard.reset()
        } else {
            keyboard.cancelAll()
        }
        slide.start()
    }

    NumberAnimation {
        id: slide
        target: layer
        property: "reveal"
        easing.type: Easing.BezierSpline
    }

    DropletKeyboard {
        id: keyboard
        objectName: "dropletKeyboard"
        width: layer.width
        y: layer.height - layer.coverage
        visible: layer.reveal > 0
        enabled: layer.wanted
        hue: Applets.Appearance.accent.hslHue
        saturation: Applets.Appearance.accent.hslSaturation
        numeric: layer.input ? layer.input.numeric : false
        reduceMotion: layer.reduceMotion
        fontFamily: layer.fontFamily
        onTyped: text => layer.input.commit(text)
        onErase: layer.input.press(Qt.Key_Backspace)
        onEnter: layer.input.press(Qt.Key_Return)
        onSwipedDown: layer.dismiss()
    }
}
