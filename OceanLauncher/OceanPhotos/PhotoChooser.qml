import QtQuick
import QtQuick.Controls
import OpenWave.Fonts 1.0

Item {
    id: picker
    objectName: "portalGalleryPicker"
    required property var backend
    required property string displayedMode
    property string requesterName: ""
    property bool reducedMotion: false
    readonly property bool multiple: displayedMode === "OpenFiles"
    readonly property int selectionLimit: 32
    property string page: "photos"
    property int level: 0
    property string albumKey: ""
    property var albumOrigin: null
    property bool albumDealt: true
    property bool searching: false
    property string query: ""
    property var selected: ({})
    readonly property var selectedTokens: Object.keys(selected)
    property var previewed: null
    property var previewFrom: null
    property real previewProgress: 0
    signal cancelRequested()
    signal chosen(var tokens)

    readonly property var library: {
        const result = {favourites: ({}), albums: []}
        let state = null
        try { state = JSON.parse((backend && backend.galleryState) || "{}") } catch (error) { return result }
        if (!state || typeof state !== "object") return result
        for (const path of Array.isArray(state.favourites) ? state.favourites : [])
            if (typeof path === "string") result.favourites[path] = true
        const names = {}
        for (const album of Array.isArray(state.albums) ? state.albums : []) {
            if (!album || typeof album.name !== "string" || !album.name.length || names["user:" + album.name]
                || !Array.isArray(album.photos)) continue
            names["user:" + album.name] = true
            const paths = {}
            for (const path of album.photos)
                if (typeof path === "string") paths[path] = true
            result.albums.push({name: album.name, paths: paths})
        }
        return result
    }

    readonly property var photos: {
        const items = backend && backend.galleryItems ? backend.galleryItems : []
        const locale = Qt.locale()
        const today = new Date()
        const yesterday = new Date(today.getFullYear(), today.getMonth(), today.getDate() - 1)
        const result = []
        for (let i = 0; i < items.length; ++i) {
            const item = items[i]
            const date = new Date(Number(item.date) || 0)
            const day = date.toDateString()
            const month = locale.standaloneMonthName(date.getMonth())
            const favorite = library.favourites[item.path] === true
            const keys = ["folder:" + item.album]
            if (favorite) keys.push("favourites")
            for (const album of library.albums)
                if (album.paths[item.path] === true) keys.push("user:" + album.name)
            result.push({
                key: item.token, url: backend.galleryImageUrl(item.token), title: item.name, path: item.path,
                album: item.album, albumKeys: keys, date: date.getTime(),
                dateLabel: day === today.toDateString() ? qsTr("Today")
                    : day === yesterday.toDateString() ? qsTr("Yesterday") : date.toLocaleDateString(locale, Locale.LongFormat),
                monthLabel: date.getFullYear() === today.getFullYear() ? month : month + " " + date.getFullYear(),
                yearLabel: String(date.getFullYear()),
                timeLabel: Qt.formatTime(date, "h:mm AP")
            })
        }
        result.sort((a, b) => b.date - a.date || String(a.path).localeCompare(String(b.path)))
        return result
    }

    readonly property var albums: {
        const result = []
        const found = {}
        function add(key, name, photo) {
            let entry = found[key]
            if (!entry) {
                entry = {key: key, name: name, count: 0, covers: []}
                found[key] = entry
                result.push(entry)
            }
            ++entry.count
            if (entry.covers.length < 3) entry.covers.push(photo.url)
        }
        for (const photo of photos)
            if (photo.albumKeys.indexOf("favourites") >= 0) add("favourites", qsTr("Favourites"), photo)
        for (const album of library.albums)
            for (const photo of photos)
                if (album.paths[photo.path] === true) add("user:" + album.name, album.name, photo)
        for (const photo of photos) add("folder:" + photo.album, photo.album, photo)
        return result
    }

    readonly property var visiblePhotos: {
        const wanted = searching ? query.trim().toLowerCase() : ""
        return photos.filter(photo => {
            if (albumKey.length && photo.albumKeys.indexOf(albumKey) < 0) return false
            return !wanted.length || (photo.title + " " + photo.album + " " + photo.monthLabel + " " + photo.yearLabel)
                .toLowerCase().indexOf(wanted) >= 0
        })
    }

    readonly property string albumName: {
        const entry = albums.find(album => album.key === albumKey)
        return entry ? entry.name : ""
    }
    readonly property bool loading: !!backend && backend.galleryLoading === true
    readonly property string failure: backend && backend.galleryError ? backend.galleryError : ""
    readonly property string heading: albumKey.length ? albumName : page === "albums" ? qsTr("Albums")
        : multiple ? qsTr("Choose photos") : qsTr("Choose a photo")
    readonly property string detail: selectedTokens.length
        ? (selectedTokens.length >= selectionLimit ? qsTr("%1 selected, the most allowed").arg(selectionLimit)
                                                   : qsTr("%1 selected").arg(selectedTokens.length))
        : page === "albums" && !albumKey.length
            ? (albums.length === 1 ? qsTr("1 album") : qsTr("%1 albums").arg(albums.length))
        : requesterName.length ? qsTr("%1 gets only what you pick").arg(requesterName)
                               : qsTr("Only what you pick is shared")

    function reset() {
        slide.stop()
        previewed = null
        previewProgress = 0
        previewFrom = null
        page = "photos"
        level = 0
        albumKey = ""
        albumDealt = true
        albumOrigin = null
        searching = false
        query = ""
        search.text = ""
        selected = ({})
        timeline.contentY = 0
    }

    function focusGallery() {
        if (page === "albums" && !albumKey.length) albumList.forceActiveFocus()
        else picker.forceActiveFocus()
    }

    function toggleSearch() {
        searching = !searching
        if (searching) {
            page = "photos"
            albumKey = ""
            Qt.callLater(search.forceActiveFocus)
        } else {
            query = ""
            search.text = ""
            focusGallery()
        }
    }

    function showPage(name, chosenLevel) {
        albumKey = ""
        page = name
        if (name === "photos") level = chosenLevel
    }

    function openAlbum(key, origin) {
        albumOrigin = origin
        albumDealt = origin === null || reducedMotion
        albumKey = key
        page = "albums"
        if (!albumDealt) deal.restart()
    }

    function back() {
        if (previewed) { closePreview(); return true }
        if (albumKey.length) { albumKey = ""; return true }
        if (searching) { toggleSearch(); return true }
        return false
    }

    function select(key) {
        const photo = photos.find(entry => entry.key === key)
        if (!photo || !backend || backend.busy) return
        if (!multiple) {
            openPreview(photo, albumKey.length ? albumGrid : timeline)
            return
        }
        const next = Object.assign({}, selected)
        if (next[key]) delete next[key]
        else if (selectedTokens.length < selectionLimit) next[key] = true
        selected = next
    }

    function openPreview(photo, grid) {
        searchKeyboardAway()
        previewFrom = grid.rectFor(photo.key, picker) || {x: width / 2 - 100, y: height / 2 - 100, w: 200, h: 200}
        previewed = photo
        run(1)
    }

    function closePreview() { run(0) }

    function searchKeyboardAway() { search.focus = false }

    function run(target) {
        slide.stop()
        if (reducedMotion) {
            previewProgress = target
            if (target === 0) previewed = null
            return
        }
        slide.to = target
        slide.start()
    }

    function use() {
        if (previewed && backend && !backend.busy) chosen([previewed.key])
    }

    NumberAnimation {
        id: slide
        target: picker; property: "previewProgress"
        duration: 260; easing.type: Easing.OutCubic
        onFinished: if (to === 0) picker.previewed = null
    }
    Timer { id: deal; interval: 30; onTriggered: picker.albumDealt = true }

    Item {
        id: browser
        anchors.fill: parent
        enabled: !picker.previewed

        GlyphButton {
            objectName: "portalPhotoChooserBackButton"
            x: 12; y: 28
            kind: picker.albumKey.length ? "back" : "close"
            Accessible.name: picker.albumKey.length ? qsTr("Back to albums") : qsTr("Cancel")
            onClicked: if (picker.albumKey.length) picker.back(); else picker.cancelRequested()
        }
        Text {
            objectName: "portalPhotoChooserTitle"
            x: 98; y: 30; width: parent.width - x - 104; height: 80
            text: picker.heading
            color: "white"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: 58
            fontSizeMode: Text.HorizontalFit; minimumPixelSize: 36
            verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
        }
        Text {
            objectName: "portalPhotoChooserDetail"
            x: 100; y: 112; width: parent.width - x - 36
            text: picker.detail
            color: "#e4e9eb"; font.family: Fonts.family; font.pixelSize: 26; font.weight: Font.Light
            elide: Text.ElideRight
        }
        GlyphButton {
            objectName: "portalPhotoChooserSearchButton"
            x: parent.width - 100; y: 36
            kind: "search"; Accessible.name: qsTr("Search photos")
            onClicked: picker.toggleSearch()
        }
        TextField {
            id: search
            objectName: "portalPhotoChooserSearchField"
            x: 40; y: 150; width: parent.width - 80; height: 66
            visible: picker.searching
            placeholderText: qsTr("Search names, albums, months")
            color: "white"; placeholderTextColor: "#cdd4d7"
            font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
            leftPadding: 2; rightPadding: 2
            background: Item {
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: "#a6ffffff" }
            }
            onTextChanged: picker.query = text
            onAccepted: focus = false
        }

        TileGrid {
            id: timeline
            objectName: "portalGalleryGrid"
            x: 36; y: picker.searching ? 234 : 158; width: parent.width - 72
            height: Math.max(0, parent.height - y - (picker.selectedTokens.length ? 256 : 148))
            visible: picker.page === "photos" && !picker.albumKey.length
            photos: picker.page === "photos" ? picker.visiblePhotos : []
            level: picker.level
            selecting: picker.multiple; selected: picker.selected
            reducedMotion: picker.reducedMotion
            onTapped: key => picker.select(key)
            PinchHandler {
                target: null
                onActiveChanged: if (!active) {
                    if (activeScale > 1.25 && picker.level > 0) --picker.level
                    else if (activeScale < 0.8 && picker.level < 2) ++picker.level
                }
            }
        }
        TileGrid {
            id: albumGrid
            objectName: "portalGalleryAlbumPhotos"
            x: 36; y: 158; width: parent.width - 72
            height: Math.max(0, parent.height - y - (picker.selectedTokens.length ? 148 : 36))
            visible: picker.albumKey.length > 0
            flat: true
            origin: picker.albumOrigin
            dealt: picker.albumDealt
            photos: picker.albumKey.length ? picker.visiblePhotos : []
            selecting: picker.multiple; selected: picker.selected
            reducedMotion: picker.reducedMotion
            onTapped: key => picker.select(key)
        }
        GridView {
            id: albumList
            objectName: "portalGalleryAlbumGrid"
            x: 36; y: 158; width: parent.width - 72
            height: Math.max(0, parent.height - y - (picker.selectedTokens.length ? 256 : 148))
            visible: picker.page === "albums" && !picker.albumKey.length
            cellWidth: width / 2; cellHeight: cellWidth + 96
            model: picker.albums; clip: true; boundsBehavior: Flickable.StopAtBounds
            delegate: AbstractButton {
                id: stack
                required property var modelData
                objectName: "portalGalleryAlbumStack"
                width: albumList.cellWidth; height: albumList.cellHeight
                Accessible.name: qsTr("Open %1").arg(modelData.name)
                background: null
                onClicked: {
                    const point = cover.mapToItem(albumGrid.contentItem, 0, 0)
                    picker.openAlbum(modelData.key, {x: point.x, y: point.y, w: cover.width, h: cover.height})
                }
                contentItem: Item {
                    Repeater {
                        model: stack.modelData.covers.length
                        PhotoTile {
                            required property int index
                            readonly property int depth: stack.modelData.covers.length - 1 - index
                            x: 30; y: 18; width: stack.width - 60; height: width
                            z: -depth
                            rotation: [0, -7, 6][depth] * (stack.down ? 1.5 : 1)
                            Behavior on rotation { NumberAnimation { duration: picker.reducedMotion ? 0 : 160; easing.type: Easing.OutCubic } }
                            photoSource: stack.modelData.covers[depth]
                            radius: 20; enabled: false
                        }
                    }
                    Item { id: cover; x: 30; y: 18; width: stack.width - 60; height: width }
                    Text {
                        x: 30; anchors.top: cover.bottom; anchors.topMargin: 22; width: cover.width; elide: Text.ElideRight
                        text: stack.modelData.name; color: "white"; font.family: Fonts.family; font.pixelSize: 34; font.weight: Font.Light
                    }
                    Text {
                        x: 30; anchors.top: cover.bottom; anchors.topMargin: 64
                        text: stack.modelData.count === 1 ? qsTr("1 photo") : qsTr("%1 photos").arg(stack.modelData.count)
                        color: "#dfe5e8"; font.family: Fonts.family; font.pixelSize: 25; font.weight: Font.Light
                    }
                }
            }
        }

        Text {
            objectName: "portalGalleryEmptyState"
            anchors.centerIn: parent
            width: parent.width - 80
            visible: picker.loading || picker.failure.length > 0
                || picker.page === "albums" && !picker.albumKey.length && picker.albums.length === 0
                || (picker.page === "photos" || picker.albumKey.length > 0) && picker.visiblePhotos.length === 0
            text: picker.loading ? qsTr("Loading photos…") : picker.failure.length ? picker.failure
                : picker.searching && picker.query.length ? qsTr("No matching photos") : qsTr("No photos yet")
            color: "#e4e9eb"; font.family: Fonts.family; font.pixelSize: 30; font.weight: Font.Light
            horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
        }

        Rectangle {
            id: levels
            objectName: "portalPhotoChooserTabs"
            x: 40; width: parent.width - 80; height: 96; radius: 48; color: "#6ba0a8ac"
            anchors.bottom: parent.bottom; anchors.bottomMargin: 40
            visible: !picker.albumKey.length && !picker.searching
            readonly property int choice: picker.page === "albums" ? 3 : picker.level
            Rectangle {
                x: 10 + levels.choice * ((levels.width - 20) / 4); y: 10
                width: (levels.width - 20) / 4; height: 76; radius: 38; color: "#33ffffff"
                Behavior on x { NumberAnimation { duration: picker.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
            }
            Row {
                x: 10; y: 10
                Repeater {
                    model: [qsTr("Days"), qsTr("Months"), qsTr("Years"), qsTr("Albums")]
                    AbstractButton {
                        required property int index
                        required property string modelData
                        objectName: "portalPhotoChooserLevel_" + index
                        width: (levels.width - 20) / 4; height: 76
                        Accessible.name: modelData
                        background: null
                        onClicked: picker.showPage(index === 3 ? "albums" : "photos", index)
                        contentItem: Text {
                            text: parent.modelData; color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                            opacity: parent.index === levels.choice ? 1 : 0.75
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }

        AbstractButton {
            objectName: "portalGalleryConfirmButton"
            visible: picker.multiple && picker.selectedTokens.length > 0
            enabled: !!picker.backend && !picker.backend.busy
            width: Math.min(420, parent.width - 80); height: 92
            x: (parent.width - width) / 2
            y: levels.visible ? levels.y - height - 16 : parent.height - height - 40
            onClicked: picker.chosen(picker.selectedTokens)
            background: Rectangle { radius: 46; color: parent.down ? "#d5dbde" : "white" }
            contentItem: Text {
                text: picker.selectedTokens.length === 1 ? qsTr("Add 1 photo")
                                                         : qsTr("Add %1 photos").arg(picker.selectedTokens.length)
                color: "#1e272c"; font.family: Fonts.family; font.pixelSize: 34
                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            }
        }
    }

    Item {
        id: preview
        objectName: "portalPhotoPreview"
        anchors.fill: parent
        visible: picker.previewed !== null
        readonly property real areaTop: 150
        readonly property real areaHeight: Math.max(1, height - areaTop - 160)
        readonly property real aspect: thumbnail.implicitWidth > 0 && thumbnail.implicitHeight > 0
            ? thumbnail.implicitWidth / thumbnail.implicitHeight : 1
        readonly property real fitWidth: Math.min(width, areaHeight * aspect)
        readonly property real fitHeight: fitWidth / aspect
        function between(from, to) { return from + (to - from) * picker.previewProgress }

        MouseArea { anchors.fill: parent; preventStealing: true }
        Rectangle { anchors.fill: parent; radius: 24; color: "#ff0c0f12"; opacity: picker.previewProgress }

        Item {
            objectName: "portalPhotoPreviewFrame"
            x: preview.between(picker.previewFrom ? picker.previewFrom.x : 0, (preview.width - preview.fitWidth) / 2)
            y: preview.between(picker.previewFrom ? picker.previewFrom.y : 0, preview.areaTop + (preview.areaHeight - preview.fitHeight) / 2)
            width: preview.between(picker.previewFrom ? picker.previewFrom.w : 0, preview.fitWidth)
            height: preview.between(picker.previewFrom ? picker.previewFrom.h : 0, preview.fitHeight)
            clip: true
            Image {
                id: thumbnail
                anchors.fill: parent
                source: picker.previewed ? picker.previewed.url : ""
                sourceSize: Qt.size(480, 480)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true; autoTransform: true
            }
            Image {
                anchors.fill: parent
                source: picker.previewed ? picker.previewed.url : ""
                sourceSize: Qt.size(1536, 1536)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true; autoTransform: true; cache: false
                visible: status === Image.Ready
            }
        }

        Item {
            anchors.fill: parent
            opacity: picker.previewProgress
            GlyphButton {
                objectName: "portalPhotoPreviewBack"
                x: 12; y: 28
                kind: "back"; Accessible.name: qsTr("Back to all photos")
                onClicked: picker.closePreview()
            }
            Text {
                x: 100; y: 32; width: parent.width - x - 36
                text: picker.previewed ? picker.previewed.dateLabel : ""
                color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                elide: Text.ElideRight
            }
            Text {
                x: 100; y: 76; width: parent.width - x - 36
                text: picker.previewed ? picker.previewed.timeLabel + " · " + picker.previewed.album : ""
                color: "#cfd6da"; font.family: Fonts.family; font.pixelSize: 25; font.weight: Font.Light
                elide: Text.ElideRight
            }
            AbstractButton {
                objectName: "portalPhotoPreviewUse"
                enabled: !!picker.backend && !picker.backend.busy
                width: Math.min(420, parent.width - 80); height: 92
                x: (parent.width - width) / 2; y: parent.height - height - 40
                onClicked: picker.use()
                background: Rectangle { radius: 46; color: parent.down ? "#d5dbde" : "white" }
                contentItem: Text {
                    text: qsTr("Use this photo")
                    color: "#1e272c"; font.family: Fonts.family; font.pixelSize: 34
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
