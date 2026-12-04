import QtQuick
import QtTest
import ".."

Item {
    id: scene
    width: 768
    height: 1366

    PowerMenu {
        id: menu
        anchors.fill: parent
        reduceMotion: true
    }

    SignalSpy { id: chosen; target: menu; signalName: "chosen" }
    SignalSpy { id: dismissed; target: menu; signalName: "dismissed" }

    TestCase {
        name: "PowerMenu"
        when: windowShown

        function init() {
            menu.reset()
            chosen.clear()
            dismissed.clear()
            menu.show()
        }

        function dragTo(level) {
            const handle = findChild(menu, "powerHandle")
            const x = handle.x + handle.width / 2
            const y = handle.y + handle.height / 2
            mouseDrag(scene, x, y, 0, (level - menu.level) * menu.verticalUnit, Qt.LeftButton)
        }

        function test_opens_with_nothing_chosen() {
            verify(menu.visible)
            compare(menu.stopIndex, -1)
            compare(findChild(menu, "powerHint").text, "Pull the tide down")
        }

        function test_release_before_the_first_stop_springs_back() {
            dragTo(240)
            compare(menu.level, menu.restLevel)
            wait(150)
            compare(chosen.count, 0)
        }

        function test_release_on_each_stop_chooses_it_data() {
            return [
                { tag: "lock", level: 290 },
                { tag: "reboot", level: 410 },
                { tag: "poweroff", level: 560 }
            ]
        }

        function test_release_on_each_stop_chooses_it(data) {
            dragTo(data.level)
            tryCompare(chosen, "count", 1)
            compare(chosen.signalArguments[0][0], data.tag)
        }

        function test_volume_steps_move_one_stop_and_never_choose() {
            menu.step(1)
            compare(menu.stopIndex, 0)
            menu.step(1)
            menu.step(1)
            menu.step(1)
            compare(menu.stopIndex, 2)
            compare(findChild(menu, "powerHint").text, "Let go to power off")
            menu.step(-1)
            compare(menu.stopIndex, 1)
            menu.step(-1)
            menu.step(-1)
            compare(menu.stopIndex, -1)
            wait(150)
            compare(chosen.count, 0)
        }

        function test_tapping_the_handle_chooses_the_stepped_stop() {
            menu.step(1)
            menu.step(1)
            const handle = findChild(menu, "powerHandle")
            mouseClick(handle)
            tryCompare(chosen, "count", 1)
            compare(chosen.signalArguments[0][0], "reboot")
        }

        function test_tapping_a_label_does_nothing() {
            mouseClick(findChild(menu, "powerStop_poweroff"))
            wait(150)
            compare(chosen.count, 0)
            verify(menu.open)
        }

        function test_close_button_and_close_do_not_choose() {
            menu.step(1)
            mouseClick(findChild(menu, "powerClose"))
            verify(!menu.open)
            compare(dismissed.count, 1)
            wait(150)
            compare(chosen.count, 0)
        }

        function test_a_committed_choice_cannot_be_closed() {
            dragTo(560)
            menu.close()
            verify(menu.open)
            tryCompare(chosen, "count", 1)
        }
    }
}
