import QtQuick
import QtTest
import ".."

Item {
    width: 768
    height: 1366

    VolumePanel {
        id: panel
        reduceMotion: true
        unit: 2
    }

    TestCase {
        name: "VolumePanel"
        when: windowShown

        function filled() {
            let count = 0
            for (let index = 0; index < 10; ++index)
                if (Qt.colorEqual(findChild(panel, "volumeSegment_" + index).color, panel.accent))
                    ++count
            return count
        }

        function test_segments_follow_the_volume_from_the_bottom() {
            panel.volume = 70
            compare(filled(), 7)
            verify(!Qt.colorEqual(findChild(panel, "volumeSegment_0").color, panel.accent))
            verify(Qt.colorEqual(findChild(panel, "volumeSegment_9").color, panel.accent))
            compare(findChild(panel, "volumePercent").text, "70%")
            panel.volume = 0
            compare(filled(), 0)
            panel.volume = 100
            compare(filled(), 10)
        }

        function test_shows_then_hides_itself() {
            panel.show()
            verify(panel.visible)
            tryCompare(panel, "visible", false, 4000)
        }
    }
}
