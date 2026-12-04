import QtQuick
import QtQuick.Window
import QtTest
import ".."

Item {
    id: scene
    width: 768
    height: 1366

    QtObject {
        id: controller
        property int state: 1
        property bool locked: state !== 0
        property bool unlockRequestActive: state === 2 || state === 3 || state === 4
        property bool unlockAuthorized: state === 4

        function requestDevelopmentSwipeUnlock() {
            if (state !== 1) return false
            state = 2
            Qt.callLater(() => {
                if (state !== 2) return
                state = 3
                Qt.callLater(() => { if (state === 3) state = 4 })
            })
            return true
        }
        function finishDevelopmentSwipeUnlock() {
            if (state !== 4) return false
            state = 0
            return true
        }
    }

    Image {
        id: wallpaper
        anchors.fill: parent
        source: Qt.resolvedUrl("../assets/wallpaper.png")
    }

    MouseArea {
        objectName: "underlyingShell"
        anchors.fill: parent
        z: 0
        property int clickCount: 0
        onClicked: clickCount++
    }

    LockScreen {
        id: lock
        anchors.fill: parent
        z: 1
        controller: controller
        wallpaper: wallpaper
        timeText: "12:12 PM"
        weekdayText: "Friday"
        dateText: "October 23, 2026"
        signalAssetBase: Qt.resolvedUrl("../assets/topbar/TopBar/")
        reduceMotion: true
        safeTop: 70
    }

    TestCase {
        name: "LockScreen"
        when: windowShown

        function init() {
            scene.width = 768
            scene.height = 1366
            tryVerify(() => scene.Window.window.width === 768 && scene.Window.window.height === 1366)
            controller.state = 1
            lock.revealProgress = 0
            lock.unlocking = false
            lock.reduceMotion = true
            lock.screenOff = false
            lock.batteryAvailable = false
            lock.batteryCharging = false
            lock.batteryPercent = 0
        }

        function test_clock_date_and_hint_are_visible() {
            verify(lock.visible)
            compare(findChild(lock, "lockClock").text, "12:12")
            compare(findChild(lock, "lockPeriod").text, "PM")
            compare(findChild(lock, "lockWeekday").text, "Friday")
            compare(findChild(lock, "lockDate").text, "October 23, 2026")
            compare(findChild(lock, "lockSwipeHint").text, "Swipe up to unlock")
            verify(findChild(lock, "lockChargeBar").visible === false)
            const rule = findChild(lock, "lockRule")
            verify(findChild(lock, "lockClock").y < rule.y)
            verify(findChild(lock, "lockWeekday").y > rule.y)
            verify(findChild(lock, "lockDimmingOverlay") === null)
            const topGradient = findChild(lock, "lockTopGradient")
            const bottomGradient = findChild(lock, "lockBottomGradient")
            verify(topGradient !== null && topGradient.height < lock.height * 0.7)
            verify(bottomGradient !== null && bottomGradient.height < lock.height * 0.4)
            const topChevron = findChild(lock, "lockTopChevron")
            verify(Math.abs(topChevron.x + topChevron.width / 2 - lock.width / 2) < 1)
        }

        function test_charging_fills_the_rule() {
            lock.batteryAvailable = true
            lock.batteryCharging = true
            lock.batteryPercent = 64
            const rule = findChild(lock, "lockRule")
            const bar = findChild(lock, "lockChargeBar")
            verify(bar.visible)
            fuzzyCompare(bar.width, rule.width * 0.64, 0.5)
            compare(findChild(lock, "lockChargePercent").text, "64%")
            verify(findChild(lock, "lockChargeLabel").visible)
        }

        function test_screen_off_is_dim_and_ignores_swipes() {
            lock.batteryAvailable = true
            lock.batteryPercent = 64
            lock.screenOff = true
            verify(findChild(lock, "lockScreenOff").visible)
            verify(!findChild(lock, "lockStatusIndicators").visible)
            verify(!findChild(lock, "lockSwipeHint").visible)
            verify(!findChild(lock, "lockPeriod").visible)
            verify(findChild(lock, "lockScreenOffBattery").visible)
            verify(Qt.colorEqual(findChild(lock, "lockClock").color, "#8f9ca8"))
            mouseDrag(scene, 384, 1280, 0, -560, Qt.LeftButton)
            compare(controller.state, 1)
            verify(lock.visible)
        }

        function test_taps_do_not_reach_the_underlying_shell() {
            const background = findChild(scene, "underlyingShell")
            mouseClick(scene, 320, 650)
            compare(background.clickCount, 0)
        }

        function test_landscape_resizes_clock_and_status_area() {
            scene.width = 1366
            scene.height = 768
            const clock = findChild(lock, "lockClock")
            const date = findChild(lock, "lockDate")
            const status = findChild(lock, "lockStatusIndicators")
            verify(clock.width > 0 && clock.height > 0)
            verify(date.x + date.width <= lock.width)
            verify(status.width <= lock.width)
            verify(lock.visible)
        }

        function test_short_bottom_swipe_restores_locked_screen() {
            mouseDrag(scene, 384, 1280, 0, -90, Qt.LeftButton)
            compare(controller.state, 1)
            tryCompare(lock, "revealProgress", 0)
            verify(lock.visible)
        }

        function test_live_reveal_tracks_holds_reverses_and_returns() {
            lock.reduceMotion = false
            mousePress(scene, 384, 1280, Qt.LeftButton)
            for (let y = 1260; y >= 1060; y -= 20)
                mouseMove(scene, 384, y, 10, Qt.LeftButton)
            verify(lock.revealProgress > 0.1 && lock.revealProgress < 0.5)
            const sheet = findChild(lock, "lockSheet")
            fuzzyCompare(sheet.y, -lock.revealProgress * lock.height, 0.5)
            compare(sheet.opacity, 1)
            const heldProgress = lock.revealProgress
            wait(120)
            compare(lock.revealProgress, heldProgress)
            for (let y = 1080; y <= 1160; y += 20)
                mouseMove(scene, 384, y, 10, Qt.LeftButton)
            verify(lock.revealProgress < heldProgress)
            mouseRelease(scene, 384, 1160, Qt.LeftButton)
            compare(controller.state, 1)
            tryCompare(lock, "revealProgress", 0, 1000)
            verify(lock.visible)
        }

        function test_completed_swipe_uses_development_unlock_flow() {
            mouseDrag(scene, 384, 1280, 0, -560, Qt.LeftButton)
            tryCompare(controller, "state", 0, 1000)
            tryCompare(lock, "visible", false, 1000)
            verify(lock.revealProgress > 0.9)
            verify(!lock.revealActive)
        }

        function test_reveal_waits_for_authorization_and_keeps_the_screen_shielded() {
            lock.requestUnlock()
            compare(controller.state, 2)
            verify(!lock.unlocking)
            tryCompare(controller, "state", 4, 1000)
            verify(lock.unlocking)
            verify(controller.locked)
            tryVerify(() => lock.revealProgress > 0.2)
            verify(findChild(lock, "lockSheet").opacity < 0.8)
            compare(findChild(lock, "lockSheet").y, 0)
            verify(controller.locked)
            tryCompare(controller, "state", 0, 1000)
            tryCompare(lock, "visible", false, 1000)
        }

        function test_wallpaper_is_one_still_picture_on_the_sheet() {
            lock.reduceMotion = false
            const sheet = findChild(lock, "lockSheet")
            const picture = findChild(lock, "lockWallpaper")
            compare(picture.parent, sheet)
            compare(picture.x, 0)
            compare(picture.y, 0)
            compare(picture.width, lock.width)
            compare(picture.height, lock.height)
            compare(findChild(lock, "tileWallpaper"), null)
            compare(findChild(lock, "lockClock").parent.parent, sheet)
        }

        function test_locking_again_brings_the_whole_sheet_back() {
            lock.reduceMotion = false
            mouseDrag(scene, 384, 1280, 0, -560, Qt.LeftButton)
            tryCompare(lock, "visible", false, 1000)
            controller.state = 1
            verify(lock.visible)
            compare(lock.revealProgress, 0)
            compare(findChild(lock, "lockSheet").y, 0)
        }

        function test_swipe_must_begin_near_bottom() {
            mouseDrag(scene, 384, 600, 0, -800, Qt.LeftButton)
            compare(controller.state, 1)
            verify(lock.visible)
        }
    }
}
