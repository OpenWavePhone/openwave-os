import QtQuick
import QtQuick.Controls
import OpenWave.Fonts 1.0

Flickable {
    id: grid
    property var photos: []
    property int level: 0
    property bool flat: false
    property bool selecting: false
    property var selected: ({})
    property var removing: ({})
    property bool reducedMotion: false
    property var origin: null
    property bool dealt: true
    property var rects: []
    property var headers: []
    property bool animate: false
    readonly property int moveDuration: reducedMotion ? 0 : 280
    signal tapped(string key)
    signal held(string key)

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    contentWidth: width
    contentHeight: 0
    ScrollBar.vertical: ScrollBar { }

    function sectionOf(photo) {
        return level === 0 ? photo.dateLabel : level === 1 ? photo.monthLabel : photo.yearLabel
    }

    function layout() {
        const columns = flat || level === 0 ? 3 : level === 1 ? 4 : 6
        const gap = columns === 6 ? 6 : 8
        const cell = (width - gap * (columns - 1)) / columns
        const result = [], titles = []
        let y = 0, start = 0
        while (start < photos.length) {
            let end = start + 1
            if (!flat) while (end < photos.length && sectionOf(photos[end]) === sectionOf(photos[start])) ++end
            else end = photos.length
            if (!flat) {
                titles.push({label: sectionOf(photos[start]) || "", y: y})
                y += 56
            }
            const count = end - start
            const hero = !flat && level === 0 && count >= 3
            let rows = 0
            for (let i = 0; i < count; ++i) {
                if (hero && i === 0) {
                    result.push({x: 0, y: y, w: cell * 2 + gap, h: cell * 2 + gap})
                    rows = Math.max(rows, 2)
                    continue
                }
                if (hero && i < 3) {
                    result.push({x: 2 * (cell + gap), y: y + (i - 1) * (cell + gap), w: cell, h: cell})
                    continue
                }
                const slot = hero ? i - 3 + 2 * columns : i
                const row = Math.floor(slot / columns)
                result.push({x: (slot % columns) * (cell + gap), y: y + row * (cell + gap), w: cell, h: cell})
                rows = Math.max(rows, row + 1)
            }
            y += rows * (cell + gap) + (flat ? 0 : 22)
            start = end
        }
        rects = result
        headers = titles
        contentHeight = Math.max(0, y)
    }

    function sync() {
        const wanted = photos
        const keys = {}
        for (const photo of wanted) keys[photo.key] = true
        for (let i = items.count - 1; i >= 0; --i)
            if (!keys[items.get(i).key]) items.remove(i)
        for (let i = 0; i < wanted.length; ++i) {
            const entry = {key: wanted[i].key, source: String(wanted[i].url), title: wanted[i].title || ""}
            if (i < items.count && items.get(i).key === entry.key) {
                items.set(i, entry)
                continue
            }
            let found = -1
            for (let j = i + 1; j < items.count && found < 0; ++j)
                if (items.get(j).key === entry.key) found = j
            if (found >= 0) {
                items.move(found, i, 1)
                items.set(i, entry)
            } else items.insert(i, entry)
        }
    }

    function indexOfKey(key) {
        for (let i = 0; i < photos.length; ++i)
            if (photos[i].key === key) return i
        return -1
    }

    function rectFor(key, target) {
        const rect = rects[indexOfKey(key)]
        if (!rect || rect.y + rect.h < contentY || rect.y > contentY + height) return null
        const point = contentItem.mapToItem(target, rect.x, rect.y)
        return {x: point.x, y: point.y, w: rect.w, h: rect.h}
    }

    function relayout() {
        let anchor = -1
        for (let i = 0; i < rects.length; ++i)
            if (rects[i].y + rects[i].h > contentY) { anchor = i; break }
        layout()
        if (anchor > 0 && rects[anchor])
            contentY = Math.max(0, Math.min(rects[anchor].y - 56, contentHeight - height))
        else if (contentY > Math.max(0, contentHeight - height))
            contentY = Math.max(0, contentHeight - height)
    }

    onPhotosChanged: { sync(); layout() }
    onLevelChanged: relayout()
    onWidthChanged: layout()
    Component.onCompleted: { sync(); layout(); Qt.callLater(() => grid.animate = true) }

    ListModel { id: items; dynamicRoles: false }

    Repeater {
        model: grid.headers
        delegate: Text {
            required property var modelData
            x: 2; y: modelData.y
            text: modelData.label
            color: "white"; font.family: Fonts.family; font.pixelSize: 36; font.weight: Font.Light
            opacity: 0
            Component.onCompleted: opacity = 1
            Behavior on opacity { NumberAnimation { duration: grid.reducedMotion ? 0 : 220; easing.type: Easing.InOutQuad } }
        }
    }

    Repeater {
        model: items
        delegate: PhotoTile {
            id: delegate
            required property int index
            required property string key
            required property string source
            required property string title
            readonly property var place: grid.rects[index] || ({x: 0, y: 0, w: 0, h: 0})
            readonly property bool stacked: !grid.dealt && grid.origin !== null && index < 12
            readonly property bool near: place.y + place.h > grid.contentY - 800 && place.y < grid.contentY + grid.height + 800
            readonly property int pause: grid.origin !== null && !grid.reducedMotion ? Math.max(0, Math.min(index, 11)) * 30 : 0
            property bool loaded: false
            readonly property bool leaving: grid.removing[key] === true
            objectName: "galleryTile"
            x: stacked ? grid.origin.x : place.x
            y: stacked ? grid.origin.y : place.y
            width: stacked ? grid.origin.w : place.w
            height: stacked ? grid.origin.h : place.h
            rotation: stacked ? [0, -7, 6, -3, 3, 0][Math.max(0, index) % 6] : 0
            z: stacked ? 20 - index : 0
            scale: leaving ? 0.6 : 1
            opacity: leaving ? 0 : stacked && index > 5 ? 0 : 1
            visible: near
            onNearChanged: if (near) loaded = true
            Component.onCompleted: if (near) loaded = true
            photoSource: loaded ? source : ""
            label: title
            reducedMotion: grid.reducedMotion
            selecting: grid.selecting
            selected: !!grid.selected[key]
            onClicked: grid.tapped(key)
            onPressAndHold: grid.held(key)
            Behavior on x { enabled: grid.animate; SequentialAnimation { PauseAnimation { duration: delegate.pause } NumberAnimation { duration: grid.moveDuration; easing.type: Easing.OutCubic } } }
            Behavior on y { enabled: grid.animate; SequentialAnimation { PauseAnimation { duration: delegate.pause } NumberAnimation { duration: grid.moveDuration; easing.type: Easing.OutCubic } } }
            Behavior on width { enabled: grid.animate; SequentialAnimation { PauseAnimation { duration: delegate.pause } NumberAnimation { duration: grid.moveDuration; easing.type: Easing.OutCubic } } }
            Behavior on height { enabled: grid.animate; SequentialAnimation { PauseAnimation { duration: delegate.pause } NumberAnimation { duration: grid.moveDuration; easing.type: Easing.OutCubic } } }
            Behavior on rotation { enabled: grid.animate; NumberAnimation { duration: grid.moveDuration; easing.type: Easing.OutCubic } }
            Behavior on scale { NumberAnimation { duration: grid.reducedMotion ? 0 : 160; easing.type: Easing.InCubic } }
            Behavior on opacity { NumberAnimation { duration: grid.reducedMotion ? 0 : 160 } }
        }
    }
}
