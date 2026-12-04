import QtQuick
import QtQuick.Window
import QtTest
import ".." as Photos

Item {
    QtObject {
        id: library
        property var photos: [
            {url: "", title: "Ocean.png", album: "Landscapes", dateLabel: "Today", format: "PNG", dimensions: "100 × 100", size: "1 KiB", timestamp: "Today", animated: false},
            {url: "", title: "Mountain.jpg", album: "Landscapes", dateLabel: "Yesterday", format: "JPEG", dimensions: "100 × 100", size: "2 KiB", timestamp: "Yesterday", animated: false}]
        property var albums: [{name: "Landscapes", cover: "", count: 2}]
        property var supportedFormats: ["PNG", "JPEG"]
        property var supportedMimeTypes: ["image/png", "image/jpeg"]
        property string error: ""
        property bool libraryAvailable: false
        property var removed: []
        property var favorited: []
        property var albumAdds: []
        signal changed()
        property var names: ["Trips"]
        property var calls: []
        function userAlbums() { return names }
        function createAlbum(name, paths) { calls = ["create", name, paths.join(",")]; return true }
        function removeFromAlbum(name, paths) { calls = ["remove", name, paths.join(",")]; return true }
        function renameAlbum(from, to) { calls = ["rename", from, to]; return true }
        function deleteAlbum(name) { calls = ["delete", name]; return true }
        function refresh() {}
        function toggleFavorite(path) { favorited = favorited.concat([path]) }
        function setFavorites(paths, value) { favorited = paths }
        function addToAlbum(name, paths) { albumAdds = [name, paths.length]; return true }
        function indexOfPath(path) { return photos.findIndex(photo => photo.path === path) }
        function removePaths(paths) { removed = paths }
        function openImage(url) { return 0 }
        function importImage(url, name) { return 0 }
        function loadFolder(url) { return true }
    }
    Photos.Main { id: gallery; library: library; captureMode: true }
    QtObject {
        id: trashStub
        property var requested: []
        property string restoredToken: ""
        signal trashed(string token, var moved)
        signal restored(int count)
        signal failed(string message)
        function trash(paths) { requested = paths }
        function restore(token) { restoredToken = token }
    }
    QtObject {
        id: portal
        property bool busy: false
        property string kind: ""
        property var options: ({})
        signal completed(var grants)
        signal cancelled()
        signal errorOccurred(string message)
        function openFile(value) { kind = "single"; options = value }
        function openFiles(value) { kind = "multiple"; options = value }
    }
    TestCase {
        name: "GalleryConcept"
        when: windowShown
        function init() {
            gallery.showNormal()
            gallery.width = 768; gallery.height = 1366
            gallery.captureMode = true; gallery.reducedMotion = false
            gallery.zoom = 1; gallery.selectedIndex = 0
            gallery.viewerOpen = false; gallery.currentPage = "photos"
            gallery.searching = false; gallery.selecting = false; gallery.selected = ({})
            gallery.albumFilter = ""; gallery.slideshow = false; gallery.infoOpen = false
            gallery.portalClient = null; portal.kind = ""; portal.busy = false
            gallery.trashClient = null; gallery.toastText = ""; gallery.undoToken = ""; gallery.level = 0
            gallery.choosingFor = ""; gallery.choosingNew = false; gallery.albumPrompt = ""; gallery.albumPromptError = ""
            library.calls = []; library.albumAdds = []
            wait(20)
        }
        function swipePhoto(dx, dy, touchInput) {
            const pager = findChild(gallery, "galleryPhotoPager")
            const x = dx < 0 ? pager.width * 0.75 : pager.width * 0.25
            const y = pager.height / 2
            if (!touchInput) { mouseDrag(pager, x, y, dx, dy, Qt.LeftButton); return }
            const touch = touchEvent(pager)
            touch.press(0, pager, x, y).commit()
            for (let i = 1; i <= 10; ++i) {
                touch.move(0, pager, x + dx * i / 10, y + dy * i / 10).commit()
                wait(16)
            }
            touch.release(0, pager, x + dx, y + dy).commit()
        }
        function test_touchSwipesBothWaysAndResetsBetweenGestures() {
            gallery.openPhoto(0)
            const pager = findChild(gallery, "galleryPhotoPager")
            swipePhoto(-300, 0, true)
            tryCompare(gallery, "selectedIndex", 1)
            compare(pager.offset, 0)
            swipePhoto(300, 0, true)
            tryCompare(gallery, "selectedIndex", 0)
            swipePhoto(-300, 0, true)
            tryCompare(gallery, "selectedIndex", 1)
        }
        function test_mouseDragNavigatesWithoutModifiers() {
            gallery.openPhoto(0)
            swipePhoto(-300, 0, false)
            tryCompare(gallery, "selectedIndex", 1)
        }
        function test_photoFollowsFingerThenSettlesBeforeTitleChanges() {
            gallery.openPhoto(0); gallery.captureMode = false
            const pager = findChild(gallery, "galleryPhotoPager")
            const title = findChild(gallery, "galleryPhotoTitle")
            const touch = touchEvent(pager)
            touch.press(0, pager, 560, 400).commit()
            touch.move(0, pager, 510, 400).commit(); wait(16)
            touch.move(0, pager, 260, 400).commit(); wait(16)
            verify(pager.offset < -100); compare(gallery.selectedIndex, 0)
            touch.release(0, pager, 260, 400).commit()
            wait(50)
            verify(pager.settling); compare(gallery.selectedIndex, 0)
            compare(title.displayedText, "Ocean.png")
            tryCompare(gallery, "selectedIndex", 1)
            tryCompare(title, "transitioning", false)
            compare(title.displayedText, "Mountain.jpg"); compare(pager.offset, 0)
        }
        function test_pinchCancelsPhotoSwipe() {
            gallery.openPhoto(0)
            const pager = findChild(gallery, "galleryPhotoPager")
            const touch = touchEvent(pager)
            touch.press(0, pager, 400, 400).commit()
            touch.move(0, pager, 350, 400).commit(); wait(16)
            touch.move(0, pager, 300, 400).commit(); wait(16)
            touch.press(1, pager, 500, 400).commit(); wait(16)
            touch.move(0, pager, 250, 400).move(1, pager, 550, 400).commit(); wait(16)
            touch.move(0, pager, 200, 400).move(1, pager, 600, 400).commit(); wait(16)
            touch.release(0, pager, 200, 400).release(1, pager, 600, 400).commit()
            wait(30)
            compare(gallery.selectedIndex, 0); compare(pager.offset, 0)
            verify(gallery.zoom > 1)
        }
        function test_shortAndVerticalSwipesKeepCurrentPhoto() {
            gallery.openPhoto(0)
            const pager = findChild(gallery, "galleryPhotoPager")
            swipePhoto(-35, 0, true)
            wait(30); compare(gallery.selectedIndex, 0); compare(pager.offset, 0)
            swipePhoto(30, 300, true)
            wait(30); compare(gallery.selectedIndex, 0); compare(pager.offset, 0)
        }
        function test_zoomedDragPansWithoutChangingPhoto() {
            gallery.openPhoto(0); gallery.zoom = 2
            swipePhoto(-300, 0, true)
            wait(30); compare(gallery.selectedIndex, 0)
            verify(findChild(gallery, "galleryPhotoCanvas").contentX > 0)
            gallery.step(1)
            compare(gallery.zoom, 1)
            compare(findChild(gallery, "galleryPhotoPager").zoom, 1)
        }
        function test_titleCrossfadesAndFinishesAfterRapidNavigation() {
            gallery.openPhoto(0); gallery.captureMode = false
            const title = findChild(gallery, "galleryPhotoTitle")
            gallery.step(1)
            compare(title.outgoingText, "Ocean.png")
            compare(title.displayedText, "Mountain.jpg")
            wait(80)
            verify(title.progress > 0 && title.progress < 1)
            verify(findChild(title, "outgoingTitle").opacity > 0)
            verify(findChild(title, "currentTitle").opacity > 0)
            gallery.step(1)
            tryCompare(title, "transitioning", false)
            compare(title.displayedText, gallery.photo.title)
            compare(title.progress, 1)
        }
        function test_reducedMotionStillAllowsSwiping() {
            gallery.openPhoto(0); gallery.captureMode = false; gallery.reducedMotion = true
            swipePhoto(-300, 0, true)
            tryCompare(gallery, "selectedIndex", 1)
            const title = findChild(gallery, "galleryPhotoTitle")
            compare(title.transitioning, false); compare(title.progress, 1)
        }
        function test_photoTapOpensViewerAndBackReturns() {
            const timeline = findChild(gallery, "galleryTimeline")
            mouseClick(timeline, 100, 150)
            compare(gallery.viewerOpen, true)
            compare(gallery.photo.title, "Ocean.png")
            gallery.zoom = 3
            gallery.step(1)
            compare(gallery.photo.title, "Mountain.jpg"); compare(gallery.zoom, 1)
            gallery.back(); compare(gallery.viewerOpen, false)
        }
        function test_systemBackKeyReturnsToGallery() {
            gallery.openPhoto(0)
            gallery.requestActivate()
            wait(30)
            keyClick(Qt.Key_Back)
            tryCompare(gallery, "viewerOpen", false)
        }
        function test_rootBackMinimizesAndPreservesState() {
            gallery.selectedIndex = 1
            gallery.requestActivate()
            wait(30)
            try {
                keyClick(Qt.Key_Back)
                tryCompare(gallery, "visibility", Window.Minimized)
                compare(gallery.selectedIndex, 1)
            } finally {
                gallery.showNormal()
            }
        }
        function test_searchFiltersPhotosAndDates() {
            gallery.searching = true
            findChild(gallery, "gallerySearch").text = "mountain"
            compare(gallery.visiblePhotos.length, 1)
            compare(gallery.sections.length, 1)
            compare(gallery.sections[0].label, "Yesterday")
            gallery.back(); compare(gallery.searching, false)
        }
        function test_selectionDoesNotOpenViewer() {
            gallery.selecting = true
            const timeline = findChild(gallery, "galleryTimeline")
            mouseClick(timeline, 100, 150)
            compare(gallery.viewerOpen, false)
            compare(Object.keys(gallery.selected).length, 1)
            gallery.back(); compare(gallery.selecting, false)
            compare(Object.keys(gallery.selected).length, 0)
        }
        function test_viewerWrapsAndInfoBackKeepsPhotoOpen() {
            gallery.openPhoto(1); gallery.step(1)
            compare(gallery.selectedIndex, 0)
            gallery.step(-1); compare(gallery.selectedIndex, 1)
            gallery.infoOpen = true; gallery.back()
            compare(gallery.infoOpen, false); compare(gallery.viewerOpen, true)
        }
        function test_filteredAlbumBackReturnsToAlbums() {
            gallery.albumFilter = "Landscapes"; gallery.currentPage = "photos"
            gallery.back()
            compare(gallery.albumFilter, ""); compare(gallery.currentPage, "albums")
        }
        function test_viewerBackgroundCoversStatusAreaAndWindowEdges_data() {
            return [{tag: "qemu", width: 544, height: 960},
                    {tag: "wide", width: 900, height: 1000},
                    {tag: "tall", width: 500, height: 1100}]
        }
        function test_viewerBackgroundCoversStatusAreaAndWindowEdges(data) {
            gallery.width = data.width; gallery.height = data.height
            gallery.portalClient = portal
            gallery.openPhoto(0)
            waitForRendering(gallery.contentItem)
            const image = grabImage(gallery.contentItem)
            const points = [[0, 0], [data.width - 1, 0], [data.width / 2, 20],
                            [0, data.height - 1], [data.width - 1, data.height - 1]]
            for (const point of points) {
                compare(image.red(point[0], point[1]), 22)
                compare(image.green(point[0], point[1]), 29)
                compare(image.blue(point[0], point[1]), 33)
            }
            gallery.back()
            compare(findChild(gallery, "galleryViewerBackground").visible, false)
        }
        function levelButton(index) {
            function search(item) {
                if (item.objectName === "galleryLevel_" + index) return item
                for (let i = 0; i < item.children.length; ++i) { const found = search(item.children[i]); if (found) return found }
                return null
            }
            return search(findChild(gallery, "galleryLevels"))
        }
        function test_levelControlSwitchesDaysMonthsYearsAndAlbums() {
            verify(levelButton(1) !== null, "level buttons exist")
            for (const level of [1, 2, 0]) {
                mouseClick(levelButton(level))
                compare(gallery.level, level); compare(gallery.currentPage, "photos")
            }
            mouseClick(levelButton(3))
            compare(gallery.currentPage, "albums")
            const albums = findChild(gallery, "galleryAlbums")
            tryVerify(() => albums.itemAtIndex(0) !== null)
            mouseClick(albums.itemAtIndex(0))
            compare(gallery.albumFilter, "Landscapes")
            compare(gallery.visiblePhotos.length, 2)
            gallery.back(); compare(gallery.albumFilter, "")
        }
        function test_holdSelectsAndTrashUsesSystemRequestWithUndo() {
            gallery.trashClient = trashStub
            trashStub.requested = []; library.removed = []
            const saved = library.photos
            library.photos = saved.map((photo, i) => Object.assign({}, photo, {path: "/home/p" + i}))
            gallery.tileHeld("/home/p0"); gallery.tileTapped("/home/p1")
            compare(gallery.selecting, true); compare(gallery.selectedKeys.length, 2)
            verify(findChild(gallery, "gallerySelectionBar").visible)
            gallery.trashPaths(gallery.pathsOf(gallery.selectedKeys))
            compare(trashStub.requested.join(","), "/home/p0,/home/p1")
            compare(library.removed.length, 0)
            trashStub.trashed("token-1", ["/home/p0", "/home/p1"])
            compare(gallery.selecting, false)
            tryVerify(() => library.removed.length === 2)
            compare(gallery.undoToken, "token-1")
            mouseClick(findChild(gallery, "galleryUndo"))
            compare(trashStub.restoredToken, "token-1")
            trashStub.restored(2); verify(gallery.toastText.indexOf("restored") > 0)
            const before = gallery.toastText
            trashStub.failed("Cancelled"); compare(gallery.toastText, before)
            library.photos = saved
            gallery.trashClient = null
        }
        function test_importedPhotosAreNeverSentToTrash() {
            gallery.trashClient = trashStub
            trashStub.requested = []
            const saved = library.photos
            library.photos = [Object.assign({}, saved[0], {path: "/app/imported.png", imported: true})]
            gallery.trashPaths(["/app/imported.png"])
            compare(trashStub.requested.length, 0)
            verify(gallery.toastText.length > 0)
            library.photos = saved
            gallery.trashClient = null
        }
        function test_viewerDetailsFavouriteAndSlideshow() {
            const saved = library.photos
            library.photos = saved.map((photo, i) => Object.assign({}, photo, {path: "/home/p" + i}))
            library.favorited = []
            gallery.openPhoto(0)
            gallery.infoOpen = true
            tryVerify(() => findChild(gallery, "galleryDetailsSheet").visible)
            gallery.back(); compare(gallery.infoOpen, false)
            findChild(gallery, "galleryViewer").favoriteRequested()
            compare(library.favorited.join(","), "/home/p0")
            gallery.startSlideshow(); compare(gallery.slideshow, true)
            tryVerify(() => findChild(gallery, "galleryMoments").visible)
            gallery.back(); compare(gallery.slideshow, false); compare(gallery.viewerOpen, true)
            gallery.back(); compare(gallery.viewerOpen, false)
            library.photos = saved
        }
        function test_rescanKeepsViewerAndSlideshowOnTheSamePhoto() {
            const saved = library.photos
            const named = saved.map((photo, i) => Object.assign({}, photo, {path: "/home/p" + i}))
            library.photos = named
            gallery.openPhoto(1)
            compare(gallery.photo.title, "Mountain.jpg")
            library.photos = [Object.assign({}, named[0], {path: "/home/new", title: "New.jpg"})].concat(named)
            library.changed()
            compare(gallery.photo.title, "Mountain.jpg")
            gallery.startSlideshow()
            const moments = findChild(gallery, "galleryMoments")
            library.photos = named
            library.changed()
            compare(moments.photo.title, "Mountain.jpg")
            gallery.back()
            compare(gallery.photo.title, "Mountain.jpg")
            library.photos = saved
        }
        function test_verticalSwipesOpenDetailsThenCloseViewer() {
            gallery.openPhoto(0)
            swipePhoto(0, -300, true)
            tryCompare(gallery, "infoOpen", true)
            gallery.infoOpen = false
            wait(50)
            swipePhoto(0, 300, true)
            tryCompare(gallery, "viewerOpen", false)
        }
        function test_nativePortalUsesImageFilterAndOpensImportedPhoto() {
            gallery.portalClient = portal
            gallery.choosePhotos(true)
            compare(portal.kind, "single"); compare(portal.options.mimeTypes, library.supportedMimeTypes)
            portal.completed([{name: "photo.png", temporaryCopy: () => "file:///tmp/test.png"}])
            compare(gallery.viewerOpen, true)
            gallery.back()
            gallery.choosePhotos(false)
            compare(portal.kind, "multiple")
            portal.completed([{name: "photo.png", temporaryCopy: () => "file:///tmp/test.png"}])
            compare(gallery.viewerOpen, false); compare(gallery.currentPage, "photos")
        }
        function withAlbum(body) {
            const photos = library.photos, albums = library.albums
            library.photos = photos.map((photo, i) => Object.assign({}, photo, {path: "/home/p" + i, albumKeys: i === 0 ? ["user:Trips"] : []}))
            library.albums = [{key: "user:Trips", name: "Trips", user: true, count: 1, covers: [""], cover: ""}]
            body()
            library.photos = photos
            library.albums = albums
        }
        function dialog(name) { return findChild(gallery, name) }
        function test_plusOnAlbumsCreatesAnAlbumFromChosenPhotos() {
            withAlbum(() => {
                const plus = dialog("galleryAlbumAdd")
                verify(!plus.visible)
                gallery.currentPage = "albums"
                verify(plus.visible)
                mouseClick(plus)
                compare(gallery.albumPrompt, "new")
                const field = dialog("galleryAlbumName")
                tryVerify(() => field.focus)
                verify(!dialog("galleryAlbumPromptConfirm").enabled)
                field.text = "Trips"
                mouseClick(dialog("galleryAlbumPromptConfirm"))
                compare(gallery.albumPrompt, "new")
                verify(dialog("galleryAlbumPromptError").visible)
                verify(field.focus)
                field.text = "  Winter  "
                compare(gallery.albumPromptError, "")
                mouseClick(dialog("galleryAlbumPromptConfirm"))
                compare(gallery.albumPrompt, "")
                compare(gallery.choosingFor, "Winter")
                verify(gallery.selecting)
                compare(gallery.visiblePhotos.length, 2)
                compare(dialog("gallerySubtitle").text, "to “Winter”")
                gallery.tileTapped("/home/p1")
                tryVerify(() => dialog("galleryChooseDone").visible)
                tryCompare(dialog("gallerySelectionBar"), "y", dialog("gallerySelectionBar").parent.height - 156)
                mouseClick(dialog("galleryChooseDone"))
                compare(library.calls.join("|"), "create|Winter|/home/p1")
                compare(gallery.choosingFor, "")
                compare(gallery.albumFilter, "user:Winter")
                verify(!gallery.selecting)
            })
        }
        function test_cancellingTheChoiceCreatesNothing() {
            withAlbum(() => {
                gallery.currentPage = "albums"
                gallery.beginChoosing("Winter", true)
                gallery.back()
                compare(library.calls.length, 0)
                compare(gallery.choosingFor, "")
                compare(gallery.currentPage, "albums")
                verify(!gallery.selecting)
            })
        }
        function test_albumPlusOffersOnlyPhotosNotAlreadyInIt() {
            withAlbum(() => {
                gallery.openAlbum("user:Trips", null)
                compare(gallery.visiblePhotos.length, 1)
                mouseClick(dialog("galleryAlbumAdd"))
                compare(gallery.choosingFor, "Trips")
                compare(gallery.visiblePhotos.length, 1)
                compare(gallery.visiblePhotos[0].path, "/home/p1")
                verify(!dialog("galleryChooseDone").enabled)
                gallery.tileTapped("/home/p1")
                gallery.finishChoosing()
                compare(library.albumAdds.join("|"), "Trips|1")
                compare(gallery.albumFilter, "user:Trips")
            })
        }
        function test_selectedPhotosCanBeRemovedFromYourAlbumOnly() {
            withAlbum(() => {
                gallery.openAlbum("user:Trips", null)
                gallery.tileHeld("/home/p0")
                const remove = dialog("gallerySelectionRemove")
                tryVerify(() => remove.visible)
                gallery.removeSelectedFromAlbum()
                compare(library.calls.join("|"), "remove|Trips|/home/p0")
                verify(!gallery.selecting)
                gallery.albumFilter = "folder:Landscapes"; gallery.selecting = true
                verify(!remove.visible)
                verify(!dialog("galleryAlbumAdd").visible)
            })
        }
        function test_renameFromTheMenuKeepsTheKeyboardOnTheName() {
            withAlbum(() => {
                gallery.requestActivate()
                tryVerify(() => gallery.active)
                gallery.openAlbum("user:Trips", null)
                const header = dialog("galleryMenuButton")
                verify(header.visible)
                mouseClick(header)
                const menu = dialog("galleryMenu")
                tryVerify(() => menu.opened)
                const entry = findChild(menu.contentItem, "galleryMenu_rename")
                mouseClick(entry)
                compare(gallery.albumPrompt, "rename")
                tryVerify(() => !menu.visible)
                verify(dialog("galleryAlbumName").activeFocus)
                gallery.back()
            })
        }
        function test_renameAndDeleteAskFirst() {
            withAlbum(() => {
                gallery.openAlbum("user:Trips", null)
                gallery.askAlbum("rename")
                compare(dialog("galleryAlbumName").text, "Trips")
                dialog("galleryAlbumName").text = "Journeys"
                mouseClick(dialog("galleryAlbumPromptConfirm"))
                compare(library.calls.join("|"), "rename|Trips|Journeys")
                compare(gallery.albumFilter, "user:Journeys")
                library.calls = []
                gallery.albumFilter = "user:Trips"
                gallery.askAlbum("delete")
                compare(dialog("galleryAlbumPromptTitle").text, "Delete “Trips”?")
                verify(!dialog("galleryAlbumName").visible)
                gallery.back()
                compare(library.calls.length, 0)
                gallery.askAlbum("delete")
                mouseClick(dialog("galleryAlbumPromptConfirm"))
                compare(library.calls.join("|"), "delete|Trips")
                compare(gallery.albumFilter, "")
                compare(gallery.currentPage, "albums")
            })
        }
        function test_emptyAlbumShowsAnOutlineAndAWayToFillIt() {
            const albums = library.albums
            library.albums = [{key: "user:Trips", name: "Trips", user: true, count: 0, covers: [], cover: ""}]
            gallery.currentPage = "albums"
            const grid = dialog("galleryAlbums")
            tryVerify(() => grid.itemAtIndex(0) !== null)
            verify(findChild(grid.itemAtIndex(0), "galleryAlbumEmpty").visible)
            gallery.openAlbum("user:Trips", null)
            verify(dialog("galleryAlbumNothing").visible)
            mouseClick(dialog("galleryAlbumFill"))
            compare(gallery.choosingFor, "Trips")
            library.albums = albums
        }
    }
}
