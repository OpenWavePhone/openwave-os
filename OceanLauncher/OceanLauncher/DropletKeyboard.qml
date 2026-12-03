pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes

Item {
    id: root

    property real hue: 0.58
    property real saturation: 0.7
    property bool numeric: false
    property bool reduceMotion: false
    property string fontFamily: "Source Sans Pro"
    property string page: "abc"
    property int shift: 0
    property bool holding: false
    property int selection: 0
    property string popupKey: ""
    property var active: ({})
    property real lastShiftTap: 0
    readonly property int noPoint: -1000
    property int holdPoint: noPoint
    property int deletePoint: noPoint

    signal typed(string text)
    signal erase()
    signal enter()
    signal swipedDown()

    implicitWidth: 768
    implicitHeight: 524
    height: 524

    readonly property real areaWidth: Math.min(width, 1100)
    readonly property real stretch: areaWidth / 768
    readonly property real areaX: (width - areaWidth) / 2
    readonly property real saturationScale: Math.max(0, Math.min(1.2, saturation / 0.7))
    readonly property color baseColor: shade(0.49 * saturationScale, 0.28, 4.5)
    readonly property color keyColor: shade(0.40 * saturationScale, 0.40, 4.5)
    readonly property color strongColor: shade(0.37 * saturationScale, 0.47, 3)
    readonly property var accents: ({
        s: "sßşșśš", a: "aàáâäåæ", e: "eéèêëę", i: "iıíîïì", o: "oöóôõø", u: "uüúûùū", c: "cçćč",
        g: "gğ", n: "nñńň", z: "zžźż", y: "yýÿ", l: "lł", r: "rřŕ", t: "tťþ", d: "dďð"
    })
    readonly property var rows: page === "num" ? ["1234567890", "@#$_&-+()", "*\"':;!?"]
        : page === "sym" ? ["~`|•√π÷×{}", "€£¥^°=[]<", "%©®™>\\/"]
        : ["qwertyuiop", "asdfghjkl", "zxcvbnm"]
    readonly property var keys: buildKeys()
    readonly property var popup: buildPopup(popupKey, holding)

    onNumericChanged: reset()

    function reset() {
        cancelAll()
        page = numeric ? "num" : "abc"
        shift = 0
    }

    function luminance(color) {
        const channel = v => v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        return 0.2126 * channel(color.r) + 0.7152 * channel(color.g) + 0.0722 * channel(color.b)
    }

    function shade(saturationValue, lightness, contrast) {
        const base = Math.max(0, hue) % 1
        let light = lightness
        let color = Qt.hsla(base, saturationValue, light, 1)
        while (light > 0.05 && 1.05 / (luminance(color) + 0.05) < contrast) {
            light -= 0.01
            color = Qt.hsla(base, saturationValue, light, 1)
        }
        return color
    }

    function cased(ch) {
        if (page !== "abc" || shift === 0) return ch
        if (ch === "i") return "I"
        if (ch === "ß") return "ẞ"
        return ch.toUpperCase()
    }

    function alternates(ch) {
        return Array.from(page === "abc" && accents[ch] !== undefined ? accents[ch] : ch)
    }

    function buildKeys() {
        const list = []
        const k = stretch
        const ox = areaX
        const add = (id, type, hit, face, extra) => list.push(Object.assign({
            id: id, type: type, label: "", ch: "", size: 40,
            x: ox + hit[0] * k, y: hit[1], width: hit[2] * k, height: hit[3],
            fx: (face[0] - hit[0]) * k, fy: face[1] - hit[1], fw: face[2] * k, fh: face[3]
        }, extra))
        const starts = [0, 38.4, 115.2]
        const tops = [16, 148, 276]
        for (let r = 0; r < rows.length; ++r) {
            const characters = Array.from(rows[r])
            for (let i = 0; i < characters.length; ++i) {
                const x = starts[r] + i * 76.8
                add("char:" + characters[i], "char", [x, tops[r], 76.8, 124], [x, tops[r] + 20, 76.8, 80],
                    { ch: characters[i], size: 48 })
            }
        }
        add("shift", "shift", [8, 276, 106, 124], [24, 296, 90, 74],
            { label: page === "abc" ? "shift" : page === "num" ? "=\\<" : "?123" })
        add("delete", "delete", [656, 276, 108, 124], [674, 306, 72, 52], {})
        add("layer", "layer", [4, 404, 180, 120], [16, 414, 156, 96],
            { label: page === "abc" ? "123?!," : "ABC", size: 48 })
        add("comma", "char", [184, 404, 76, 120], [184, 414, 76, 96], { ch: ",", plain: true })
        add("space", "space", [260, 404, 250, 120], [268, 414, 234, 96], { label: "EN" })
        add("period", "char", [510, 404, 76, 120], [510, 414, 76, 96], { ch: ".", plain: true })
        add("enter", "enter", [586, 404, 182, 120], [594, 414, 158, 96], {})
        return list
    }

    function keyById(id) {
        for (let i = 0; i < keys.length; ++i)
            if (keys[i].id === id) return keys[i]
        return null
    }

    function keyAt(x, y) {
        for (let i = 0; i < keys.length; ++i) {
            const key = keys[i]
            if (x >= key.x && x < key.x + key.width && y >= key.y && y < key.y + key.height)
                return key
        }
        return null
    }

    function buildPopup(id, expanded) {
        const key = keyById(id)
        if (!key || key.type !== "char" || key.plain) return null
        const choices = expanded ? alternates(key.ch) : [key.ch]
        const multiple = choices.length > 1
        const cell = multiple ? 50 : 80
        const boxWidth = choices.length * cell + (multiple ? 8 : 0)
        const cx = key.x + key.width / 2
        const cy = key.y + 60
        const x0 = Math.max(4, Math.min(width - 4 - boxWidth, multiple ? cx - 80 : cx - boxWidth / 2))
        const y0 = cy - 182
        const y1 = y0 + (multiple ? 118 : 108)
        return {
            ch: key.ch, choices: choices, multiple: multiple, cell: cell,
            x0: x0, x1: x0 + boxWidth, y0: y0, y1: y1, y2: cy + 44, cx: cx, cy: cy,
            first: x0 + (multiple ? 4 : 0)
        }
    }

    function popupPath(p) {
        if (!p) return ""
        const left = Math.max(p.x0, p.cx - 62)
        const right = Math.min(p.x1, p.cx + 62)
        return "M " + (p.x0 + 10) + " " + p.y0
            + " H " + (p.x1 - 10) + " Q " + p.x1 + " " + p.y0 + " " + p.x1 + " " + (p.y0 + 10)
            + " V " + (p.y1 - 10) + " Q " + p.x1 + " " + p.y1 + " " + Math.max(right, p.x1 - 10) + " " + p.y1
            + " H " + right + " L " + (p.cx + 38) + " " + (p.y1 + 26) + " V " + p.y2
            + " H " + (p.cx - 38) + " V " + (p.y1 + 26) + " L " + left + " " + p.y1
            + " H " + Math.min(left, p.x0 + 10) + " Q " + p.x0 + " " + p.y1 + " " + p.x0 + " " + (p.y1 - 10)
            + " V " + (p.y0 + 10) + " Q " + p.x0 + " " + p.y0 + " " + (p.x0 + 10) + " " + p.y0 + " Z"
    }

    function emitText(ch) {
        typed(cased(ch))
        if (shift === 1) shift = 0
    }

    function tapShift() {
        if (page !== "abc") {
            switchLayer(page === "num" ? "sym" : "num")
            return
        }
        const now = Date.now()
        const twice = now - lastShiftTap < 350
        lastShiftTap = now
        shift = twice ? 2 : shift ? 0 : 1
    }

    function switchLayer(next) {
        layerSwitch.next = next
        layerSwitch.restart()
    }

    function perform(key) {
        if (key.type === "char") emitText(key.ch)
        else if (key.type === "space") typed(" ")
        else if (key.type === "shift") tapShift()
        else if (key.type === "layer") switchLayer(page === "abc" ? "num" : "abc")
        else if (key.type === "enter") enter()
        else if (key.type === "delete") erase()
    }

    function isPressed(id) {
        for (const point in active)
            if (active[point].id === id) return true
        return false
    }

    function commitPending() {
        const next = Object.assign({}, active)
        let changed = false
        for (const point in next) {
            const entry = next[point]
            const key = keyById(entry.id)
            if (!key || entry.done || Number(point) === holdPoint && holding) continue
            if (key.type === "char" || key.type === "space") {
                perform(key)
                next[point] = Object.assign({}, entry, { done: true })
                changed = true
            }
        }
        if (changed) active = next
    }

    function pressPoint(point, x, y) {
        const key = keyAt(x, y)
        if (!key) {
            const outside = Object.assign({}, active)
            outside[point] = { id: "", x: x, y: y, done: true }
            active = outside
            return
        }
        commitPending()
        const next = Object.assign({}, active)
        next[point] = { id: key.id, x: x, y: y, done: false }
        active = next
        if (key.type === "char" && !key.plain) {
            holding = false
            selection = 0
            popupKey = key.id
            holdPoint = point
            holdTimer.restart()
        }
        if (key.type === "delete") {
            deletePoint = point
            erase()
            repeatDelay.restart()
        }
    }

    function movePoint(point, x, y) {
        const entry = active[point]
        if (!entry) return
        if (holding && point === holdPoint) {
            const p = popup
            if (p) selection = Math.max(0, Math.min(p.choices.length - 1, Math.floor((x - p.first) / p.cell)))
            return
        }
        if (y - entry.y > 120 && y - entry.y > Math.abs(x - entry.x)) {
            cancelAll()
            swipedDown()
        }
    }

    function releasePoint(point) {
        const entry = active[point]
        if (!entry) return
        const next = Object.assign({}, active)
        delete next[point]
        active = next
        const key = keyById(entry.id)
        if (point === deletePoint) stopRepeat()
        if (key && !entry.done) {
            if (holding && point === holdPoint) {
                const choices = alternates(key.ch)
                emitText(choices[selection] !== undefined ? choices[selection] : key.ch)
            } else if (key.type !== "delete") {
                perform(key)
            }
        }
        if (point === holdPoint) endPopup()
    }

    function cancelPoint(point) {
        const next = Object.assign({}, active)
        delete next[point]
        active = next
        if (point === deletePoint) stopRepeat()
        if (point === holdPoint) endPopup()
    }

    function endPopup() {
        holdTimer.stop()
        holding = false
        holdPoint = noPoint
        popupFade.restart()
    }

    function stopRepeat() {
        deletePoint = noPoint
        repeatDelay.stop()
        repeat.stop()
    }

    function cancelAll() {
        active = ({})
        stopRepeat()
        holdTimer.stop()
        holding = false
        holdPoint = noPoint
        popupKey = ""
    }

    Timer {
        id: holdTimer
        interval: 350
        onTriggered: {
            const key = root.keyById(root.popupKey)
            if (key && root.alternates(key.ch).length > 1) root.holding = true
        }
    }
    Timer { id: repeatDelay; interval: 400; onTriggered: repeat.start() }
    Timer { id: repeat; interval: 80; repeat: true; onTriggered: root.erase() }
    Timer { id: popupFade; interval: root.reduceMotion ? 0 : 130; onTriggered: if (root.holdPoint === root.noPoint) root.popupKey = "" }
    Timer {
        id: layerSwitch
        property string next: "abc"
        interval: root.reduceMotion ? 0 : 70
        onTriggered: root.page = next
    }

    Rectangle {
        objectName: "dropletBackground"
        anchors.fill: parent
        color: root.baseColor
        Behavior on color { ColorAnimation { duration: root.reduceMotion ? 0 : 200 } }
    }

    Repeater {
        model: [[0, 8, 9], [38.4, 140, 8], [115.2, 268, 6]]
        Repeater {
            id: tickRow
            required property var modelData
            required property int index
            model: root.rows[index].length - 1
            Rectangle {
                required property int index
                x: root.areaX + (tickRow.modelData[0] + (index + 1) * 76.8) * root.stretch
                y: tickRow.modelData[1]
                width: 2
                height: 46
                gradient: Gradient {
                    GradientStop { position: 0; color: "#00ffffff" }
                    GradientStop { position: 1; color: "#8cffffff" }
                }
            }
        }
    }

    Repeater {
        model: root.keys.length
        Item {
            id: keyItem
            required property int index
            readonly property var key: root.keys[index] || ({ type: "", id: "", label: "", ch: "" })
            readonly property bool down: root.isPressed(key.id)
            readonly property bool shifted: key.type === "shift" && root.page === "abc" && root.shift > 0
            objectName: "dropletKey_" + key.id
            x: key.x || 0
            y: key.y || 0
            width: key.width || 0
            height: key.height || 0
            Accessible.role: Accessible.Button
            Accessible.name: key.type === "char" ? root.cased(key.ch) : key.type === "space" ? "Space"
                : key.type === "delete" ? "Delete" : key.type === "enter" ? "Enter"
                : key.type === "shift" ? "Shift" : "Numbers and symbols"
            Accessible.onPressAction: root.perform(key)

            Rectangle {
                id: face
                x: keyItem.key.fx || 0
                y: keyItem.key.fy || 0
                width: keyItem.key.fw || 0
                height: keyItem.key.fh || 0
                radius: 8
                topLeftRadius: keyItem.key.type === "delete" ? 26 : 8
                bottomLeftRadius: keyItem.key.type === "delete" ? 26 : 8
                color: keyItem.key.type === "char" ? "transparent"
                    : keyItem.shifted ? "white"
                    : keyItem.key.type === "delete" ? (keyItem.down ? Qt.lighter(root.strongColor, 1.3) : root.strongColor)
                    : keyItem.down ? root.strongColor : root.keyColor

                Text {
                    anchors.centerIn: parent
                    visible: keyItem.key.type !== "delete" && keyItem.key.type !== "enter"
                    text: keyItem.key.type === "char" ? root.cased(keyItem.key.ch) : keyItem.key.label
                    color: keyItem.shifted ? root.baseColor : "white"
                    font.family: root.fontFamily
                    font.weight: Font.Light
                    font.pixelSize: keyItem.key.size || 40
                    textFormat: Text.PlainText
                    opacity: layerSwitch.running && keyItem.key.type === "char" ? 0 : 1
                    Behavior on opacity { NumberAnimation { duration: root.reduceMotion ? 0 : 70 } }
                }
                Rectangle {
                    visible: keyItem.shifted && root.shift === 2
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 10
                    width: parent.width - 40
                    height: 4
                    color: root.baseColor
                }
                Repeater {
                    model: keyItem.key.type === "delete" ? [45, -45] : []
                    Rectangle {
                        required property int modelData
                        anchors.centerIn: parent
                        width: 32
                        height: 3
                        rotation: modelData
                        color: "white"
                        antialiasing: true
                    }
                }
                Shape {
                    visible: keyItem.key.type === "enter"
                    anchors.centerIn: parent
                    width: 48
                    height: 48
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeColor: "white"
                        strokeWidth: 2
                        fillColor: "transparent"
                        PathSvg { path: "M 6 42 L 42 6 M 16 6 H 42 V 32" }
                    }
                }
            }
        }
    }

    Item {
        id: droplet
        objectName: "dropletPopup"
        readonly property var shape: root.popup
        readonly property bool shown: root.holdPoint !== root.noPoint && shape !== null
        anchors.fill: parent
        visible: opacity > 0
        opacity: shown ? 1 : 0
        transform: Scale {
            origin.x: droplet.shape ? droplet.shape.cx : 0
            origin.y: droplet.shape ? droplet.shape.cy : 0
            xScale: droplet.shown ? 1 : 0.35
            yScale: droplet.shown ? 1 : 0.2
            Behavior on xScale { NumberAnimation { duration: root.reduceMotion ? 0 : droplet.shown ? 60 : 120; easing.type: Easing.OutCubic } }
            Behavior on yScale { NumberAnimation { duration: root.reduceMotion ? 0 : droplet.shown ? 60 : 120; easing.type: Easing.OutCubic } }
        }
        Behavior on opacity { NumberAnimation { duration: root.reduceMotion ? 0 : droplet.shown ? 40 : 90 } }

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 0
                    y1: droplet.shape ? droplet.shape.y1 : 0
                    x2: 0
                    y2: droplet.shape ? droplet.shape.y2 : 1
                    GradientStop { position: 0; color: root.keyColor }
                    GradientStop { position: 0.55; color: root.keyColor }
                    GradientStop { position: 1; color: Qt.rgba(root.keyColor.r, root.keyColor.g, root.keyColor.b, 0) }
                }
                PathSvg { path: root.popupPath(droplet.shape) }
            }
        }
        Repeater {
            model: droplet.shape ? droplet.shape.choices.length : 0
            Rectangle {
                id: choice
                required property int index
                x: droplet.shape ? droplet.shape.first + index * droplet.shape.cell : 0
                y: droplet.shape ? droplet.shape.y0 + 18 : 0
                width: droplet.shape ? droplet.shape.cell : 0
                height: 82
                radius: 8
                color: droplet.shape && droplet.shape.multiple && root.selection === index ? root.strongColor : "transparent"
                Text {
                    anchors.centerIn: parent
                    text: droplet.shape ? root.cased(droplet.shape.choices[choice.index] || "") : ""
                    color: "white"
                    font.family: root.fontFamily
                    font.weight: Font.Light
                    font.pixelSize: 52
                    textFormat: Text.PlainText
                }
            }
        }
        Text {
            visible: droplet.shape !== null && droplet.shape.multiple
            x: droplet.shape ? droplet.shape.cx - width / 2 : 0
            y: droplet.shape ? droplet.shape.cy - height / 2 : 0
            text: droplet.shape ? root.cased(droplet.shape.ch) : ""
            color: "white"
            font.family: root.fontFamily
            font.weight: Font.Light
            font.pixelSize: 48
            textFormat: Text.PlainText
        }
    }

    MultiPointTouchArea {
        objectName: "dropletTouch"
        anchors.fill: parent
        mouseEnabled: true
        minimumTouchPoints: 1
        maximumTouchPoints: 5
        onPressed: points => { for (const p of points) root.pressPoint(p.pointId, p.x, p.y) }
        onUpdated: points => { for (const p of points) root.movePoint(p.pointId, p.x, p.y) }
        onReleased: points => { for (const p of points) root.releasePoint(p.pointId) }
        onCanceled: points => { for (const p of points) root.cancelPoint(p.pointId) }
    }
}
