import QtQuick
import QtQuick.Controls
import OpenWave.Controls 1.0
import OpenWave.Fonts 1.0

Item {
    id: viewer
    property var photos: []
    property var order: []
    property int current: 0
    property real zoom: 1
    property bool open: false
    property bool infoOpen: false
    property bool chrome: true
    property bool albumPicking: false
    property bool captureMode: false
    property bool reducedMotion: false
    property bool canTrash: false
    property var albumNames: []
    property real insetTop: 0
    readonly property var photo: photos[current] || ({})
    readonly property int position: Math.max(0, order.indexOf(current))
    readonly property bool settled: open && !hero.visible
    readonly property int openDuration: captureMode || reducedMotion ? 0 : 280
    readonly property int closeDuration: captureMode || reducedMotion ? 0 : 220
    readonly property int sheetDuration: captureMode || reducedMotion ? 0 : (infoOpen || albumPicking ? 220 : 160)
    signal closeRequested()
    signal currentRequested(int index)
    signal zoomRequested(real value)
    signal favoriteRequested()
    signal trashRequested()
    signal slideshowRequested()
    signal albumRequested(string name)

    visible: open || fade.running || closer.running
    function fitted(item) {
        const aspect = item && item.aspect ? item.aspect : 1
        const availableWidth = width, availableHeight = pagerArea.baseHeight
        let w = availableWidth, h = w / aspect
        if (h > availableHeight) { h = availableHeight; w = h * aspect }
        return Qt.rect((availableWidth - w) / 2, pagerArea.baseY + (availableHeight - h) / 2, w, h)
    }
    function place(rect, radius) {
        hero.animate = false
        hero.x = rect.x; hero.y = rect.y; hero.width = rect.width; hero.height = rect.height; hero.radius = radius
        hero.animate = true
    }
    function present(from) {
        infoOpen = false; albumPicking = false; chrome = true
        closer.stop()
        if (!from || openDuration === 0) { hero.visible = false; return }
        hero.source = photo.url || ""
        place(Qt.rect(from.x, from.y, from.w, from.h), 12)
        hero.visible = true
        hero.duration = openDuration; hero.easing = Easing.OutCubic
        const target = fitted(photo)
        hero.x = target.x; hero.y = target.y; hero.width = target.width; hero.height = target.height; hero.radius = 0
        arrive.restart()
    }
    function retreat(to) {
        arrive.stop()
        infoOpen = false; albumPicking = false
        if (!to || closeDuration === 0) { hero.visible = false; return }
        hero.source = photo.url || ""
        place(fitted(photo), 0)
        hero.visible = true
        hero.duration = closeDuration; hero.easing = Easing.InCubic
        hero.x = to.x; hero.y = to.y; hero.width = to.w; hero.height = to.h; hero.radius = 12
        closer.restart()
    }
    Timer { id: arrive; interval: viewer.openDuration + 20; onTriggered: hero.visible = false }
    Timer { id: closer; interval: viewer.closeDuration + 20; onTriggered: hero.visible = false }

    Rectangle {
        objectName: "galleryViewerBackground"
        anchors.fill: parent
        anchors.topMargin: -viewer.insetTop
        color: "#161d21"
        opacity: viewer.open ? 1 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation { id: fade; duration: viewer.open ? viewer.openDuration : viewer.closeDuration; easing.type: viewer.open ? Easing.OutCubic : Easing.InCubic }
        }
        MouseArea { anchors.fill: parent; enabled: viewer.open }
    }

    Item {
        id: pagerArea
        readonly property real baseY: 116
        readonly property real baseHeight: viewer.height - 116 - 250
        x: viewer.infoOpen ? viewer.width * 0.17 : 0
        y: viewer.infoOpen ? 124 : baseY
        width: viewer.infoOpen ? viewer.width * 0.66 : viewer.width
        height: viewer.infoOpen ? 440 : baseHeight
        visible: viewer.settled
        Behavior on x { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } }
        Behavior on y { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } }
        Behavior on width { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } }
        Behavior on height { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } }
        PhotoPager {
            id: pager
            objectName: "galleryPhotoPager"
            anchors.fill: parent
            photo: viewer.photo
            previousPhoto: viewer.photos[viewer.order[(viewer.position - 1 + viewer.order.length) % Math.max(1, viewer.order.length)]] || ({})
            nextPhoto: viewer.photos[viewer.order[(viewer.position + 1) % Math.max(1, viewer.order.length)]] || ({})
            active: viewer.open && viewer.visible
            canNavigate: viewer.order.length > 1
            captureMode: viewer.captureMode; reducedMotion: viewer.reducedMotion
            zoom: viewer.zoom
            onZoomRequested: value => viewer.zoomRequested(value)
            onStepRequested: direction => viewer.currentRequested(viewer.order[(viewer.position + direction + viewer.order.length) % viewer.order.length])
            onTapped: {
                if (viewer.infoOpen) viewer.infoOpen = false
                else viewer.chrome = !viewer.chrome
            }
            onVerticalSwipe: direction => {
                if (direction < 0) viewer.infoOpen = true
                else if (viewer.infoOpen) viewer.infoOpen = false
                else viewer.closeRequested()
            }
        }
    }

    Image {
        id: hero
        property bool animate: true
        property int duration: 280
        property int easing: Easing.OutCubic
        property real radius: 0
        visible: false
        fillMode: Image.PreserveAspectCrop
        sourceSize: Qt.size(1600, 1600)
        autoTransform: true; asynchronous: false; cache: true
        Behavior on x { enabled: hero.animate; NumberAnimation { duration: hero.duration; easing.type: hero.easing } }
        Behavior on y { enabled: hero.animate; NumberAnimation { duration: hero.duration; easing.type: hero.easing } }
        Behavior on width { enabled: hero.animate; NumberAnimation { duration: hero.duration; easing.type: hero.easing } }
        Behavior on height { enabled: hero.animate; NumberAnimation { duration: hero.duration; easing.type: hero.easing } }
    }

    Item {
        id: topBar
        width: parent.width; height: 110
        opacity: viewer.open && viewer.chrome ? 1 : 0
        y: viewer.chrome ? 0 : -18
        enabled: viewer.open && viewer.chrome
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: viewer.captureMode ? 0 : 220; easing.type: Easing.InOutQuad } }
        Behavior on y { NumberAnimation { duration: viewer.captureMode ? 0 : 220; easing.type: Easing.OutCubic } }
        GlyphButton { x: 16; y: 14; kind: "back"; Accessible.name: qsTr("Back to photos"); onClicked: viewer.closeRequested() }
        CrossfadeTitle {
            objectName: "galleryPhotoTitle"
            x: 110; y: 20; width: parent.width - 220; height: 46
            text: viewer.photo.title || ""
            color: "white"; font: Qt.font({family: Fonts.family, pixelSize: 34, weight: Font.Light})
            animate: viewer.open && !viewer.captureMode && !viewer.reducedMotion
        }
        Text {
            x: 110; y: 70; width: parent.width - 220
            text: viewer.order.length ? qsTr("%1 of %2").arg(viewer.position + 1).arg(viewer.order.length) : ""
            color: "#aab4b8"; font.family: Fonts.family; font.pixelSize: 23; horizontalAlignment: Text.AlignHCenter
        }
        GlyphButton { x: parent.width - 94; y: 14; kind: "info"; Accessible.name: qsTr("Photo information"); onClicked: viewer.infoOpen = !viewer.infoOpen }
    }

    Item {
        id: bottom
        width: parent.width; height: 230
        y: parent.height - height + (viewer.chrome ? 0 : 24)
        opacity: viewer.open && viewer.chrome && !viewer.infoOpen && !viewer.albumPicking ? 1 : 0
        enabled: opacity === 1
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: viewer.captureMode ? 0 : 220; easing.type: Easing.InOutQuad } }
        Behavior on y { NumberAnimation { duration: viewer.captureMode ? 0 : 220; easing.type: Easing.OutCubic } }
        ListView {
            id: strip
            width: parent.width; height: 92
            orientation: ListView.Horizontal
            model: viewer.order
            spacing: 4
            currentIndex: viewer.position
            highlightRangeMode: ListView.StrictlyEnforceRange
            preferredHighlightBegin: width / 2 - 50
            preferredHighlightEnd: width / 2 + 50
            highlightMoveDuration: viewer.openDuration
            interactive: false
            delegate: AbstractButton {
                required property int index
                required property var modelData
                readonly property bool current: index === strip.currentIndex
                width: current ? 100 : 54; height: 86
                opacity: current ? 1 : 0.65
                Accessible.name: (viewer.photos[modelData] || ({})).title || ""
                Behavior on width { NumberAnimation { duration: viewer.openDuration; easing.type: Easing.OutCubic } }
                Behavior on opacity { NumberAnimation { duration: viewer.openDuration } }
                onClicked: viewer.currentRequested(modelData)
                contentItem: Image {
                    source: viewer.open ? (viewer.photos[modelData] || ({})).url || "" : ""
                    sourceSize: Qt.size(200, 200)
                    fillMode: Image.PreserveAspectCrop; asynchronous: true; autoTransform: true; clip: true
                }
                background: null
            }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 118; width: actions.width + 40; height: 90; radius: 45
            color: "#4da0a8ac"
            Row {
                id: actions
                anchors.centerIn: parent; spacing: 22
                GlyphButton {
                    kind: "heart"; glyphColor: viewer.photo.favorite ? "#ff9dbb" : "white"
                    scale: viewer.photo.favorite ? 1.18 : 1
                    Behavior on scale { NumberAnimation { duration: viewer.captureMode ? 0 : 220; easing.type: Easing.OutBack } }
                    Accessible.name: viewer.photo.favorite ? qsTr("Remove from favourites") : qsTr("Favourite photo")
                    onClicked: viewer.favoriteRequested()
                }
                GlyphButton { kind: "album"; Accessible.name: qsTr("Add to album"); onClicked: viewer.albumPicking = true }
                GlyphButton { kind: "play"; Accessible.name: qsTr("Play slideshow"); onClicked: viewer.slideshowRequested() }
                GlyphButton { visible: viewer.canTrash; kind: "trash"; Accessible.name: qsTr("Move to Trash"); onClicked: viewer.trashRequested() }
            }
        }
    }

    Rectangle {
        id: sheet
        objectName: "galleryDetailsSheet"
        x: 28; y: 590; width: parent.width - 56
        height: details.implicitHeight + 56
        radius: 46; color: "#57969fa6"
        transform: Scale { origin.x: sheet.width / 2; origin.y: sheet.height / 2; yScale: viewer.infoOpen || viewer.reducedMotion ? 1 : 0.02
            Behavior on yScale { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } } }
        opacity: viewer.infoOpen ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: viewer.sheetDuration; easing.type: viewer.infoOpen ? Easing.OutCubic : Easing.InCubic } }
        MouseArea { anchors.fill: parent }
        Column {
            id: details
            x: 36; y: 28; width: parent.width - 72; spacing: 0
            Text {
                width: parent.width; elide: Text.ElideMiddle
                text: viewer.photo.title || ""; color: "white"
                font.family: Fonts.family; font.pixelSize: 44; font.weight: Font.ExtraLight
            }
            Item { width: 1; height: 10 }
            Repeater {
                model: [[qsTr("Taken"), viewer.photo.timestamp], [qsTr("Size"), [viewer.photo.dimensions, viewer.photo.size].filter(Boolean).join(" · ")],
                        [qsTr("Type"), viewer.photo.format], [qsTr("Album"), viewer.photo.album],
                        [qsTr("Camera"), viewer.photo.camera], [qsTr("Exposure"), viewer.photo.exposure]].filter(row => !!row[1])
                delegate: Item {
                    required property var modelData
                    width: details.width; height: 52
                    Text { anchors.verticalCenter: parent.verticalCenter; text: parent.modelData[0]; color: "#dfe5e8"; font.family: Fonts.family; font.pixelSize: 27; font.weight: Font.Light }
                    Text { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 160; horizontalAlignment: Text.AlignRight; elide: Text.ElideMiddle
                        text: parent.modelData[1] || ""; color: "white"; font.family: Fonts.family; font.pixelSize: 27; font.weight: Font.Light }
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#40ffffff" }
                }
            }
            Item { width: 1; height: 18 }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter; spacing: 34
                GlyphButton { kind: "heart"; caption: qsTr("Favourite"); width: 110; glyphColor: viewer.photo.favorite ? "#ff9dbb" : "white"; onClicked: viewer.favoriteRequested() }
                GlyphButton { kind: "album"; caption: qsTr("Add to"); width: 110; onClicked: { viewer.infoOpen = false; viewer.albumPicking = true } }
                GlyphButton { visible: viewer.canTrash; kind: "trash"; caption: qsTr("Trash"); width: 110; onClicked: viewer.trashRequested() }
            }
        }
    }

    AlbumPicker {
        objectName: "galleryViewerAlbumPicker"
        anchors.fill: parent
        shown: viewer.albumPicking
        names: viewer.albumNames
        reducedMotion: viewer.reducedMotion || viewer.captureMode
        onPicked: name => { viewer.albumPicking = false; viewer.albumRequested(name) }
        onDismissed: viewer.albumPicking = false
    }
}
