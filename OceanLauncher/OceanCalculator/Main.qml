import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import OpenWave.Application 1.0
import OpenWave.Fonts 1.0
import OpenWave.Theme 1.0

WRApplicationWindow {
    id: root

    required property var calculator
    property var wallpaperClient: null
    property bool historyOpen: false
    readonly property bool wide: width > height
    readonly property real unit: Math.min(width, height) / 768
    readonly property real statusInset: Math.min(70, Math.min(width, height) * 0.1)

    width: 768
    height: 1366
    visible: true
    title: qsTr("Calculator")
    color: "#454e53"
    flags: Qt.Window | Qt.FramelessWindowHint
    font.family: Fonts.family

    Component.onCompleted: coverLoader.setSource("AppCover.qml", {"app": root})
    Loader { id: coverLoader }

    function back() {
        if (historyOpen)
            historyOpen = false
        else
            showMinimized()
    }

    function press(action) {
        historyOpen = false
        if (action >= "0" && action <= "9" && action.length === 1)
            calculator.digit(Number(action))
        else if (action === ".")
            calculator.point()
        else if (action === "=")
            calculator.equals()
        else if (action === "%")
            calculator.percent()
        else if (action === "()")
            calculator.parenthesis()
        else if (action === "(")
            calculator.openParenthesis()
        else if (action === ")")
            calculator.closeParenthesis()
        else if (action === "±")
            calculator.negate()
        else if (action === "clear")
            calculator.clear()
        else if (action === "backspace")
            calculator.backspace()
        else
            calculator.operation(action)
    }

    Shortcut { sequence: "Back"; onActivated: root.back() }
    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (!root.historyOpen && !root.calculator.empty)
                root.calculator.clear()
            else
                root.back()
        }
    }

    Image {
        id: wallpaper
        anchors.fill: parent
        source: root.wallpaperClient ? root.wallpaperClient.source : ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        visible: false
    }
    MultiEffect {
        anchors.fill: parent
        source: wallpaper
        visible: wallpaper.status === Image.Ready
        blurEnabled: true
        blurMax: 64
        blur: 1
        autoPaddingEnabled: false
    }
    Rectangle { anchors.fill: parent; color: "#b3454e53" }
    Rectangle { anchors.fill: parent; color: "black"; opacity: 0.35 }

    Item {
        id: content
        anchors.fill: parent
        anchors.topMargin: root.statusInset
        anchors.leftMargin: 28 * root.unit
        anchors.rightMargin: 28 * root.unit
        anchors.bottomMargin: 28 * root.unit
        focus: true

        Keys.onPressed: event => {
            const symbols = {"+": "+", "-": "−", "*": "×", "x": "×", "/": "÷", ",": "."}
            let action = ""
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                action = "="
            else if (event.key === Qt.Key_Backspace)
                action = "backspace"
            else if (event.key === Qt.Key_Delete)
                action = "clear"
            else if (/^[0-9.%()=]$/.test(event.text))
                action = event.text
            else if (symbols[event.text] !== undefined)
                action = symbols[event.text]
            if (action.length) {
                root.press(action)
                event.accepted = true
            }
        }

        Item {
            id: keypad
            readonly property real gap: 12 * root.unit
            readonly property real keyWidth: (width - 3 * gap) / 4
            readonly property real keyHeight: (height - 4 * gap) / 5
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            width: root.wide ? parent.width * 0.55 : parent.width
            height: root.wide ? parent.height - 12 * root.unit
                : Math.min(parent.height * 0.66, 4.5 * (width - 3 * gap) / 4 + 4 * gap)

            Grid {
                columns: 4
                spacing: keypad.gap
                Repeater {
                    model: [
                        {label: "C", action: "clear", name: qsTr("Clear"), tone: 1},
                        {label: "( )", action: "()", name: qsTr("Parenthesis"), tone: 1},
                        {label: "%", action: "%", name: qsTr("Percent"), tone: 1},
                        {label: "÷", action: "÷", name: qsTr("Divide"), tone: 1},
                        {label: "7", action: "7", name: "7", tone: 0},
                        {label: "8", action: "8", name: "8", tone: 0},
                        {label: "9", action: "9", name: "9", tone: 0},
                        {label: "×", action: "×", name: qsTr("Multiply"), tone: 1},
                        {label: "4", action: "4", name: "4", tone: 0},
                        {label: "5", action: "5", name: "5", tone: 0},
                        {label: "6", action: "6", name: "6", tone: 0},
                        {label: "−", action: "−", name: qsTr("Subtract"), tone: 1},
                        {label: "1", action: "1", name: "1", tone: 0},
                        {label: "2", action: "2", name: "2", tone: 0},
                        {label: "3", action: "3", name: "3", tone: 0},
                        {label: "+", action: "+", name: qsTr("Add"), tone: 1},
                        {label: "±", action: "±", name: qsTr("Change sign"), tone: 0},
                        {label: "0", action: "0", name: "0", tone: 0},
                        {label: ".", action: ".", name: qsTr("Decimal point"), tone: 0},
                        {label: "=", action: "=", name: qsTr("Equals"), tone: 2}
                    ]
                    delegate: CalculatorKey {
                        required property var modelData
                        objectName: "key" + modelData.action
                        width: keypad.keyWidth
                        height: keypad.keyHeight
                        text: modelData.label
                        name: modelData.name
                        fill: modelData.tone === 2 ? WaterRouge.accentColor
                            : modelData.tone === 1 ? "#33ffffff" : "#14ffffff"
                        onClicked: root.press(modelData.action)
                    }
                }
            }
        }

        Item {
            id: display
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.right: root.wide ? keypad.left : parent.right
            anchors.bottom: root.wide ? parent.bottom : keypad.top
            anchors.rightMargin: root.wide ? 28 * root.unit : 0
            anchors.bottomMargin: root.wide ? 0 : 16 * root.unit

            CalculatorKey {
                objectName: "historyButton"
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.topMargin: 12 * root.unit
                width: 168 * root.unit
                height: 68 * root.unit
                radius: height / 2
                text: root.historyOpen ? qsTr("Close") : qsTr("History")
                fill: "#24ffffff"
                onClicked: root.historyOpen = !root.historyOpen
            }

            CalculatorKey {
                id: eraser
                objectName: "backspaceButton"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: 112 * root.unit
                height: 68 * root.unit
                radius: height / 2
                name: qsTr("Delete")
                fill: "transparent"
                visible: !root.historyOpen
                opacity: root.calculator.empty ? 0.3 : 1
                onClicked: root.press("backspace")

                Canvas {
                    anchors.centerIn: parent
                    width: 56 * root.unit
                    height: 36 * root.unit
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const context = getContext("2d")
                        context.reset()
                        context.scale(width / 56, height / 36)
                        context.strokeStyle = "white"
                        context.lineWidth = 3
                        context.lineJoin = "round"
                        context.lineCap = "round"
                        context.beginPath()
                        context.moveTo(3, 18)
                        context.lineTo(18, 3)
                        context.lineTo(53, 3)
                        context.lineTo(53, 33)
                        context.lineTo(18, 33)
                        context.closePath()
                        context.moveTo(28, 11)
                        context.lineTo(42, 25)
                        context.moveTo(42, 11)
                        context.lineTo(28, 25)
                        context.stroke()
                    }
                }
            }

            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: eraser.top
                anchors.bottomMargin: 8 * root.unit
                spacing: 4 * root.unit
                visible: !root.historyOpen

                Text {
                    objectName: "secondaryText"
                    width: parent.width
                    height: 60 * root.unit
                    text: root.calculator.error.length ? root.calculator.error : root.calculator.secondary
                    color: root.calculator.error.length ? "#ffb4a8" : "#a6ffffff"
                    font.family: Fonts.family
                    font.weight: Font.Light
                    font.pixelSize: Math.max(1, Math.round(44 * root.unit))
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignBottom
                    elide: Text.ElideLeft
                    textFormat: Text.PlainText
                }
                Text {
                    objectName: "expressionText"
                    width: parent.width
                    height: 190 * root.unit
                    text: root.calculator.empty ? "0" : root.calculator.expression
                    color: root.calculator.empty ? "#80ffffff" : "white"
                    font.family: Fonts.family
                    font.weight: Font.ExtraLight
                    font.pixelSize: Math.max(1, Math.round(150 * root.unit))
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: Math.max(1, Math.round(56 * root.unit))
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignBottom
                    elide: Text.ElideLeft
                    textFormat: Text.PlainText
                }
            }

            Item {
                anchors.fill: parent
                anchors.topMargin: 100 * root.unit
                visible: root.historyOpen
                clip: true

                Text {
                    anchors.centerIn: parent
                    visible: list.count === 0
                    text: qsTr("No calculations yet")
                    color: "#a6ffffff"
                    font.family: Fonts.family
                    font.weight: Font.Light
                    font.pixelSize: Math.max(1, Math.round(40 * root.unit))
                }
                ListView {
                    id: list
                    objectName: "historyList"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: erase.top
                    anchors.bottomMargin: 8 * root.unit
                    clip: true
                    model: root.calculator.history
                    spacing: 8 * root.unit
                    delegate: Rectangle {
                        id: entry
                        required property var modelData
                        required property int index
                        width: ListView.view.width
                        height: 128 * root.unit
                        radius: 24 * root.unit
                        color: choose.pressed ? "#33ffffff" : "#14ffffff"

                        Column {
                            anchors.fill: parent
                            anchors.margins: 16 * root.unit
                            Text {
                                width: parent.width
                                text: entry.modelData.expression
                                color: "#a6ffffff"
                                font.family: Fonts.family
                                font.weight: Font.Light
                                font.pixelSize: Math.max(1, Math.round(30 * root.unit))
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideLeft
                                textFormat: Text.PlainText
                            }
                            Text {
                                width: parent.width
                                text: entry.modelData.result
                                color: "white"
                                font.family: Fonts.family
                                font.weight: Font.Light
                                font.pixelSize: Math.max(1, Math.round(48 * root.unit))
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideLeft
                                textFormat: Text.PlainText
                            }
                        }
                        TapHandler {
                            id: choose
                            onTapped: {
                                root.calculator.recall(entry.index)
                                root.historyOpen = false
                            }
                        }
                    }
                }
                CalculatorKey {
                    id: erase
                    objectName: "clearHistoryButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    width: 260 * root.unit
                    height: 68 * root.unit
                    radius: height / 2
                    text: qsTr("Clear history")
                    fill: "#24ffffff"
                    visible: list.count > 0
                    onClicked: root.calculator.clearHistory()
                }
            }
        }
    }
}
