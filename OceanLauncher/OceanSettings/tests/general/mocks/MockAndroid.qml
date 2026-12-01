import QtQuick

QtObject {
    property bool available: true
    property bool installed: false
    property string state: "not-installed"
    property bool startOnBoot: true
    property bool busy: false
    property string operation: ""
    property var info: ({})
    property string error: ""
    property var calls: []
    signal finished(string operation, bool success, string message)

    function record(name) { calls = calls.concat([name]) }
    function refresh() { record("refresh") }
    function start() { record("start") }
    function stop() { record("stop") }
    function restart() { record("restart") }
    function setStartOnBoot(enabled) { record("startOnBoot:" + enabled) }
    function chooseAndInstall() { record("install") }
    function uninstall(deleteData) { record("uninstall:" + deleteData) }
    function licenses() {
        return [{title: "Waydroid", license: "GPL-3.0", file: "component-0.txt"},
                {title: "Android 13 (2 licenses)", license: "Android", file: "android.json"}]
    }
    function androidLicenses() { return [{title: "Apache License", files: 12, text: "Apache text"}] }
    function licenseText(file) { return file === "component-0.txt" ? "GNU GENERAL PUBLIC LICENSE" : "" }
}
