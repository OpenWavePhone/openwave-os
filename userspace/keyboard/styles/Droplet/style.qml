import QtQuick
import QtQuick.Shapes
import QtQuick.VirtualKeyboard
import QtQuick.VirtualKeyboard.Styles
import org.openwave.keyboard

KeyboardStyle {
    id: currentStyle

    readonly property string fontFamily: KeyboardSettings.fontFamily
    readonly property real hue: KeyboardSettings.hue
    readonly property real saturationScale: Math.max(0, Math.min(1.2, KeyboardSettings.saturation / 0.7))
    readonly property color baseColor: shade(0.49 * saturationScale, 0.28, 4.5)
    readonly property color keyColor: shade(0.40 * saturationScale, 0.40, 4.5)
    readonly property color strongColor: shade(0.37 * saturationScale, 0.47, 3)
    readonly property real faceRadius: Math.round(8 * scaleHint * 1.4)
    readonly property real keyMargin: Math.round(10 * scaleHint)
    readonly property real screenFit: Math.min(1, KeyboardSettings.screenHeight * 0.5 / 524)
    readonly property real letterSize: 48 * scaleHint
    readonly property real labelSize: 40 * scaleHint
    readonly property string inputLocale: InputContext.locale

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

    function dropPath(width, height, tail, stem) {
        const r = 10 * scaleHint * 1.4
        const left = (width - stem) / 2
        const right = left + stem
        return "M " + r + " 0 H " + (width - r) + " Q " + width + " 0 " + width + " " + r
            + " V " + (height - r) + " Q " + width + " " + height + " " + (width - r) + " " + height
            + " H " + right + " L " + right + " " + (height + tail)
            + " H " + left + " L " + left + " " + height
            + " H " + r + " Q 0 " + height + " 0 " + (height - r)
            + " V " + r + " Q 0 0 " + r + " 0 Z"
    }

    keyboardDesignWidth: KeyboardSettings.screenWidth / screenFit
    keyboardDesignHeight: 524
    keyboardRelativeLeftMargin: 0
    keyboardRelativeRightMargin: 0
    keyboardRelativeTopMargin: 8 / 524
    keyboardRelativeBottomMargin: 0

    keyboardBackground: Rectangle {
        id: background
        color: currentStyle.baseColor
        // The ticks stand between the letters. A number pad has its keys elsewhere.
        Repeater {
            model: InputContext.inputMethodHints & (Qt.ImhDigitsOnly | Qt.ImhFormattedNumbersOnly | Qt.ImhDialableCharactersOnly)
                ? [] : [[0, 8, 9], [38.4, 140, 8], [115.2, 268, 6]]
            Repeater {
                id: tickRow
                required property var modelData
                model: tickRow.modelData[2]
                Rectangle {
                    required property int index
                    x: (tickRow.modelData[0] + (index + 1) * 76.8) / 768 * background.width
                    y: tickRow.modelData[1] * currentStyle.scaleHint
                    width: Math.max(1, 2 * currentStyle.scaleHint * 1.4)
                    height: 46 * currentStyle.scaleHint
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#00ffffff" }
                        GradientStop { position: 1; color: "#8cffffff" }
                    }
                }
            }
        }
    }

    keyPanel: KeyPanel {
        id: keyPanel
        Text {
            anchors.centerIn: parent
            text: control.displayText
            color: "white"
            opacity: control.pressed ? 0.5 : 1
            font {
                family: currentStyle.fontFamily
                weight: Font.Light
                pixelSize: currentStyle.letterSize
                capitalization: control.uppercased ? Font.AllUppercase : Font.MixedCase
            }
        }
    }

    backspaceKeyPanel: KeyPanel {
        id: backspacePanel
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            topLeftRadius: 26 * scaleHint * 1.4
            bottomLeftRadius: 26 * scaleHint * 1.4
            color: control.pressed ? Qt.lighter(currentStyle.strongColor, 1.3) : currentStyle.strongColor
            Repeater {
                model: [45, -45]
                Rectangle {
                    required property int modelData
                    anchors.centerIn: parent
                    width: 32 * scaleHint * 1.4
                    height: Math.max(2, 3 * scaleHint * 1.4)
                    rotation: modelData
                    color: "white"
                    antialiasing: true
                }
            }
        }
    }

    shiftKeyPanel: KeyPanel {
        id: shiftPanel
        readonly property bool active: InputContext.shiftActive || InputContext.capsLockActive
        Rectangle {
            id: shiftFace
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: shiftPanel.active ? "white" : control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Text {
                anchors.centerIn: parent
                text: "shift"
                color: shiftPanel.active ? currentStyle.baseColor : "white"
                width: parent.width - 2 * currentStyle.keyMargin
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: currentStyle.labelSize }
            }
            Rectangle {
                visible: InputContext.capsLockActive
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10 * scaleHint
                width: parent.width - 40 * scaleHint
                height: Math.max(2, 4 * scaleHint * 1.4)
                color: currentStyle.baseColor
            }
        }
    }

    spaceKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Text {
                anchors.centerIn: parent
                text: currentStyle.inputLocale.substring(0, 2).toUpperCase()
                color: "white"
                width: parent.width - 2 * currentStyle.keyMargin
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: currentStyle.labelSize }
            }
        }
    }

    enterKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Shape {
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
                scale: scaleHint
                transformOrigin: Item.Center
            }
        }
    }

    symbolKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Text {
                anchors.centerIn: parent
                text: control.displayText
                color: "white"
                width: parent.width - 2 * currentStyle.keyMargin
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: currentStyle.labelSize }
            }
        }
    }

    modeKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : control.mode ? "white" : currentStyle.keyColor
            Text {
                anchors.centerIn: parent
                text: control.displayText
                color: control.mode ? currentStyle.baseColor : "white"
                width: parent.width - 2 * currentStyle.keyMargin
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: currentStyle.labelSize }
            }
        }
    }

    languageKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Text {
                anchors.centerIn: parent
                text: currentStyle.inputLocale.substring(0, 2).toUpperCase()
                color: "white"
                width: parent.width - 2 * currentStyle.keyMargin
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: currentStyle.labelSize }
            }
        }
    }

    hideKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
            Shape {
                anchors.centerIn: parent
                width: 48
                height: 48
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: "white"
                    strokeWidth: 2
                    fillColor: "transparent"
                    PathSvg { path: "M 6 16 L 24 34 L 42 16" }
                }
                scale: scaleHint
                transformOrigin: Item.Center
            }
        }
    }

    handwritingKeyPanel: KeyPanel {
        Rectangle {
            anchors.fill: parent
            anchors.margins: currentStyle.keyMargin
            radius: currentStyle.faceRadius
            color: control.pressed ? currentStyle.strongColor : currentStyle.keyColor
        }
    }

    characterPreviewMargin: 0
    characterPreviewDelegate: Item {
        id: preview
        property string text
        property string flickLeft
        property string flickTop
        property string flickRight
        property string flickBottom
        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: 0
                fillGradient: LinearGradient {
                    x1: 0
                    y1: 0
                    x2: 0
                    y2: preview.height + 26 * scaleHint
                    GradientStop { position: 0; color: currentStyle.keyColor }
                    GradientStop { position: 0.7; color: currentStyle.keyColor }
                    GradientStop { position: 1; color: Qt.rgba(currentStyle.keyColor.r, currentStyle.keyColor.g, currentStyle.keyColor.b, 0) }
                }
                PathSvg { path: currentStyle.dropPath(preview.width, preview.height, 26 * scaleHint, preview.width * 0.5) }
            }
        }
        Text {
            anchors.centerIn: parent
            text: preview.text
            color: "white"
            font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: 52 * scaleHint }
        }
    }

    alternateKeysListItemWidth: 76 * scaleHint * 1.4
    alternateKeysListItemHeight: 118 * scaleHint * 1.4
    alternateKeysListDelegate: Item {
        id: alternate
        width: currentStyle.alternateKeysListItemWidth
        height: currentStyle.alternateKeysListItemHeight
        Text {
            id: alternateText
            anchors.centerIn: parent
            text: model.text
            color: "white"
            opacity: alternate.ListView.isCurrentItem ? 1 : 0.8
            font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: 48 * scaleHint }
        }
    }
    alternateKeysListHighlight: Rectangle {
        color: currentStyle.strongColor
        radius: currentStyle.faceRadius
    }
    alternateKeysListBackground: Item {
        Rectangle {
            readonly property real margin: 10 * scaleHint * 1.4
            x: -margin
            y: -margin
            width: parent.width + 2 * margin
            height: parent.height + 2 * margin
            radius: 10 * scaleHint * 1.4
            color: currentStyle.keyColor
        }
    }

    selectionListHeight: 85 * scaleHint
    selectionListDelegate: SelectionListItem {
        id: candidate
        width: Math.round(candidateLabel.width + candidateLabel.anchors.leftMargin * 2)
        Text {
            id: candidateLabel
            anchors.left: parent.left
            anchors.leftMargin: Math.round(70 * scaleHint)
            anchors.verticalCenter: parent.verticalCenter
            text: display
            color: "white"
            opacity: candidate.ListView.isCurrentItem ? 1 : 0.85
            font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: 40 * scaleHint }
        }
    }
    selectionListBackground: Rectangle {
        color: currentStyle.strongColor
    }
    selectionListAdd: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120 }
    }
    selectionListRemove: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: 120 }
    }

    navigationHighlight: Rectangle {
        color: "transparent"
        border.color: "white"
        border.width: 2
        radius: currentStyle.faceRadius
    }

    languagePopupListEnabled: false
    popupListDelegate: SelectionListItem {
        width: popupLabel.width + 40 * scaleHint
        height: 90 * scaleHint
        Text {
            id: popupLabel
            anchors.centerIn: parent
            text: display
            color: "white"
            font { family: currentStyle.fontFamily; weight: Font.Light; pixelSize: 40 * scaleHint }
        }
    }
    popupListBackground: Rectangle {
        color: currentStyle.keyColor
        radius: currentStyle.faceRadius
    }
}
