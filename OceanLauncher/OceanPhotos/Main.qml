import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Effects
import OpenWave.Application 1.0
import OpenWave.Controls 1.0
import OpenWave.Fonts 1.0
import OpenWave.Theme 1.0

WRApplicationWindow {
    id: root
    required property var library
    property var portalClient: null
    property var wallpaperClient: null
    property var trashClient: null
    property bool openImportedPhoto: false
    property bool showStatusBar: false
    property bool captureMode: false
    property bool reducedMotion: false
    property string initialView: "photos"
    property int selectedIndex: 0
    property string currentPage: initialView === "albums" ? "albums" : "photos"
    property bool viewerOpen: false
    property bool searching: false
    property bool selecting: false
    property var selected: ({})
    property var removing: ({})
    property string albumFilter: ""
    property var albumOrigin: null
    property bool albumDealt: true
    property int level: 0
    property real zoom: 1
    property bool slideshow: false
    property alias infoOpen: viewer.infoOpen
    property var viewerOrder: []
    property var viewerPaths: []
    property string viewerPath: ""
    property bool albumPicking: false
    property string choosingFor: ""
    property bool choosingNew: false
    property string albumPrompt: ""
    property string albumPromptError: ""
    property string toastText: ""
    property string undoToken: ""
    property var pendingTrash: []
    readonly property var photo: library.photos[selectedIndex] || ({})
    readonly property real uiScale: Math.min(1, width / 686, height / 1220)
    readonly property bool hasLibrary: library.libraryAvailable === true
    readonly property var visiblePhotos: {
        const query = searching ? search.text.toLowerCase() : ""
        const result = []
        const photos = library.photos
        for (let index = 0; index < photos.length; ++index) {
            const photo = photos[index]
            if (albumFilter.length && photo.album !== albumFilter && !(photo.albumKeys || []).includes(albumFilter)) continue
            if (choosingFor.length && !choosingNew && (photo.albumKeys || []).includes("user:" + choosingFor)) continue
            if (query.length && !(photo.title + " " + photo.album + " " + (photo.monthLabel || photo.dateLabel || "") + " " + (photo.yearLabel || "")).toLowerCase().includes(query)) continue
            result.push(Object.assign({}, photo, {index: index, key: photo.path || String(index)}))
        }
        return result
    }
    readonly property var sections: {
        const result = []
        for (const photo of visiblePhotos) {
            let section = result.find(group => group.label === photo.dateLabel)
            if (!section) { section = {label: photo.dateLabel, photos: []}; result.push(section) }
            section.photos.push(photo)
        }
        return result
    }
    readonly property var albumEntry: (library.albums || []).find(album => album.key === albumFilter || album.name === albumFilter) || null
    readonly property var selectedKeys: Object.keys(selected)
    readonly property string userAlbumName: albumFilter.startsWith("user:") ? albumFilter.slice(5) : ""
    width: 768; height: 1366
    visible: true; title: qsTr("Gallery"); color: "#454e53"
    font.family: Fonts.family
    flags: Qt.Window | Qt.FramelessWindowHint
    Component.onCompleted: {
        if (library.error.length) showToast(library.error)
        if (initialView === "viewer" && library.photos.length > 0) openPhoto(0)
    }
    onActiveChanged: if (active && hasLibrary) library.refresh()

    function showToast(text, token) {
        toastText = text
        undoToken = token || ""
        toastTimer.interval = undoToken.length ? 6000 : 3500
        toastTimer.restart()
    }
    function openPhoto(index) {
        if (index < 0 || index >= library.photos.length) return
        let order = visiblePhotos.map(photo => photo.index)
        if (!order.includes(index)) order = library.photos.map((photo, position) => position)
        viewerOrder = order
        selectedIndex = index; zoom = 1; viewer.infoOpen = false; viewer.albumPicking = false
        rememberViewer()
        const wasOpen = viewerOpen
        viewerOpen = true
        if (!wasOpen) {
            const grid = albumFilter.length ? albumGrid : timeline
            const key = (library.photos[index] || {}).path || String(index)
            viewer.present(grid.visible ? grid.rectFor(key, viewer) : null)
        }
    }
    function closeViewer() {
        if (!viewerOpen) return
        const grid = albumFilter.length ? albumGrid : timeline
        const key = photo.path || String(selectedIndex)
        viewer.retreat(grid.rectFor(key, viewer))
        viewerOpen = false
        slideshow = false
        zoom = 1
    }
    function showIndex(index) {
        if (index === undefined || index < 0 || index >= library.photos.length) return
        selectedIndex = index; zoom = 1
        rememberViewer()
    }
    function rememberViewer() {
        viewerPaths = viewerOrder.map(position => (library.photos[position] || {}).path || "")
        viewerPath = (library.photos[selectedIndex] || {}).path || ""
    }
    function followViewer() {
        if (!viewerOpen || !viewerPath.length || !library.indexOfPath) return
        const index = library.indexOfPath(viewerPath)
        if (index < 0) return
        viewerOrder = viewerPaths.map(path => library.indexOfPath(path)).filter(position => position >= 0)
        selectedIndex = index
        rememberViewer()
    }
    function step(direction) {
        const order = viewerOrder.length ? viewerOrder : library.photos.map((photo, position) => position)
        if (!order.length) return
        const position = Math.max(0, order.indexOf(selectedIndex))
        showIndex(order[(position + direction + order.length) % order.length])
    }
    function startSlideshow() {
        const order = viewerOpen ? viewerOrder : visiblePhotos.map(photo => photo.index)
        if (!order.length) return
        slideshow = true
        moments.items = order.map(index => library.photos[index])
        moments.start(viewerOpen ? Math.max(0, order.indexOf(selectedIndex)) : 0)
    }
    function stopSlideshow() {
        if (viewerOpen && moments.photo.path && library.indexOfPath) showIndex(library.indexOfPath(moments.photo.path))
        else if (viewerOpen) showIndex(viewerOrder[moments.position])
        slideshow = false
    }
    onSlideshowChanged: if (!slideshow) moments.open = false
    function back() {
        if (menu.opened) { menu.close(); return }
        if (slideshow) { stopSlideshow(); return }
        if (albumPrompt.length) { albumPrompt = ""; return }
        if (choosingFor.length) { cancelChoosing(); return }
        if (viewer.albumPicking) { viewer.albumPicking = false; return }
        if (albumPicking) { albumPicking = false; return }
        if (viewer.infoOpen) { viewer.infoOpen = false; return }
        if (viewerOpen) { closeViewer(); return }
        if (selecting) { selecting = false; selected = ({}); return }
        if (searching) { searching = false; return }
        if (albumFilter.length) { closeAlbum(); return }
        if (currentPage === "albums") { currentPage = "photos"; return }
        root.showMinimized()
    }
    function toggleSelection(key) {
        const changed = Object.assign({}, selected)
        if (changed[key]) delete changed[key]; else changed[key] = true
        selected = changed
    }
    function tileTapped(key) {
        if (selecting) { toggleSelection(key); return }
        const entry = visiblePhotos.find(photo => photo.key === key)
        if (entry) openPhoto(entry.index)
    }
    function tileHeld(key) {
        if (!selecting) { selecting = true; selected = ({}) }
        toggleSelection(key)
    }
    function openAlbum(key, origin) {
        albumOrigin = origin
        albumDealt = origin === null || captureMode || reducedMotion
        albumFilter = key
        currentPage = "albums"
        if (!albumDealt) dealTimer.restart()
    }
    function closeAlbum() {
        selecting = false; selected = ({})
        albumFilter = ""
        currentPage = "albums"
    }
    function askAlbum(mode) {
        albumPromptError = ""
        albumPrompt = mode
    }
    function confirmAlbum(name) {
        const mode = albumPrompt
        const current = userAlbumName
        if (mode === "delete") {
            albumPrompt = ""
            closeAlbum()
            if (library.deleteAlbum(current)) showToast(qsTr("Album deleted"))
            else showToast(qsTr("The album could not be deleted."))
            return
        }
        if (mode === "rename" && name === current) { albumPrompt = ""; return }
        if (library.userAlbums().includes(name)) { albumPromptError = qsTr("There is already an album with this name."); return }
        albumPrompt = ""
        if (mode === "new") beginChoosing(name, true)
        else if (library.renameAlbum(current, name)) albumFilter = "user:" + name
        else showToast(qsTr("The album could not be renamed."))
    }
    function beginChoosing(name, isNew) {
        choosingFor = name; choosingNew = isNew
        searching = false; albumFilter = ""; currentPage = "photos"
        selected = ({}); selecting = true
    }
    function endChoosing() {
        selecting = false; selected = ({})
        choosingFor = ""; choosingNew = false
    }
    function cancelChoosing() {
        const back = choosingNew ? "" : "user:" + choosingFor
        endChoosing()
        if (back.length) openAlbum(back, null)
        else currentPage = "albums"
    }
    function finishChoosing() {
        const name = choosingFor
        const paths = pathsOf(selectedKeys)
        const done = choosingNew ? library.createAlbum(name, paths) : library.addToAlbum(name, paths)
        if (!done) { showToast(qsTr("The album could not be saved.")); return }
        endChoosing()
        openAlbum("user:" + name, null)
    }
    function removeSelectedFromAlbum() {
        const paths = pathsOf(selectedKeys)
        if (!paths.length) return
        if (!library.removeFromAlbum(userAlbumName, paths)) { showToast(qsTr("The album could not be saved.")); return }
        selecting = false; selected = ({})
        showToast(paths.length === 1 ? qsTr("1 photo removed from the album") : qsTr("%1 photos removed from the album").arg(paths.length))
    }
    function choosePhotos(single) {
        if (!portalClient) { if (single) imageDialog.open(); else folderDialog.open(); return }
        if (portalClient.busy) return
        openImportedPhoto = single
        const options = {title: qsTr("Choose photos"), mimeTypes: library.supportedMimeTypes, requestIdentifier: "gallery-photos"}
        if (single) portalClient.openFile(options); else portalClient.openFiles(options)
    }
    function pathsOf(keys) {
        const wanted = {}
        for (const key of keys) wanted[key] = true
        return library.photos.filter((photo, index) => wanted[photo.path || String(index)]).map(photo => photo.path).filter(Boolean)
    }
    function favoriteSelected() {
        const paths = pathsOf(selectedKeys)
        if (!paths.length) return
        const all = library.photos.filter(photo => paths.includes(photo.path)).every(photo => photo.favorite)
        library.setFavorites(paths, !all)
        showToast(all ? qsTr("Removed from favourites") : qsTr("Added to favourites"))
        selecting = false; selected = ({})
    }
    function addSelectedToAlbum(name) {
        const paths = pathsOf(selectedKeys)
        if (paths.length && library.addToAlbum(name, paths)) showToast(qsTr("Added to “%1”").arg(name))
        selecting = false; selected = ({})
    }
    function trashPaths(paths) {
        if (!trashClient) { showToast(qsTr("Moving to Trash is not available here.")); return }
        const owned = library.photos.filter(photo => paths.includes(photo.path) && !photo.imported).map(photo => photo.path)
        if (!owned.length) { showToast(qsTr("Imported copies cannot be moved to the Trash.")); return }
        if (owned.length > 200) { showToast(qsTr("Move at most 200 photos at a time.")); return }
        trashClient.trash(owned)
    }
    function finishTrash() {
        const moved = pendingTrash
        pendingTrash = []
        const current = photo.path
        const order = viewerOrder.map(index => (library.photos[index] || {}).path)
        const position = Math.max(0, order.indexOf(current))
        library.removePaths(moved)
        removing = ({})
        if (viewerOpen) {
            const remaining = order.filter(path => !moved.includes(path))
            viewerOrder = remaining.map(path => library.indexOfPath(path)).filter(index => index >= 0)
            if (!viewerOrder.length) { viewerOpen = false; viewer.retreat(null) }
            else selectedIndex = viewerOrder[Math.min(position, viewerOrder.length - 1)]
            rememberViewer()
        }
    }

    Timer { id: dealTimer; interval: 30; onTriggered: root.albumDealt = true }
    Timer { id: toastTimer; onTriggered: { root.toastText = ""; root.undoToken = "" } }
    Timer { id: removeTimer; interval: root.reducedMotion || root.captureMode ? 0 : 180; onTriggered: root.finishTrash() }
    Shortcut { sequences: ["Escape", "Back"]; onActivated: root.back() }
    Shortcut { sequence: "Right"; enabled: root.viewerOpen && !root.slideshow; onActivated: root.step(1) }
    Shortcut { sequence: "Left"; enabled: root.viewerOpen && !root.slideshow; onActivated: root.step(-1) }

    Item {
        id: screen
        width: root.width / root.uiScale; height: root.height / root.uiScale
        scale: root.uiScale; transformOrigin: Item.TopLeft
        clip: true
        Image {
            id: backdrop
            anchors.fill: parent
            source: root.wallpaperClient ? root.wallpaperClient.source : root.library.photos.length ? root.library.photos[0].url : ""
            fillMode: Image.PreserveAspectCrop; sourceSize: Qt.size(768, 1366)
            visible: GraphicsInfo.api === GraphicsInfo.Software
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
            asynchronous: true
        }
        MultiEffect { anchors.fill: parent; visible: GraphicsInfo.api !== GraphicsInfo.Software; source: backdrop; blurEnabled: true; blurMax: 64; blur: 1; autoPaddingEnabled: false }
        Rectangle { anchors.fill: parent; color: "#aa283035" }

        Item {
            id: status
            visible: root.showStatusBar; height: root.showStatusBar || root.portalClient ? 70 : 0; width: parent.width; z: 20
            Rectangle { x: 22; y: 23; width: 48; height: 25; radius: 2; color: "white" }
            Text { x: 94; y: 10; text: Qt.formatTime(new Date(), "h:mm AP"); color: "white"; font.pixelSize: 36 }
        }

        Item {
            id: collection
            x: 0; y: status.height; width: parent.width; height: parent.height - y
            visible: !root.viewerOpen || !viewer.settled
            readonly property string heading: root.choosingFor.length && !root.selectedKeys.length ? qsTr("Add photos")
                : root.selecting ? (root.selectedKeys.length === 1 ? qsTr("1 selected") : qsTr("%1 selected").arg(root.selectedKeys.length))
                : root.albumFilter.length ? (root.albumEntry ? root.albumEntry.name : root.albumFilter)
                : root.currentPage === "albums" ? qsTr("Albums") : qsTr("Gallery")

            GlyphButton { x: 12; y: 28; visible: root.albumFilter.length > 0 && !root.selecting; kind: "back"; Accessible.name: qsTr("Back to albums"); onClicked: root.closeAlbum() }
            CrossfadeTitle {
                x: root.albumFilter.length && !root.selecting ? 96 : 40; y: 30; height: 80
                width: Math.min(440, (addButton.visible ? addButton.x : parent.width - 180) - x - 12)
                text: collection.heading
                color: "white"; font: Qt.font({family: Fonts.family, pixelSize: 64, weight: Font.ExtraLight})
                animate: !root.captureMode && !root.reducedMotion
                horizontalAlignment: Text.AlignLeft
            }
            Text {
                objectName: "gallerySubtitle"
                x: 42; y: 112; width: parent.width - 84; elide: Text.ElideRight
                visible: !root.selecting || root.choosingFor.length > 0
                text: root.choosingFor.length ? qsTr("to “%1”").arg(root.choosingFor)
                    : root.library.scanning === true && !root.library.photos.length ? qsTr("Looking for photos…")
                    : root.currentPage === "albums" && !root.albumFilter.length
                        ? ((root.library.albums || []).length === 1 ? qsTr("1 album") : qsTr("%1 albums").arg((root.library.albums || []).length))
                    : root.visiblePhotos.length === 1 ? qsTr("1 photo") : qsTr("%1 photos").arg(root.visiblePhotos.length)
                color: "#e4e9eb"; font.pixelSize: 26; font.weight: Font.Light
            }
            GlyphButton {
                id: addButton
                objectName: "galleryAlbumAdd"
                x: parent.width - 260; y: 36; kind: "plus"
                visible: !root.selecting && (root.userAlbumName.length > 0 || (root.currentPage === "albums" && !root.albumFilter.length))
                Accessible.name: root.userAlbumName.length ? qsTr("Add photos to this album") : qsTr("New album")
                onClicked: root.userAlbumName.length ? root.beginChoosing(root.userAlbumName, false) : root.askAlbum("new")
            }
            GlyphButton {
                x: parent.width - 180; y: 36; visible: !root.selecting; kind: "search"; Accessible.name: qsTr("Search photos")
                onClicked: { root.searching = !root.searching; if (root.searching) { root.currentPage = "photos"; root.albumFilter = ""; search.forceActiveFocus() } }
            }
            GlyphButton {
                objectName: "galleryMenuButton"; x: parent.width - 100; y: 36; visible: !root.selecting; kind: "menu"; Accessible.name: qsTr("Gallery menu")
                onClicked: menu.open()
            }
            GlyphButton { x: parent.width - 100; y: 36; visible: root.selecting; kind: "close"; Accessible.name: qsTr("Stop selecting"); onClicked: root.back() }
            WRTextField {
                id: search
                objectName: "gallerySearch"
                x: 40; y: 150; width: parent.width - 80; height: 66
                visible: root.searching
                placeholderText: qsTr("Search names, albums, months"); color: "white"
                fontPixelSize: 32; fontWeight: Font.Light
                background: Rectangle { color: "transparent"; Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: "#a6ffffff" } }
            }

            TileGrid {
                id: timeline
                objectName: "galleryTimeline"
                x: 36; y: root.searching ? 234 : 158; width: parent.width - 72
                height: parent.height - y - 148
                visible: root.currentPage === "photos" && !root.albumFilter.length
                photos: visible || root.currentPage === "photos" ? root.visiblePhotos : []
                level: root.level
                selecting: root.selecting; selected: root.selected; removing: root.removing
                reducedMotion: root.reducedMotion || root.captureMode
                onTapped: key => root.tileTapped(key)
                onHeld: key => root.tileHeld(key)
                PinchHandler {
                    target: null
                    onActiveChanged: if (!active) {
                        if (activeScale > 1.25 && root.level > 0) --root.level
                        else if (activeScale < 0.8 && root.level < 2) ++root.level
                    }
                }
            }
            TileGrid {
                id: albumGrid
                objectName: "galleryAlbumGrid"
                x: 36; y: 158; width: parent.width - 72
                height: parent.height - y - 36
                visible: root.albumFilter.length > 0
                flat: true
                origin: root.albumOrigin
                dealt: root.albumDealt
                photos: root.albumFilter.length ? root.visiblePhotos : []
                selecting: root.selecting; selected: root.selected; removing: root.removing
                reducedMotion: root.reducedMotion || root.captureMode
                onTapped: key => root.tileTapped(key)
                onHeld: key => root.tileHeld(key)
            }
            GridView {
                id: albums
                objectName: "galleryAlbums"
                x: 36; y: 158; width: parent.width - 72; height: parent.height - y - 148
                visible: root.currentPage === "albums" && !root.albumFilter.length
                cellWidth: width / 2; cellHeight: cellWidth + 96
                model: root.library.albums || []; clip: true; boundsBehavior: Flickable.StopAtBounds
                delegate: AbstractButton {
                    id: stack
                    required property var modelData
                    objectName: "galleryAlbumStack"
                    width: albums.cellWidth; height: albums.cellHeight
                    Accessible.name: qsTr("Open %1").arg(modelData.name)
                    background: null
                    onClicked: {
                        const point = cover.mapToItem(albumGrid.contentItem, 0, 0)
                        root.openAlbum(modelData.key || modelData.name, {x: point.x, y: point.y, w: cover.width, h: cover.height})
                    }
                    contentItem: Item {
                        Repeater {
                            model: Math.min(3, (stack.modelData.covers || [stack.modelData.cover]).length)
                            PhotoTile {
                                required property int index
                                readonly property int depth: Math.min(3, (stack.modelData.covers || [stack.modelData.cover]).length) - 1 - index
                                x: 30; y: 18; width: stack.width - 60; height: width
                                z: -depth
                                rotation: [0, -7, 6][depth] * (stack.down ? 1.5 : 1)
                                Behavior on rotation { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                                photoSource: (stack.modelData.covers || [stack.modelData.cover])[depth]
                                radius: 20; enabled: false
                            }
                        }
                        Item { id: cover; x: 30; y: 18; width: stack.width - 60; height: width }
                        Rectangle {
                            objectName: "galleryAlbumEmpty"
                            anchors.fill: cover; radius: 20
                            visible: stack.modelData.count === 0
                            color: stack.down ? "#20ffffff" : "transparent"
                            border.color: "#a6ffffff"; border.width: 2
                        }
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

            Column {
                x: 70; y: 420; width: parent.width - 140; spacing: 28
                visible: root.visiblePhotos.length === 0 && root.currentPage === "photos" && !root.choosingFor.length && root.library.scanning !== true
                Image { width: 160; height: 160; source: "assets/icon.svg"; anchors.horizontalCenter: parent.horizontalCenter }
                Text { width: parent.width; text: root.searching ? qsTr("No matching photos") : qsTr("Your photos, in one place"); color: "white"; font.pixelSize: 42; font.weight: Font.ExtraLight; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap }
                Text {
                    width: parent.width; visible: !root.searching && !root.hasLibrary && root.portalClient !== null
                    text: qsTr("To see your folders here, allow Gallery to read your library in Settings.")
                    color: "#dfe5e8"; font.pixelSize: 28; font.weight: Font.Light; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                }
                PillButton { anchors.horizontalCenter: parent.horizontalCenter; visible: !root.searching && !root.hasLibrary; text: root.portalClient ? qsTr("Add photos") : qsTr("Choose a folder"); onClicked: root.choosePhotos(false) }
            }

            Column {
                objectName: "galleryAlbumNothing"
                x: 70; y: 420; width: parent.width - 140; spacing: 28
                visible: root.visiblePhotos.length === 0 && (root.choosingFor.length > 0 || (root.userAlbumName.length > 0 && !root.selecting))
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                    text: root.choosingFor.length ? qsTr("No other photos to add") : qsTr("No photos in this album yet")
                    color: "white"; font.family: Fonts.family; font.pixelSize: 42; font.weight: Font.ExtraLight
                }
                PillButton {
                    objectName: "galleryAlbumFill"
                    anchors.horizontalCenter: parent.horizontalCenter; visible: !root.choosingFor.length; text: qsTr("Add photos")
                    onClicked: root.beginChoosing(root.userAlbumName, false)
                }
            }

            Rectangle {
                id: levels
                objectName: "galleryLevels"
                x: 40; width: parent.width - 80; height: 96; radius: 48; color: "#6ba0a8ac"
                anchors.bottom: parent.bottom; anchors.bottomMargin: 40
                visible: opacity > 0
                opacity: !root.selecting && !root.albumFilter.length && !root.searching ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: root.captureMode ? 0 : 220 } }
                readonly property int choice: root.currentPage === "albums" ? 3 : root.level
                Rectangle {
                    x: 10 + levels.choice * ((levels.width - 20) / 4); y: 10
                    width: (levels.width - 20) / 4; height: 76; radius: 38; color: "#33ffffff"
                    Behavior on x { NumberAnimation { duration: root.captureMode || root.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
                }
                Row {
                    x: 10; y: 10
                    Repeater {
                        model: [qsTr("Days"), qsTr("Months"), qsTr("Years"), qsTr("Albums")]
                        AbstractButton {
                            required property int index
                            required property string modelData
                            objectName: "galleryLevel_" + index
                            width: (levels.width - 20) / 4; height: 76
                            Accessible.name: modelData
                            background: null
                            onClicked: {
                                if (index === 3) { root.currentPage = "albums"; root.albumFilter = "" }
                                else { root.currentPage = "photos"; root.albumFilter = ""; root.level = index }
                            }
                            contentItem: Text {
                                text: parent.modelData; color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                                opacity: parent.index === levels.choice ? 1 : 0.75
                                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
            }

            Rectangle {
                id: selectionBar
                objectName: "gallerySelectionBar"
                x: 60; width: parent.width - 120; height: 116; radius: 58; color: "#70a0a8ac"
                y: root.selecting ? parent.height - height - 40 : parent.height + 20
                visible: y < parent.height
                Behavior on y { NumberAnimation { duration: root.captureMode || root.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
                Row {
                    anchors.centerIn: parent; spacing: 20
                    visible: root.choosingFor.length > 0
                    PillButton { objectName: "galleryChooseCancel"; text: qsTr("Cancel"); onClicked: root.cancelChoosing() }
                    PillButton {
                        objectName: "galleryChooseDone"
                        strong: true
                        enabled: root.choosingNew || root.selectedKeys.length > 0
                        text: root.choosingNew ? qsTr("Create album") : qsTr("Add to album")
                        onClicked: root.finishChoosing()
                    }
                }
                Row {
                    anchors.centerIn: parent; spacing: root.userAlbumName.length ? 16 : 40
                    visible: !root.choosingFor.length
                    GlyphButton { objectName: "gallerySelectionRemove"; kind: "remove"; caption: qsTr("Remove"); width: 130; height: 100; visible: root.userAlbumName.length > 0; enabled: root.selectedKeys.length > 0; onClicked: root.removeSelectedFromAlbum() }
                    GlyphButton { kind: "heart"; caption: qsTr("Favourite"); width: 130; height: 100; enabled: root.selectedKeys.length > 0; onClicked: root.favoriteSelected() }
                    GlyphButton { kind: "album"; caption: qsTr("Add to"); width: 130; height: 100; enabled: root.selectedKeys.length > 0; onClicked: root.albumPicking = true }
                    GlyphButton { objectName: "gallerySelectionTrash"; kind: "trash"; caption: qsTr("Trash"); width: 130; height: 100; visible: root.trashClient !== null; enabled: root.selectedKeys.length > 0; onClicked: root.trashPaths(root.pathsOf(root.selectedKeys)) }
                }
            }
        }

        PhotoViewer {
            id: viewer
            objectName: "galleryViewer"
            x: 0; y: status.height; width: parent.width; height: parent.height - y
            insetTop: status.height
            photos: root.library.photos
            order: root.viewerOrder
            current: root.selectedIndex
            zoom: root.zoom
            open: root.viewerOpen
            captureMode: root.captureMode; reducedMotion: root.reducedMotion
            canTrash: root.trashClient !== null && !root.photo.imported
            albumNames: root.library.userAlbums ? root.library.userAlbums() : []
            onCloseRequested: root.closeViewer()
            onCurrentRequested: index => root.showIndex(index)
            onZoomRequested: value => root.zoom = value
            onFavoriteRequested: root.library.toggleFavorite(root.photo.path)
            onTrashRequested: root.trashPaths([root.photo.path])
            onSlideshowRequested: root.startSlideshow()
            onAlbumRequested: name => { if (root.library.addToAlbum(name, [root.photo.path])) root.showToast(qsTr("Added to “%1”").arg(name)) }
        }

        AlbumPicker {
            anchors.fill: parent
            shown: root.albumPicking
            names: root.albumPicking && root.library.userAlbums ? root.library.userAlbums() : []
            reducedMotion: root.reducedMotion || root.captureMode
            onPicked: name => { root.albumPicking = false; root.addSelectedToAlbum(name) }
            onDismissed: root.albumPicking = false
        }

        AlbumPrompt {
            objectName: "galleryAlbumDialog"
            anchors.fill: parent
            mode: root.albumPrompt
            albumName: root.userAlbumName
            error: root.albumPromptError
            reducedMotion: root.reducedMotion || root.captureMode
            onConfirmed: name => root.confirmAlbum(name)
            onDismissed: root.albumPrompt = ""
            onEdited: root.albumPromptError = ""
        }

        Moments {
            id: moments
            objectName: "galleryMoments"
            x: 0; y: status.height; width: parent.width; height: parent.height - y
            reducedMotion: root.reducedMotion || root.captureMode
            onCloseRequested: root.stopSlideshow()
        }

        Rectangle {
            objectName: "galleryToast"
            x: 56; width: parent.width - 112; height: 96; radius: 48; color: "#f0283035"
            y: parent.height - (root.viewerOpen ? 330 : root.selecting ? 300 : 280) + (shown ? 0 : 36)
            readonly property bool shown: root.toastText.length > 0
            opacity: shown ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: root.captureMode ? 0 : 220 } }
            Behavior on y { NumberAnimation { duration: root.captureMode || root.reducedMotion ? 0 : 220; easing.type: Easing.OutCubic } }
            Text {
                x: 40; anchors.verticalCenter: parent.verticalCenter; width: parent.width - (undo.visible ? 190 : 80); elide: Text.ElideRight
                text: root.toastText; color: "white"; font.family: Fonts.family; font.pixelSize: 30; font.weight: Font.Light
            }
            AbstractButton {
                id: undo
                objectName: "galleryUndo"
                anchors.right: parent.right; anchors.rightMargin: 20; anchors.verticalCenter: parent.verticalCenter
                width: 120; height: 76; visible: root.undoToken.length > 0
                Accessible.name: qsTr("Undo")
                background: null
                onClicked: { root.trashClient.restore(root.undoToken); root.undoToken = ""; root.toastText = "" }
                contentItem: Text { text: qsTr("Undo"); color: Theme.accentColor; font.family: Fonts.family; font.pixelSize: 32; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignHCenter }
            }
        }

        Rectangle {
            visible: root.showStatusBar; width: 232; height: 8; radius: 4
            anchors.horizontalCenter: parent.horizontalCenter; anchors.bottom: parent.bottom; anchors.bottomMargin: 9
            color: "white"; z: 30
        }
        Popup {
            id: menu
            objectName: "galleryMenu"
            scale: root.uiScale
            x: screen.width - 378; y: status.height + 116; width: 340; padding: 18
            transformOrigin: Item.TopRight
            background: Rectangle { radius: 36; color: "#f09aa2a6"; border.color: "#40ffffff" }
            contentItem: Column {
                Repeater {
                    model: [{label: qsTr("Select"), action: "select"}, {label: qsTr("Slideshow"), action: "slideshow"}]
                        .concat(root.userAlbumName.length ? [{label: qsTr("Rename album"), action: "rename"}, {label: qsTr("Delete album"), action: "delete"}] : [])
                        .concat(root.hasLibrary ? [{label: qsTr("Refresh"), action: "refresh"}]
                            : [{label: qsTr("Open image"), action: "open"}, {label: root.portalClient ? qsTr("Add photos") : qsTr("Choose folder"), action: "add"}])
                    AbstractButton {
                        required property var modelData
                        objectName: "galleryMenu_" + modelData.action
                        width: parent.width; height: 76
                        focusPolicy: Qt.NoFocus
                        Accessible.name: modelData.label
                        background: Rectangle { radius: 26; color: parent.down ? "#20ffffff" : "transparent" }
                        contentItem: Text { text: parent.modelData.label; color: "white"; font.family: Fonts.family; font.pixelSize: 34; font.weight: Font.Light; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignHCenter }
                        onClicked: {
                            menu.close()
                            const action = modelData.action
                            if (action === "select") { if (!root.albumFilter.length) root.currentPage = "photos"; root.selected = ({}); root.selecting = true }
                            if (action === "slideshow") root.startSlideshow()
                            if (action === "rename" || action === "delete") root.askAlbum(action)
                            if (action === "refresh") root.library.refresh()
                            if (action === "open") root.choosePhotos(true)
                            if (action === "add") root.choosePhotos(false)
                        }
                    }
                }
            }
            enter: Transition { NumberAnimation { property: "scale"; from: 0.02; to: root.uiScale; duration: 180; easing.type: Easing.OutCubic } }
            exit: Transition { NumberAnimation { property: "scale"; to: 0.02; duration: 140; easing.type: Easing.InCubic } }
        }
    }
    FileDialog { id: imageDialog; title: qsTr("Open image"); onAccepted: { const index = root.library.openImage(selectedFile); if (index >= 0) root.openPhoto(index) } }
    FolderDialog { id: folderDialog; title: qsTr("Choose photo folder"); onAccepted: { root.library.loadFolder(selectedFolder); root.albumFilter = ""; root.currentPage = "photos" } }
    Connections {
        target: root.library
        function onChanged() { if (root.library.error.length) root.showToast(root.library.error); root.followViewer() }
    }
    Connections {
        target: root.trashClient
        function onTrashed(token, moved) {
            if (!moved.length) { root.showToast(qsTr("Nothing was moved to the Trash.")); return }
            const keys = {}
            for (const path of moved) keys[path] = true
            root.removing = keys
            root.pendingTrash = moved
            root.selecting = false; root.selected = ({})
            removeTimer.restart()
            root.showToast(moved.length === 1 ? qsTr("1 photo moved to Trash") : qsTr("%1 photos moved to Trash").arg(moved.length), token)
        }
        function onRestored(count) {
            root.library.refresh()
            root.showToast(count === 1 ? qsTr("1 photo restored") : qsTr("%1 photos restored").arg(count))
        }
        function onFailed(message) { if (message !== "Cancelled") root.showToast(message) }
    }
    Connections {
        target: root.portalClient
        function onCompleted(grants) {
            let first = -1
            for (const grant of grants) {
                const index = root.library.importImage(grant.temporaryCopy(), grant.name)
                if (first < 0 && index >= 0) first = index
            }
            root.currentPage = "photos"; root.albumFilter = ""
            if (root.openImportedPhoto && first >= 0) root.openPhoto(first)
            root.openImportedPhoto = false
        }
        function onCancelled() { root.openImportedPhoto = false }
        function onErrorOccurred(message) { root.openImportedPhoto = false; root.showToast(message) }
    }
}
