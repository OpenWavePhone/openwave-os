import QtQuick
import QtTest
import ".."

Item {
    id: scene
    width: 768; height: 524

    DropletKeyboard {
        id: keyboard
        width: 768
        hue: 0.77
        saturation: 0.7
    }
    property string text: ""
    property int erased: 0
    property int entered: 0
    property int swiped: 0
    Connections {
        target: keyboard
        function onTyped(value) { scene.text += value }
        function onErase() { scene.erased++ }
        function onEnter() { scene.entered++ }
        function onSwipedDown() { scene.swiped++ }
    }

    TestCase {
        name: "Droplet"
        when: windowShown

        function init() {
            keyboard.numeric = false
            keyboard.reduceMotion = true
            keyboard.reset()
            keyboard.lastShiftTap = 0
            scene.text = ""
            scene.erased = 0
            scene.entered = 0
            scene.swiped = 0
        }

        function center(id) {
            const key = keyboard.keyById(id)
            verify(key !== null, id)
            return Qt.point(key.x + key.width / 2, key.y + key.height / 2)
        }

        function tap(id) {
            const p = center(id)
            mouseClick(keyboard, p.x, p.y)
        }

        function test_layoutMatchesTheMockup() {
            compare(keyboard.height, 524)
            fuzzyCompare(center("char:q").x, 38.4, 0.1)
            fuzzyCompare(center("char:a").x, 76.8, 0.1)
            fuzzyCompare(center("char:z").x, 153.6, 0.1)
            compare(keyboard.keyAt(center("char:p").x, center("char:p").y).id, "char:p")
            compare(keyboard.keyAt(380, 464).id, "space")
            compare(keyboard.keyAt(670, 464).id, "enter")
            compare(keyboard.keyAt(60, 338).id, "shift")
        }

        function test_typingAndActions() {
            for (const id of ["char:h", "char:i", "space", "comma", "period"]) tap(id)
            tap("delete")
            tap("enter")
            compare(scene.text, "hi ,.")
            compare(scene.erased, 1)
            compare(scene.entered, 1)
        }

        function test_shiftOnceThenLock() {
            tap("shift")
            compare(keyboard.shift, 1)
            tap("char:d")
            tap("char:e")
            compare(scene.text, "De")
            wait(400)
            tap("shift")
            tap("shift")
            compare(keyboard.shift, 2)
            tap("char:o")
            tap("char:k")
            compare(scene.text, "DeOK")
            wait(400)
            tap("shift")
            compare(keyboard.shift, 0)
        }

        function test_symbolPages() {
            tap("layer")
            tryCompare(keyboard, "page", "num")
            tap("char:3")
            tap("shift")
            tryCompare(keyboard, "page", "sym")
            tap("char:€")
            tap("layer")
            tryCompare(keyboard, "page", "abc")
            compare(scene.text, "3€")
        }

        function test_holdSlidesToAnAccent() {
            const p = center("char:s")
            mousePress(keyboard, p.x, p.y)
            tryCompare(keyboard, "holding", true, 1000)
            compare(keyboard.popup.choices.join(""), "sßşșśš")
            const target = keyboard.popup.first + 2.5 * keyboard.popup.cell
            mouseMove(keyboard, target, p.y - 100)
            compare(keyboard.selection, 2)
            mouseRelease(keyboard, target, p.y - 100)
            compare(scene.text, "ş")
            compare(keyboard.holding, false)
        }

        function test_popupStaysOnScreenAtTheEdges() {
            for (const id of ["char:a", "char:p", "char:l", "char:q"]) {
                const shape = keyboard.buildPopup(id, true)
                verify(shape.x0 >= 4, id)
                verify(shape.x1 <= keyboard.width - 4, id)
            }
        }

        function test_fastTypingKeepsOrder() {
            const q = center("char:q")
            const w = center("char:w")
            const touch = touchEvent(keyboard)
            touch.press(1, keyboard, q.x, q.y).commit()
            touch.stationary(1).press(2, keyboard, w.x, w.y).commit()
            touch.release(1, keyboard, q.x, q.y).stationary(2).commit()
            touch.release(2, keyboard, w.x, w.y).commit()
            compare(scene.text, "qw")
        }

        function test_deleteRepeatsWhileHeld() {
            const p = center("delete")
            mousePress(keyboard, p.x, p.y)
            wait(750)
            mouseRelease(keyboard, p.x, p.y)
            verify(scene.erased >= 3, scene.erased)
            const total = scene.erased
            wait(200)
            compare(scene.erased, total)
        }

        function test_swipeDownClosesWithoutTyping() {
            const p = center("char:t")
            mousePress(keyboard, p.x, p.y)
            mouseMove(keyboard, p.x, p.y + 80)
            mouseMove(keyboard, p.x, p.y + 200)
            mouseRelease(keyboard, p.x, p.y + 200)
            compare(scene.swiped, 1)
            compare(scene.text, "")
        }

        function test_numericFieldOpensDigits() {
            keyboard.numeric = true
            compare(keyboard.page, "num")
            keyboard.numeric = false
            compare(keyboard.page, "abc")
        }

        function test_coloursFollowTheHue() {
            keyboard.hue = 0.77
            fuzzyCompare(keyboard.baseColor.hslHue, 0.77, 0.01)
            fuzzyCompare(keyboard.baseColor.hslLightness, 0.28, 0.02)
            fuzzyCompare(keyboard.keyColor.hslLightness, 0.40, 0.02)
            for (const hue of [0.0, 0.15, 0.33, 0.5, 0.58, 0.77]) {
                keyboard.hue = hue
                verify(1.05 / (keyboard.luminance(keyboard.baseColor) + 0.05) >= 4.5, hue)
                verify(1.05 / (keyboard.luminance(keyboard.keyColor) + 0.05) >= 4.5, hue)
            }
            keyboard.saturation = 0
            fuzzyCompare(keyboard.baseColor.hslSaturation, 0, 0.01)
            keyboard.saturation = 0.7
            keyboard.hue = 0.77
        }

        function test_wideScreensKeepKeysCentred() {
            keyboard.width = 1600
            compare(keyboard.areaWidth, 1100)
            compare(keyboard.areaX, 250)
            fuzzyCompare(center("char:q").x, 250 + 38.4 * 1100 / 768, 0.1)
            keyboard.width = 768
        }
    }
}
