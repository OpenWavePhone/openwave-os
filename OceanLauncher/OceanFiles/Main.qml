import QtQuick
import OpenWave.Application 1.0
import OpenWave.Controls 1.0
import OpenWave.Fonts 1.0
import OpenWave.Theme 1.0
import QtQuick.Controls
import QtQuick.Window
import QtQuick.Effects

WRApplicationWindow {
    id: root
    width: 768; height: 1366
    flags: Qt.Window | Qt.FramelessWindowHint
    visible: true
    title: "Ocean Files"
    color: "#404b52"
    property var filesBackend: null
    property var mediaBackend: null
    property var fileOpener: null
    property bool choosingHandler: false
    property string openingPath: ""
    property string openingName: ""
    property string openingDetail: ""
    property bool openingChoose: false
    property bool openingResolving: false
    property var promptClient: null
    property string replacementName: ""
    property string namingAction: ""
    property string namingDirectory: ""
    property string namingSource: ""
    property string deletionToken: ""
    property string promptError: ""
    readonly property real contentScale: Math.min(1, width / 686, height / 1220)
    property bool menuOpen: false
    readonly property bool naming: namingAction.length > 0
    property bool sorting: false
    property bool showingLocations: true
    property string locationRoot: ""
    readonly property var locations: {
        const home = filesBackend ? filesBackend.rootPath : ""
        const entries = [
            {key: "home", title: qsTr("Home"), path: home, shown: home.length > 0},
            {key: "documents", title: qsTr("Documents"), path: home + "/Documents"},
            {key: "downloads", title: qsTr("Downloads"), path: home + "/Downloads"},
            {key: "musics", title: qsTr("Musics"), path: home + "/Musics"},
            {key: "pictures", title: qsTr("Pictures"), path: home + "/Pictures"},
            {key: "videos", title: qsTr("Videos"), path: home + "/Videos"},
            {key: "android", title: qsTr("Android User Data"), path: home + "/AndroidData"},
            {key: "trash", title: qsTr("Trash"), path: "trash://", shown: true},
            {key: "network", title: qsTr("Network"), path: "network://", shown: true}]
        return entries.filter(entry => entry.shown === true
            || (filesBackend !== null && locationsRevision >= 0 && filesBackend.directoryExists(entry.path)))
    }
    property int locationsRevision: 0
    function showLocations() {
        if (!filesBackend) return
        if (filesBackend.selectionMode) filesBackend.setSelectionMode(false)
        menuOpen = false
        searchInput.text = ""
        searchInput.focus = false
        locationsRevision++
        showingLocations = true
    }
    function goToLocations() {
        if (navigating || !filesBackend) return
        if (showingLocations) { showLocations(); return }
        const key = locationKey
        const left = locationRoot
        leaveFolder(() => { showLocations(); return true }, () => {
            const index = locations.findIndex(entry => entry.key === key || entry.path === left)
            const place = index < 0 ? null : locationRepeater.itemAt(index)
            return place ? place.nameLabel : null
        }, true)
    }
    function openLocation(entry) {
        if (!filesBackend || navigating) return
        promptError = ""
        if (entry.key === "network") {
            promptError = qsTr("Network locations are coming in a later update.")
            return
        }
        const index = locations.findIndex(place => place.key === entry.key)
        const place = index < 0 ? null : locationRepeater.itemAt(index)
        enterFolder(() => {
            const opened = entry.key === "trash" ? filesBackend.openTrash() : filesBackend.goToDirectory(entry.path)
            if (!opened) {
                if (!filesBackend.error.length) promptError = qsTr("This location could not be opened.")
                return false
            }
            locationRoot = filesBackend.currentPath
            locationKey = entry.key
            titledPath = filesBackend.currentPath
            locationTitle = entry.title
            searchInput.text = ""
            fileList.positionViewAtBeginning()
            showingLocations = false
            return true
        }, place ? place.nameLabel : null)
    }
    property string locationKey: ""
    property string locationTitle: ""
    property string titledPath: ""
    readonly property string folderTitle: {
        if (!filesBackend) return ""
        const path = filesBackend.currentPath
        if (filesBackend.inTrash) return qsTr("Trash")
        if (path === titledPath && path === locationRoot && locationTitle.length) return locationTitle
        if (path === filesBackend.rootPath) return qsTr("Home")
        return path.split("/").pop()
    }
    property bool reduceMotion: false
    property bool navigating: false
    property bool navigationCommitted: false
    property bool navigatingBack: false
    property bool fromLocations: false
    property bool toLocations: false
    property var pendingChange: null
    property var pendingTarget: null
    property real leaveFade: 1
    readonly property int arrivalEnd: 480
    property real arrivalClock: 480
    property int arrivalTop: 0
    property bool travelling: false
    property Item flyingLabel: null
    property string travelText: ""
    property real travel: 1
    property real travelFromX: 0
    property real travelFromY: 0
    property real travelFromSize: 52
    property real travelToX: 0
    property real travelToY: 0
    property real travelToSize: 52
    readonly property real titleReturn: Math.max(0, (travel - 0.7) / 0.3)
    function rowReveal(position) {
        const delay = Math.max(0, Math.min(8, position)) * 35
        const progress = Math.max(0, Math.min(1, (arrivalClock - delay) / 200))
        return 1 - Math.pow(1 - progress, 3)
    }
    property real selectionReveal: filesBackend && filesBackend.selectionMode ? 1 : 0
    Behavior on selectionReveal {
        enabled: !root.reduceMotion
        NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
    }

    font.family: Fonts.family

    readonly property int handlerCount: fileOpener ? fileOpener.handlers.length : 0
    readonly property bool sheetVisible: sorting || choosingHandler
        || (filesBackend !== null && filesBackend.previewVisible && filesBackend.previewAudio)
    function beginOpening(path, name, detail, choose) {
        if (!fileOpener || !path) return
        choosingHandler = false
        openWith.selectedId = ""
        promptError = ""
        fileOpener.clearMessage()
        openingPath = path
        openingName = name
        openingDetail = detail
        openingChoose = choose
        openingResolving = true
        fileOpener.prepare(path)
    }
    function endOpening() {
        choosingHandler = false
        openingResolving = false
        openingPath = ""
        openingName = ""
        openingDetail = ""
        openingChoose = false
    }
    function resolveOpening() {
        if (!openingResolving || !fileOpener || !fileOpener.ready || !openingPath) return
        openingResolving = false
        const id = fileOpener.effectiveId
        if (!openingChoose && id.length) {
            fileOpener.open(openingPath, id)
            if (!fileOpener.busy && fileOpener.message.length === 0) endOpening()
            return
        }
        if (handlerCount > 0) {
            choosingHandler = true
            return
        }
        if (fileOpener.message.length === 0)
            promptError = qsTr("No compatible app is installed for this file type.")
        endOpening()
    }
    function openSelectedWith() {
        if (!filesBackend || filesBackend.selectedCount !== 1 || filesBackend.selectedFolder) return
        const name = filesBackend.selectedName
        const path = filesBackend.currentPath + "/" + name
        filesBackend.setSelectionMode(false)
        beginOpening(path, name, "", true)
    }
    Connections {
        target: root.filesBackend
        function onPreviewChanged() {
            if (!root.filesBackend.previewVisible || root.filesBackend.previewAudio) return
            const path = root.filesBackend.previewPath
            const name = root.filesBackend.previewName
            const detail = root.filesBackend.previewDetail
            root.filesBackend.closePreview()
            root.beginOpening(path, name, detail, false)
        }
    }
    Connections {
        target: root.fileOpener
        function onChanged() { root.resolveOpening() }
        function onOpened() { root.endOpening() }
    }
    function back() {
        if (choosingHandler) { endOpening(); return }
        if (navigating) return
        if (naming) {
            namingAction = ""
            if (filesBackend) filesBackend.cancelDeletion()
            deletionToken = ""
            if (promptClient) promptClient.cancel()
            return
        }
        if (sorting) { sorting = false; return }
        if (menuOpen) { menuOpen = false; return }
        if (filesBackend && (filesBackend.previewVisible || filesBackend.selectionMode)) {
            filesBackend.up()
            searchInput.text = filesBackend.searchQuery
            return
        }
        if (!showingLocations && filesBackend
                && (filesBackend.currentPath === locationRoot || filesBackend.currentPath === filesBackend.rootPath)) {
            goToLocations()
            return
        }
        if (!showingLocations && filesBackend && filesBackend.currentPath !== filesBackend.rootPath) {
            navigateTo("", true)
            return
        }
        root.showMinimized()
    }
    onReduceMotionChanged: {
        if (reduceMotion && navigating) {
            if (!navigationCommitted && pendingChange) pendingChange()
            resetNavigation()
        }
    }
    SequentialAnimation {
        id: folderChange
        NumberAnimation { target: root; property: "leaveFade"; from: 1; to: 0; duration: 130; easing.type: Easing.InCubic }
        ScriptAction { script: root.commitNavigation() }
        NumberAnimation { target: root; property: "arrivalClock"; from: 0; to: root.arrivalEnd; duration: root.arrivalEnd }
        onFinished: root.resetNavigation()
    }
    NumberAnimation { id: travelAnimation; target: root; property: "travel"; from: 0; to: 1; duration: 320; easing.type: Easing.InOutCubic }
    function resetNavigation() {
        folderChange.stop()
        travelAnimation.stop()
        navigating = false
        navigationCommitted = false
        navigatingBack = false
        fromLocations = false
        toLocations = false
        pendingChange = null
        pendingTarget = null
        leaveFade = 1
        arrivalClock = arrivalEnd
        travelling = false
        travel = 1
        flyingLabel = null
    }
    function commitNavigation() {
        if (navigationCommitted || !pendingChange) return
        navigationCommitted = true
        if (!pendingChange()) {
            Qt.callLater(resetNavigation)
            return
        }
        leaveFade = 1
        if (pendingTarget) {
            arrivalClock = arrivalEnd
            const target = pendingTarget()
            if (target) {
                const spot = target.mapToItem(screen, 0, target.height / 2)
                travelToX = spot.x
                travelToY = spot.y
                travelToSize = target.font.pixelSize
                flyingLabel = target
                travelAnimation.start()
            } else travelling = false
        } else arrivalTop = 0
        arrivalClock = 0
    }
    function headerSpot() { return searchInput.mapToItem(screen, searchInput.leftPadding, searchInput.height / 2) }
    function enterFolder(change, label) {
        if (navigating || !filesBackend) return
        menuOpen = false
        searchInput.focus = false
        if (reduceMotion) { change(); return }
        navigating = true
        navigationCommitted = false
        navigatingBack = false
        fromLocations = showingLocations
        toLocations = false
        pendingChange = change
        pendingTarget = null
        if (label) {
            const spot = label.mapToItem(screen, 0, label.height / 2)
            const header = headerSpot()
            travelText = label.text
            travelFromX = spot.x
            travelFromY = spot.y
            travelFromSize = label.font.pixelSize
            travelToX = header.x
            travelToY = header.y
            travelToSize = 52
            travel = 0
            travelling = true
            flyingLabel = label
            travelAnimation.start()
        }
        folderChange.start()
    }
    function leaveFolder(change, target, locationsNext) {
        if (navigating || !filesBackend) return
        menuOpen = false
        searchInput.focus = false
        if (reduceMotion) { change(); return }
        navigating = true
        navigationCommitted = false
        navigatingBack = true
        fromLocations = false
        toLocations = locationsNext
        pendingChange = change
        pendingTarget = target
        const header = headerSpot()
        travelText = folderTitle
        travelFromX = header.x
        travelFromY = header.y
        travelFromSize = 52
        travelToX = header.x
        travelToY = header.y
        travelToSize = 52
        travel = 0
        travelling = true
        folderChange.start()
    }
    function showFolderTop() {
        searchInput.text = filesBackend.searchQuery
        fileList.positionViewAtBeginning()
    }
    function goUp() {
        const left = filesBackend ? filesBackend.currentPath : ""
        leaveFolder(() => {
            if (!filesBackend.up()) return false
            showFolderTop()
            return true
        }, () => {
            for (let row = 0; row < fileList.count; ++row) {
                if (filesBackend.entryPath(row) !== left) continue
                fileList.positionViewAtIndex(row, ListView.Contain)
                fileList.forceLayout()
                arrivalTop = Math.max(0, fileList.indexAt(1, fileList.contentY + 1))
                const item = fileList.itemAtIndex(row)
                return item ? item.nameLabel : null
            }
            arrivalTop = 0
            return null
        }, false)
    }
    function navigateTo(path, up) {
        if (navigating || !filesBackend) return
        if (up) { goUp(); return }
        let label = null
        for (let row = 0; row < fileList.count && !label; ++row) {
            const item = filesBackend.entryPath(row) === path ? fileList.itemAtIndex(row) : null
            if (item) label = item.nameLabel
        }
        enterFolder(() => {
            if (!filesBackend.goToDirectory(path)) return false
            showFolderTop()
            return true
        }, label)
    }
    function activateRow(index, folder) {
        if (navigating || !filesBackend) return
        menuOpen = false
        if (filesBackend.inTrash) {
            if (!filesBackend.selectionMode) filesBackend.setSelectionMode(true)
            filesBackend.activate(index)
            return
        }
        if (folder && !filesBackend.selectionMode) {
            const path = filesBackend.entryPath(index)
            if (path) navigateTo(path, false)
            else filesBackend.activate(index)
        } else filesBackend.activate(index)
    }
    function holdSelectRow(index, selected) {
        if (navigating || naming || !filesBackend) return
        menuOpen = false
        searchInput.focus = false
        if (filesBackend.transferMode.length) filesBackend.cancelTransfer()
        filesBackend.setSelectionMode(true)
        if (!selected) filesBackend.activate(index)
    }
    function cancelOperations() {
        if (!filesBackend || naming || navigating) return
        filesBackend.setSelectionMode(false)
        filesBackend.cancelTransfer()
    }
    function operationAvailable(action) {
        if (!filesBackend) return false
        const selecting = filesBackend.selectionMode
        const transfer = filesBackend.transferMode
        const trash = filesBackend.inTrash
        if (showingLocations) return action === "cancel" && transfer.length > 0
        if (action === "cancel") return selecting || transfer.length > 0
        if (action === "restore") return trash && selecting && filesBackend.selectedCount > 0
        if (action === "empty_trash") return trash && !selecting && fileList.count > 0
        if (action === "delete") return selecting && filesBackend.selectedCount > 0
        if (trash) return false
        if (action === "create_file") return !selecting && !transfer.length
        if (action === "create_folder") return !selecting
        if (action === "rename") return selecting && filesBackend.selectedCount === 1
        if (action === "open_with") return selecting && filesBackend.selectedCount === 1 && !filesBackend.selectedFolder
        if (action === "move" || action === "copy")
            return transfer.length ? transfer === action : selecting && filesBackend.selectedCount > 0
        return selecting && filesBackend.selectedCount > 0
    }
    function performOperation(action) {
        if (!operationAvailable(action) || naming || navigating) return
        if (action === "cancel") cancelOperations()
        else if (action === "open_with") openSelectedWith()
        else if (action === "restore") {
            promptError = ""
            if (!filesBackend.restoreSelection()) promptError = filesBackend.error
        }
        else if (action === "empty_trash") beginEmptyTrash()
        else if (action === "delete") beginDeletion()
        else if (action === "move" || action === "copy") {
            if (filesBackend.transferMode.length) completeTransfer()
            else beginTransfer(action)
        } else beginNaming(action)
    }
    function clockTime(milliseconds) {
        const seconds = Math.max(0, Math.floor(milliseconds / 1000))
        return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0")
    }
    function beginNaming(action) {
        if (!filesBackend || naming || (promptClient && promptClient.busy)) return
        promptError = ""
        if (!promptClient) { promptError = qsTr("The prompt service is unavailable."); return }
        menuOpen = false
        searchInput.focus = false
        namingDirectory = filesBackend.currentPath
        namingSource = ""
        if (action === "rename") {
            if (filesBackend.selectedCount !== 1) return
            namingSource = filesBackend.selectedName
            if (!namingSource) return
            action = filesBackend.selectedFolder ? "rename_folder" : "rename_file"
        }
        requestName(action, namingSource, "")
    }
    function requestName(action, initialText, message) {
        const folder = action === "create_folder" || action === "rename_folder"
        const rename = action === "rename_folder" || action === "rename_file"
        namingAction = action
        promptClient.textInput(rename ? (folder ? qsTr("Rename folder") : qsTr("Rename file"))
                                     : (folder ? qsTr("New folder") : qsTr("New file")), message,
            {initialText: initialText,
             placeholder: rename ? (folder ? qsTr("type new folder name") : qsTr("type new file name"))
                                 : (folder ? qsTr("type folder name") : qsTr("type file name")),
             acceptLabel: rename ? qsTr("Rename") : qsTr("Create"), cancelLabel: qsTr("Cancel"),
             minLength: 1, maxLength: 255, validationPattern: "[^/\\\\\\x00-\\x1f\\x7f]+"})
    }
    function beginDeletion() {
        if (!filesBackend || naming || navigating || filesBackend.selectedCount < 1
                || (promptClient && promptClient.busy)) return
        promptError = ""
        if (!promptClient) { promptError = qsTr("The prompt service is unavailable."); return }
        deletionToken = filesBackend.prepareDeletion()
        if (!deletionToken) return
        menuOpen = false
        searchInput.focus = false
        if (!filesBackend.inTrash && filesBackend.trashAvailable) {
            const token = deletionToken
            deletionToken = ""
            if (!filesBackend.trashSelection(token, filesBackend.currentPath))
                promptError = filesBackend.error || qsTr("The items could not be moved to the Trash.")
            return
        }
        namingDirectory = filesBackend.currentPath
        namingAction = "delete"
        const single = filesBackend.selectedCount === 1
        promptClient.confirmation(filesBackend.inTrash ? qsTr("Delete permanently?")
                                : single ? (filesBackend.selectedFolder ? qsTr("Delete folder?") : qsTr("Delete file?"))
                                        : qsTr("Delete selected items?"),
            single ? (filesBackend.selectedFolder
                        ? qsTr("Permanently delete “%1” and all its contents?").arg(filesBackend.selectedName)
                        : qsTr("Permanently delete “%1”?").arg(filesBackend.selectedName))
                   : qsTr("Permanently delete %1 selected items and any folder contents?").arg(filesBackend.selectedCount),
            {acceptLabel: qsTr("Delete"), cancelLabel: qsTr("Cancel")})
    }
    function beginEmptyTrash() {
        if (!filesBackend || naming || navigating || (promptClient && promptClient.busy)) return
        promptError = ""
        if (!promptClient) { promptError = qsTr("The prompt service is unavailable."); return }
        namingAction = "empty_trash"
        menuOpen = false
        promptClient.confirmation(qsTr("Empty Trash?"),
            qsTr("Permanently delete all %1 items in the Trash? This cannot be undone.").arg(fileList.count),
            {acceptLabel: qsTr("Empty Trash"), cancelLabel: qsTr("Cancel")})
    }
    function beginTransfer(mode) {
        if (!filesBackend || naming || navigating || filesBackend.selectedCount < 1) return
        menuOpen = false
        promptError = ""
        filesBackend.prepareTransfer(mode)
    }
    function completeTransfer() {
        if (!filesBackend || naming || navigating) return
        menuOpen = false
        promptError = ""
        filesBackend.transferSelection(filesBackend.currentPath)
    }
    function finishNaming(result, text) {
        const action = namingAction
        namingAction = ""
        if (action === "empty_trash") {
            if (result === "accepted" && filesBackend && !filesBackend.emptyTrash())
                promptError = filesBackend.error
            return
        }
        if (action === "delete") {
            const token = deletionToken
            deletionToken = ""
            if (result === "accepted" && filesBackend) {
                if (!filesBackend.deleteSelection(token, namingDirectory))
                    promptError = filesBackend.error || qsTr("The selected items could not be deleted.")
            } else {
                if (filesBackend) filesBackend.cancelDeletion()
                if (result === "timed_out" || result === "renderer_lost" || result === "service_lost")
                    promptError = qsTr("The prompt was interrupted. No files were changed.")
            }
            return
        }
        if (!action || result !== "accepted" || !filesBackend) {
            if (action && (result === "timed_out" || result === "renderer_lost" || result === "service_lost"))
                promptError = qsTr("The prompt was interrupted. No files were changed.")
            return
        }
        if (filesBackend.currentPath !== namingDirectory) {
            promptError = qsTr("The folder changed. Please try again.")
            return
        }
        const name = text.trim()
        if (action === "create_file" && filesBackend.fileExists(name)) {
            replacementName = name
            namingAction = "replace_file"
            promptClient.confirmation(qsTr("Replace file?"),
                qsTr("“%1” already exists. Replace it with an empty file?").arg(name),
                {acceptLabel: qsTr("Replace"), cancelLabel: qsTr("Cancel")})
            return
        }
        const ok = action === "replace_file" ? filesBackend.replaceFile(replacementName, namingDirectory)
            : action === "create_file" ? filesBackend.createFile(name)
            : action === "create_folder" ? filesBackend.createFolder(name)
            : filesBackend.renameItem(namingSource, name, namingDirectory)
        if (ok) promptError = ""
        else {
            promptError = filesBackend.error || qsTr("The operation could not be completed.")
            if (action !== "replace_file") requestName(action, text, promptError)
        }
    }
    Connections {
        target: root.promptClient
        function onErrorOccurred(message) {
            console.warn("Files prompt failed:", message)
            root.promptError = qsTr("The prompt could not be completed. No files were changed.")
        }
        function onFinished(requestId, result, text) {
            root.finishNaming(result, text)
        }
    }
    Shortcut { sequences: ["Escape", "Back"]; onActivated: root.back() }
    Connections {
        target: root.filesBackend
        function onPreviewChanged() {
            if (!root.mediaBackend) return
            if (root.filesBackend.previewAudio)
                root.mediaBackend.open(root.filesBackend.previewPath)
            else
                root.mediaBackend.stop()
        }
    }
    Timer {
        interval: 100; repeat: true
        running: root.filesBackend && root.filesBackend.previewAudio
        onTriggered: if (root.mediaBackend) root.mediaBackend.refreshPosition()
    }

    component TouchGlow: Rectangle {
        property bool down: false
        property real strength: 0.12
        radius: 14
        color: "white"
        opacity: down ? strength : 0
        Behavior on opacity { enabled: !root.reduceMotion; NumberAnimation { duration: 140 } }
    }

    Item {
        id: screen
        objectName: "filesScreen"
        width: root.contentScale > 0 ? root.width / root.contentScale : 768
        height: root.contentScale > 0 ? root.height / root.contentScale : 1366
        scale: root.contentScale
        transformOrigin: Item.TopLeft
        clip: true
        Rectangle { anchors.fill: parent; color: "black" }
        Image {
            id: wallpaper
            anchors.fill: parent
            source: Wallpaper.source
            fillMode: Image.PreserveAspectCrop
            smooth: true; mipmap: true
        }
        FrostedBackground { anchors.fill: parent; source: wallpaper; visible: wallpaper.status === Image.Ready }

        Item {
            objectName: "filesSearchBar"
            visible: !root.showingLocations
            opacity: root.toLocations && !root.navigationCommitted ? root.leaveFade
                : root.fromLocations && root.navigationCommitted ? root.rowReveal(0) : 1
            x: 40; y: 98; width: screen.width - 80; height: 60
            WRTextField {
                id: searchInput
                objectName: "filesSearch"
                x: 15; width: parent.width - 148; height: 58
                placeholderText: activeFocus ? qsTr("Search") : root.folderTitle
                Accessible.name: qsTr("Search")
                color: "white"
                placeholderTextColor: Qt.rgba(1, 1, 1, !root.travelling ? 1
                    : root.navigatingBack ? (root.navigationCommitted ? root.titleReturn : 0)
                    : root.navigationCommitted ? 0 : root.leaveFade)
                fontPixelSize: 52; fontWeight: Font.Light
                leftPadding: 7; rightPadding: 7
                topPadding: 0; bottomPadding: 0
                background: Item {}
                onTextChanged: if (root.filesBackend) root.filesBackend.setSearchQuery(text)
                onAccepted: focus = false
            }
            Item {
                x: parent.width - 120; y: 5; width: 55; height: 50
                Image {
                    anchors.centerIn: parent; width: 31; height: 20
                    source: "assets/chevron.svg"
                    rotation: root.menuOpen ? 180 : 0
                    Behavior on rotation { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                }
                TouchGlow { anchors.fill: parent; radius: height / 2; down: menuTap.pressed }
                TapHandler { id: menuTap; onTapped: { root.menuOpen = !root.menuOpen; searchInput.focus = false } }
            }
            Item {
                x: parent.width - 57; width: 57; height: 56
                Image { anchors.centerIn: parent; width: 43; height: 43; source: "assets/search.svg" }
                TouchGlow { anchors.fill: parent; radius: height / 2; down: searchTap.pressed }
                TapHandler { id: searchTap; onTapped: searchInput.forceActiveFocus() }
            }
            Rectangle { y: 58; width: parent.width; height: 2; color: "#bcd0d4"; opacity: 0.85 }
        }

        Item {
            id: navigationContent
            objectName: "filesNavigationContent"
            visible: !root.showingLocations
            opacity: root.leaveFade
            anchors.fill: parent

            ListView {
                id: fileList
                objectName: "filesList"
                x: 80; y: 211; width: screen.width - 160; height: screen.height - 429
                clip: true
                model: root.filesBackend
                spacing: 15 * (Screen.pixelDensity > 0 ? Screen.pixelDensity : 3.78)
                boundsBehavior: Flickable.StopAtBounds
                add: Transition {
                    enabled: !root.reduceMotion
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 240; easing.type: Easing.OutCubic }
                    NumberAnimation { property: "scale"; from: 0.9; to: 1; duration: 240; easing.type: Easing.OutCubic }
                }
                remove: Transition {
                    enabled: !root.reduceMotion
                    NumberAnimation { property: "opacity"; to: 0; duration: 170 }
                    NumberAnimation { property: "x"; to: 72; duration: 170; easing.type: Easing.InCubic }
                }
                removeDisplaced: Transition {
                    enabled: !root.reduceMotion
                    SequentialAnimation {
                        PauseAnimation { duration: 130 }
                        NumberAnimation { property: "y"; duration: 240; easing.type: Easing.OutCubic }
                    }
                    NumberAnimation { properties: "opacity,scale"; to: 1; duration: 240 }
                }
                displaced: Transition {
                    enabled: !root.reduceMotion
                    NumberAnimation { property: "y"; duration: 240; easing.type: Easing.OutCubic }
                    NumberAnimation { properties: "opacity,scale"; to: 1; duration: 240 }
                }
                delegate: Item {
                    id: row
                    objectName: "filesRow_" + index
                    required property int index
                    required property string name
                    required property bool folder
                    required property string detail
                    required property bool selected
                    required property bool audio
                    property alias nameLabel: nameText
                    readonly property real reveal: root.rowReveal(index - root.arrivalTop)
                    width: fileList.width; height: 92
                    TouchGlow { width: parent.width; height: 88; down: rowTap.pressed }
                    Rectangle {
                        objectName: "filesSelectionCircle"
                        x: 0; y: 26; width: 40; height: 40; radius: 20
                        border.color: "#f2ffffff"; border.width: 1
                        color: row.selected ? Qt.rgba(Theme.selectionColor.r, Theme.selectionColor.g, Theme.selectionColor.b, 0.36) : "transparent"
                        opacity: root.selectionReveal
                    }
                    Item {
                        objectName: "filesRowContents"
                        x: 38 * root.selectionReveal
                        width: parent.width - x; height: parent.height
                        opacity: row.reveal
                        transform: Translate { y: (1 - row.reveal) * 14 }
                        Image {
                            x: 19; y: 22; width: 58; height: 52
                            source: row.folder ? "assets/folder-outline.svg"
                                : row.audio ? "assets/music-outline.svg" : "assets/file-outline.svg"
                            sourceSize.width: 116; sourceSize.height: 104
                        }
                        Text {
                            id: nameText
                            x: 91; y: 11; width: parent.width - x - 16; height: 42
                            opacity: root.flyingLabel === nameText ? 0 : 1
                            text: row.name; color: "white"
                            font.family: Fonts.family; font.pixelSize: 33
                            elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter
                        }
                        Text {
                            x: 91; y: 54; width: parent.width - x - 16; height: 27
                            text: row.detail; color: "#dde1e3"
                            font.family: Fonts.family; font.pixelSize: 21; font.weight: Font.Light
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle { y: 90; width: parent.width * row.reveal; height: 2; color: "#bcc7ca"; opacity: 0.75 }
                    TapHandler {
                        id: rowTap
                        property bool held: false
                        longPressThreshold: 0.5
                        onPressedChanged: if (pressed) held = false
                        onLongPressed: {
                            held = true
                            root.holdSelectRow(row.index, row.selected)
                        }
                        onTapped: if (!held) root.activateRow(row.index, row.folder)
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: fileList.count === 0 && root.filesBackend && !root.filesBackend.error
                    opacity: root.rowReveal(1)
                    text: searchInput.text.length ? qsTr("No matching files")
                        : root.filesBackend && root.filesBackend.inTrash ? qsTr("The Trash is empty") : qsTr("This folder is empty")
                    color: "#dde1e3"; font.family: Fonts.family; font.pixelSize: 30; font.weight: Font.Light
                }
            }
    
            Item {
                x: 40; y: screen.height - 110; width: screen.width - 80; height: 90
                Rectangle { width: parent.width; height: 2; color: "#b9c8cb"; opacity: 0.78 }
                Text {
                    x: 11; y: 18; width: parent.width - 28; height: 55
                    text: root.filesBackend && root.filesBackend.selectionMode
                        ? qsTr("%1 selected · %2").arg(root.filesBackend.selectedCount).arg(root.filesBackend.breadcrumb)
                        : root.filesBackend && root.filesBackend.transferMode.length
                            ? (root.filesBackend.transferMode === "move" ? qsTr("Move %1 items · %2")
                                                                        : qsTr("Copy %1 items · %2"))
                                .arg(root.filesBackend.transferCount)
                                .arg(root.filesBackend.currentPath === root.filesBackend.rootPath ? qsTr("Data")
                                    : root.filesBackend.currentPath.split("/").pop())
                        : root.filesBackend ? root.filesBackend.breadcrumb : "Data"
                    color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                    elide: root.filesBackend && root.filesBackend.transferMode.length ? Text.ElideRight : Text.ElideLeft
                }
                TouchGlow { anchors.fill: parent; anchors.topMargin: 6; down: footerTap.pressed }
                TapHandler { id: footerTap; onTapped: if (!root.navigating) root.goToLocations() }
            }
        }
        Item {
            id: locationsView
            objectName: "filesLocations"
            anchors.fill: parent
            visible: root.showingLocations
            opacity: root.leaveFade
            Text {
                objectName: "filesLocationsHeading"
                opacity: root.travelling && root.navigatingBack ? root.titleReturn : root.rowReveal(0)
                x: 52; y: 112; width: screen.width - 148; height: 66
                text: qsTr("Locations")
                color: "white"; font.family: Fonts.family; font.pixelSize: 46
                verticalAlignment: Text.AlignVCenter
            }
            Column {
                id: locationList
                objectName: "filesLocationList"
                readonly property real rowHeight: Math.max(88, Math.min(104,
                    Math.floor((screen.height - 315) / Math.max(1, root.locations.length))))
                x: 40; y: 205; width: screen.width - 80
                Repeater {
                    id: locationRepeater
                    model: root.locations
                    delegate: Item {
                        id: place
                        required property int index
                        required property var modelData
                        property alias nameLabel: placeName
                        readonly property real reveal: root.rowReveal(index)
                        objectName: "filesLocation_" + modelData.key
                        width: parent.width; height: locationList.rowHeight
                        TouchGlow { width: parent.width; height: parent.height - 4; down: placeTap.pressed }
                        Item {
                            anchors.fill: parent
                            opacity: place.reveal
                            transform: Translate { y: (1 - place.reveal) * 14 }
                            Image {
                                x: 10; y: 16; width: 72; height: 72
                                source: "assets/locations/" + place.modelData.key + ".svg"
                                sourceSize.width: 144; sourceSize.height: 144
                                fillMode: Image.PreserveAspectFit
                            }
                            Image {
                                x: 98; y: 34; width: 36; height: 36
                                source: "assets/locations/chevron.svg"
                                sourceSize.width: 72; sourceSize.height: 72
                            }
                            Text {
                                id: placeName
                                x: 155; y: 14; width: parent.width - x - 10; height: 44
                                opacity: root.flyingLabel === placeName ? 0 : 1
                                text: place.modelData.title; color: "white"
                                font.family: Fonts.family; font.pixelSize: 36
                                elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter
                            }
                            Text {
                                x: 155; y: 56; width: parent.width - x - 10; height: 34
                                text: place.modelData.path; color: "#e6eaeb"
                                font.family: Fonts.family; font.pixelSize: 27; font.weight: Font.Light
                                elide: Text.ElideMiddle
                            }
                        }
                        TapHandler { id: placeTap; onTapped: root.openLocation(place.modelData) }
                    }
                }
            }
            Item {
                x: 40; y: screen.height - 110; width: screen.width - 80; height: 90
                Rectangle { width: parent.width; height: 2; color: "#b9c8cb"; opacity: 0.78 }
                Text {
                    x: 11; y: 18; width: parent.width - 28; height: 55
                    objectName: "filesLocationsFooter"
                    text: root.filesBackend && root.filesBackend.transferMode.length
                        ? (root.filesBackend.transferMode === "move" ? qsTr("Move %1 items · choose a location")
                                                                    : qsTr("Copy %1 items · choose a location"))
                            .arg(root.filesBackend.transferCount)
                        : qsTr("Locations")
                    color: "white"; font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                    elide: Text.ElideRight
                }
            }
        }
        Text {
            id: movingTitle
            objectName: "filesMovingTitle"
            readonly property real size: root.travelFromSize + (root.travelToSize - root.travelFromSize) * root.travel
            visible: root.travelling
            x: root.travelFromX + (root.travelToX - root.travelFromX) * root.travel
            y: root.travelFromY + (root.travelToY - root.travelFromY) * root.travel - height / 2
            width: screen.width - 228; height: 70
            transformOrigin: Item.Left
            scale: size / 52
            text: root.travelText; color: "white"
            font.family: Fonts.family; font.pixelSize: 52; font.weight: Font.Light
            elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter
        }
        Rectangle {
            id: operationsBar
            objectName: "filesOperationsBar"
            readonly property var wanted: ["open_with", "restore", "delete", "move", "copy", "rename",
                "create_folder", "create_file", "empty_trash", "cancel"].filter(action => root.operationAvailable(action))
            property var listed: []
            property real reveal: wanted.length ? 1 : 0
            Behavior on reveal { enabled: !root.reduceMotion; NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
            onWantedChanged: if (wanted.length) listed = wanted
            Component.onCompleted: listed = wanted
            visible: reveal > 0.001
            opacity: reveal
            x: 56; y: screen.height - 202 + (1 - reveal) * 56; width: screen.width - 112; height: 80; radius: 40
            color: "#99adb0b2"
            Flickable {
                anchors.fill: parent; anchors.leftMargin: 16; anchors.rightMargin: 16
                contentWidth: Math.max(width, operationsRow.width); contentHeight: height
                flickableDirection: Flickable.HorizontalFlick
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                Row {
                    id: operationsRow
                    x: Math.max(0, (parent.width - width) / 2)
                    readonly property real naturalWidth: {
                        let total = 0
                        for (const child of children) total += child.preferredWidth || 0
                        return total
                    }
                    readonly property real fit: Math.max(22 / 30, Math.min(1,
                        (operationsBar.width - 32) / Math.max(1, naturalWidth)))
                    Repeater {
                        model: ["open_with", "restore", "delete", "move", "copy", "rename", "create_folder", "create_file", "empty_trash", "cancel"]
                        delegate: Item {
                            id: operation
                            required property string modelData
                            objectName: "filesOperation_" + modelData
                            readonly property bool listed: operationsBar.listed.indexOf(modelData) >= 0
                            visible: listed
                            opacity: listed ? 1 : 0
                            Behavior on opacity { enabled: !root.reduceMotion; NumberAnimation { duration: 180 } }
                            readonly property string label: {
                                switch (modelData) {
                                case "delete": return qsTr("Delete")
                                case "restore": return qsTr("Restore")
                                case "empty_trash": return qsTr("Empty Trash")
                                case "move": return root.filesBackend && root.filesBackend.transferMode === "move" ? qsTr("Move here") : qsTr("Move")
                                case "copy": return root.filesBackend && root.filesBackend.transferMode === "copy" ? qsTr("Copy here") : qsTr("Copy")
                                case "rename": return qsTr("Rename")
                                case "open_with": return qsTr("Open with…")
                                case "create_folder": return qsTr("New Folder")
                                case "create_file": return qsTr("New File")
                                default: return qsTr("Cancel")
                                }
                            }
                            readonly property bool available: root.operationAvailable(modelData)
                            readonly property real preferredWidth: listed ? labelMetrics.advanceWidth + 16 : 0
                            width: preferredWidth * operationsRow.fit; height: operationsBar.height
                            TextMetrics {
                                id: labelMetrics
                                text: operation.label
                                font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: 30
                            }
                            Text {
                                anchors.centerIn: parent
                                text: operation.label; color: "black"
                                font.family: Fonts.family; font.weight: Font.ExtraLight
                                font.pixelSize: 30 * operationsRow.fit
                            }
                            TouchGlow {
                                anchors.fill: parent; anchors.topMargin: 10; anchors.bottomMargin: 10
                                radius: height / 2; color: "black"; down: operationArea.pressed
                            }
                            MouseArea {
                                id: operationArea
                                anchors.fill: parent
                                enabled: operation.available && !root.naming && !root.navigating
                                onClicked: root.performOperation(operation.modelData)
                            }
                        }
                    }
                }
            }
        }
        MouseArea {
            anchors.fill: parent
            visible: root.navigating
            preventStealing: true
        }

        MouseArea {
            x: 0; y: 157; width: screen.width; height: screen.height - y
            visible: root.menuOpen || menu.reveal > 0.001
            enabled: visible
            preventStealing: true
            onClicked: root.menuOpen = false
        }

        Rectangle {
            id: menu
            objectName: "filesMenu"
            readonly property string hiddenFoldersAction: root.filesBackend && root.filesBackend.showHidden
                ? qsTr("Hide hidden folders") : qsTr("Show hidden folders")
            property real reveal: root.menuOpen ? 1 : 0
            Behavior on reveal { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }
            visible: root.menuOpen || reveal > 0.001
            enabled: root.menuOpen && reveal > 0.95
            x: screen.width - 119 - width; y: 157
            width: Math.max(250, Math.ceil(Math.max(showHiddenMetrics.advanceWidth,
                                                   hideHiddenMetrics.advanceWidth)) + 40)
            height: menuActions.count * 82 + 3
            radius: 42; topRightRadius: 0
            color: "#787e80"; border.color: "#859da3a7"
            opacity: Math.min(1, reveal * 2)
            transform: Scale {
                origin.x: menu.width; origin.y: 0
                xScale: Math.max(0.02, menu.reveal)
                yScale: Math.max(0.02, menu.reveal)
            }
            TextMetrics {
                id: showHiddenMetrics
                text: qsTr("Show hidden folders")
                font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: 43
            }
            TextMetrics {
                id: hideHiddenMetrics
                text: qsTr("Hide hidden folders")
                font: showHiddenMetrics.font
            }
            Column {
                anchors.fill: parent
                Repeater {
                    id: menuActions
                    model: {
                        return [{key: "sort", label: qsTr("Sort"), enabled: true},
                                {key: "hidden", label: menu.hiddenFoldersAction, enabled: true}]
                    }
                    delegate: Item {
                        required property int index
                        required property var modelData
                        objectName: "filesMenuAction_" + modelData.key
                        width: menu.width; height: 82
                        Text {
                            objectName: "filesMenuLabel"
                            anchors.centerIn: parent; text: modelData.label
                            color: "white"
                            opacity: modelData.enabled ? 1 : 0.45
                            font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: 43
                        }
                        TouchGlow { anchors.fill: parent; anchors.margins: 6; radius: 30; down: menuArea.pressed }
                        MouseArea {
                            id: menuArea
                            anchors.fill: parent
                            preventStealing: true
                            onClicked: {
                                if (!modelData.enabled) return
                                root.menuOpen = false
                                const action = modelData.key
                                if (action === "sort") root.sorting = true
                                else if (action === "hidden" && root.filesBackend)
                                    root.filesBackend.setShowHidden(!root.filesBackend.showHidden)
                            }
                        }
                    }
                }
            }
        }

        MouseArea { anchors.fill: parent; visible: root.naming; preventStealing: true }
        Rectangle {
            visible: sheet.reveal > 0.001
            opacity: sheet.reveal
            anchors.fill: parent; color: "#990d161b"
            MouseArea {
                anchors.fill: parent
                enabled: root.sheetVisible
                preventStealing: true
                onClicked: {
                    root.sorting = false
                    if (root.choosingHandler) root.endOpening()
                    if (root.filesBackend) root.filesBackend.closePreview()
                }
            }
        }
        Rectangle {
            id: sheet
            objectName: "filesPrompt"
            readonly property var live: root.sorting ? {kind: "sort", heading: "Sort by", note: "", handlers: []}
                : root.choosingHandler ? {kind: "handler", heading: root.openingName,
                    note: root.openingDetail.length ? root.openingDetail : qsTr("Choose an app to open this file"),
                    handlers: root.fileOpener ? root.fileOpener.handlers : []}
                : root.filesBackend && root.filesBackend.previewVisible && root.filesBackend.previewAudio
                    ? {kind: "audio", heading: root.filesBackend.previewName, note: root.filesBackend.previewDetail, handlers: []}
                    : null
            property var shown: ({kind: "", heading: "", note: "", handlers: []})
            onLiveChanged: if (live) shown = live
            readonly property bool audio: shown.kind === "audio"
            readonly property bool sort: shown.kind === "sort"
            readonly property bool choosing: shown.kind === "handler"
            readonly property real handlerExtra: choosing ? Math.max(0, openWith.listHeight - 64) : 0
            property real reveal: root.sheetVisible ? 1 : 0
            Behavior on reveal {
                enabled: !root.reduceMotion
                NumberAnimation { duration: root.sheetVisible ? 220 : 160; easing.type: Easing.OutCubic }
            }
            visible: reveal > 0.001
            enabled: root.sheetVisible
            opacity: reveal
            transform: Scale {
                origin.x: sheet.width / 2; origin.y: sheet.height / 2
                yScale: Math.max(0.02, sheet.reveal)
            }
            x: Math.round((screen.width - width) / 2)
            y: Math.round(screen.height * (audio ? 397 : 458) / 1366)
            width: audio ? 648 : 612
            height: audio ? 510 : sort ? 385 : 305 + handlerExtra
            radius: 34; color: "#e93c4950"; border.color: "#8acbd5d8"
            MouseArea {
                anchors.fill: parent
                preventStealing: true
            }
            Text {
                x: 32; y: 23; width: parent.width - 64
                height: sheet.audio ? 78 : 55
                text: sheet.shown.heading
                color: "white"; font.family: Fonts.family
                font.pixelSize: sheet.audio ? 29 : 34
                elide: Text.ElideRight
                wrapMode: Text.Wrap
                maximumLineCount: 2
            }
            Text {
                visible: !sheet.sort
                x: 32; y: sheet.audio ? 103 : 100
                width: 548; height: 55
                text: sheet.shown.note
                color: "#dde1e3"; font.family: Fonts.family; font.pixelSize: 28; font.weight: Font.Light
            }
            Column {
                visible: sheet.sort
                x: 32; y: 94; width: 548
                Repeater {
                    model: ["Name", "Newest", "Size"]
                    delegate: Item {
                        required property int index
                        required property string modelData
                        width: 548; height: 77
                        Text {
                            anchors.verticalCenter: parent.verticalCenter; text: modelData
                            color: root.filesBackend && root.filesBackend.sortMode === index ? Theme.accentColor : "white"
                            font.family: Fonts.family; font.pixelSize: 32; font.weight: Font.Light
                        }
                        TouchGlow { anchors.fill: parent; down: sortArea.pressed }
                        MouseArea {
                            id: sortArea
                            anchors.fill: parent
                            preventStealing: true
                            onClicked: {
                                if (root.filesBackend) root.filesBackend.setSortMode(index)
                                root.sorting = false
                            }
                        }
                    }
                }
            }
            Text {
                visible: !sheet.sort
                x: 33; y: sheet.audio ? 460 : 234 + sheet.handlerExtra
                width: 120; height: 46
                text: sheet.audio ? "Close" : "Cancel"
                color: "#dde1e3"; font.pixelSize: 27
                TouchGlow { anchors.fill: parent; anchors.leftMargin: -14; down: closeArea.pressed }
                MouseArea {
                    id: closeArea
                    anchors.fill: parent
                    preventStealing: true
                    onClicked: {
                        if (root.choosingHandler) root.endOpening()
                        if (root.filesBackend) root.filesBackend.closePreview()
                    }
                }
            }
            OpenWithChooser {
                id: openWith
                objectName: "filesHandlerList"
                visible: sheet.choosing
                x: 32; y: 150; width: 548; height: implicitHeight
                handlers: sheet.shown.handlers
                busy: root.fileOpener ? root.fileOpener.busy : false
                onOpenRequested: (handlerId, always) => root.fileOpener.open(root.openingPath, handlerId, always)
            }
            Item {
                visible: sheet.audio
                anchors.fill: parent
                Image {
                    x: 272; y: 166; width: 104; height: 104
                    source: "assets/music-outline.svg"
                    sourceSize.width: 208; sourceSize.height: 208
                }
                Text {
                    x: 60; y: 277; width: 528; height: 35
                    horizontalAlignment: Text.AlignHCenter
                    text: root.mediaBackend && root.mediaBackend.loading ? "Preparing audio…"
                        : root.mediaBackend ? root.mediaBackend.error : ""
                    color: "#e4e9ea"; font.family: Fonts.family; font.pixelSize: 20; font.weight: Font.Light
                    elide: Text.ElideRight
                }
                Rectangle {
                    x: 284; y: 300; width: 80; height: 80; radius: 40
                    color: Theme.accentColor
                    opacity: root.mediaBackend && root.mediaBackend.loading ? 0.45 : 1
                    Text {
                        anchors.centerIn: parent
                        text: root.mediaBackend && root.mediaBackend.playing ? "Ⅱ" : "▶"
                        color: "white"; font.pixelSize: 35
                    }
                    MouseArea {
                        anchors.fill: parent
                        preventStealing: true
                        onClicked: if (root.mediaBackend) root.mediaBackend.toggle()
                    }
                }
                WRSlider {
                    id: playbackSlider
                    x: 38; y: 392; width: 572; height: 42
                    from: 0
                    to: Math.max(1, root.mediaBackend ? root.mediaBackend.durationMs : 1)
                    value: root.mediaBackend ? root.mediaBackend.positionMs : 0
                    onMoved: if (root.mediaBackend) root.mediaBackend.seek(value)
                    activeTrackColor: Theme.accentColor
                    inactiveTrackColor: "#748c9296"
                    handleColor: "white"
                    accessibleLabel: qsTr("Playback position")
                }
                Text {
                    x: 39; y: 424; width: 120; height: 30
                    text: root.clockTime(root.mediaBackend ? root.mediaBackend.positionMs : 0)
                    color: "white"; font.family: Fonts.family; font.pixelSize: 22; font.weight: Font.Light
                }
                Text {
                    x: 489; y: 424; width: 120; height: 30
                    horizontalAlignment: Text.AlignRight
                    text: root.clockTime(root.mediaBackend ? root.mediaBackend.durationMs : 0)
                    color: "white"; font.family: Fonts.family; font.pixelSize: 22; font.weight: Font.Light
                }
            }
        }

        Rectangle {
            id: notice
            objectName: "filesNotice"
            readonly property string wanted: root.promptError
                || (root.filesBackend && root.filesBackend.error.length ? root.filesBackend.error
                    : root.fileOpener ? root.fileOpener.message : "")
            property string message: ""
            property real reveal: wanted.length ? 1 : 0
            Behavior on reveal { enabled: !root.reduceMotion; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
            onWantedChanged: if (wanted.length) message = wanted
            visible: reveal > 0.001
            enabled: wanted.length > 0
            opacity: reveal
            x: 48; y: screen.height - 266 + (1 - reveal) * 28; width: screen.width - 96; height: 100; radius: 15; color: "#df293944"
            Text {
                anchors.fill: parent; anchors.margins: 15
                text: notice.message
                color: "white"; font.pixelSize: 22; wrapMode: Text.Wrap
                verticalAlignment: Text.AlignVCenter
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                onClicked: {
                    root.promptError = ""
                    if (root.filesBackend) root.filesBackend.clearError()
                    if (root.fileOpener && !root.fileOpener.busy) root.fileOpener.clearMessage()
                }
            }
        }

    }
}
