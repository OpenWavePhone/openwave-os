import QtQuick
import QtQuick.Controls
import OpenWave.Theme 1.0
import OpenWave.Fonts 1.0
import OpenWave.Controls 1.0

Item {
    id: page
    objectName: "androidSupportPage"
    property var support: null
    property var prompts: null
    property bool largeText: false
    property string view: ""
    property string licenseTitle: ""
    property string licenseBody: ""
    property var licenseEntries: []
    property bool androidList: false
    property string pendingPrompt: ""
    readonly property bool installed: !!support && support.installed
    readonly property string state: support ? support.state : "unavailable"
    readonly property var info: support ? support.info : ({})
    readonly property int bodySize: largeText ? 30 : 26
    readonly property int labelSize: largeText ? 36 : 32
    readonly property int headingSize: largeText ? 40 : 36
    signal errorRaised(string message)
    readonly property string title: view === "license" ? licenseTitle
        : view === "licenses" ? (androidList ? qsTr("Android licenses") : qsTr("Licenses")) : qsTr("Android Support")
    implicitHeight: view === "license" ? licenseText.implicitHeight : view === "licenses" ? licenseList.contentHeight : content.implicitHeight

    function statusText() {
        if (!support || !support.available) return qsTr("Unavailable")
        if (support.operation === "installing") return qsTr("Installing…")
        if (support.operation === "removing") return qsTr("Removing…")
        switch (state) {
        case "running": return qsTr("Running")
        case "starting": return qsTr("Starting…")
        case "stopping": return qsTr("Stopping…")
        case "failed": return qsTr("Failed")
        case "not-installed": return qsTr("Not installed")
        default: return qsTr("Stopped")
        }
    }

    function statusColor() {
        if (state === "running") return "#3ddc59"
        if (state === "failed") return "#ff7b7b"
        if (state === "starting" || state === "stopping" || (support && support.busy)) return "#ffcf5c"
        return "#a9b0b5"
    }

    function patchDate(value) {
        const parts = String(value || "").split("-")
        if (parts.length !== 3) return value || qsTr("Unknown")
        return Qt.formatDate(new Date(Number(parts[0]), Number(parts[1]) - 1, Number(parts[2])), "dd/MM/yyyy")
    }

    function back() {
        if (view === "license") {
            view = "licenses"
            return true
        }
        if (view === "licenses" && androidList) {
            androidList = false
            licenseEntries = support ? support.licenses() : []
            return true
        }
        if (view.length > 0) {
            view = ""
            return true
        }
        return false
    }

    function openLicenses() {
        if (!support) return
        androidList = false
        licenseEntries = support.licenses()
        view = "licenses"
    }

    function openLicense(entry) {
        if (!support) return
        if (entry.file === "android.json") {
            androidList = true
            licenseEntries = support.androidLicenses()
            return
        }
        licenseTitle = entry.title
        licenseBody = androidList ? entry.text : support.licenseText(entry.file)
        view = "license"
    }

    function askUninstall() {
        if (!support || !prompts || prompts.busy || support.busy) return
        pendingPrompt = "uninstall"
        prompts.selection(qsTr("Remove Android support?"), qsTr("Android stops and its programs are removed."), {
            choices: {keep: qsTr("Keep Android apps and data"), delete: qsTr("Delete Android apps and data")},
            initialText: "keep", acceptLabel: qsTr("Remove"), cancelLabel: qsTr("Cancel")})
    }

    Connections {
        target: page.prompts
        ignoreUnknownSignals: true
        function onFinished(requestId, result, text) {
            const action = page.pendingPrompt
            page.pendingPrompt = ""
            if (action === "uninstall" && result === "accepted" && page.support)
                page.support.uninstall(text === "delete")
        }
    }

    Connections {
        target: page.support
        ignoreUnknownSignals: true
        function onFinished(operation, success, message) {
            if (!success && message.length > 0) page.errorRaised(message)
        }
    }

    Column {
        id: content
        x: 20; width: parent.width - 40
        spacing: 26
        visible: page.view === ""
        topPadding: 22

        Column {
            width: parent.width; spacing: 10
            visible: page.installed
            Repeater {
                model: [
                    {key: "version", label: qsTr("Android version:"), value: page.info.androidVersion || qsTr("Unknown")},
                    {key: "api", label: qsTr("API level:"), value: page.info.apiLevel ? String(page.info.apiLevel) : qsTr("Unknown")},
                    {key: "patch", label: qsTr("Security patch level:"), value: page.patchDate(page.info.securityPatch)}
                ]
                Text {
                    required property var modelData
                    objectName: "androidInfo_" + modelData.key
                    width: content.width; wrapMode: Text.Wrap; textFormat: Text.StyledText
                    text: modelData.label + " <font color='#a9b0b5'>" + modelData.value + "</font>"
                    color: "white"; font.family: Fonts.family; font.pixelSize: page.labelSize
                }
            }
            Text {
                objectName: "androidRuntimeStatus"
                width: content.width; wrapMode: Text.Wrap; textFormat: Text.StyledText
                text: qsTr("Runtime status:") + " <font color='" + page.statusColor() + "'>" + page.statusText() + "</font>"
                color: "white"; font.family: Fonts.family; font.pixelSize: page.labelSize
            }
        }

        Column {
            width: parent.width; spacing: 16
            visible: !page.installed
            Text {
                objectName: "androidNotInstalled"
                width: content.width; wrapMode: Text.Wrap
                text: !page.support || !page.support.available ? qsTr("The Android support service is not running.")
                    : page.support.operation === "installing" ? qsTr("Installing Android support. Confirm the installation when asked; this can take a few minutes.")
                    : qsTr("Android support is not installed. Install the Android Support package to run Android applications.")
                color: "white"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.labelSize
            }
            WRProgressBar {
                width: content.width; visible: !!page.support && page.support.operation === "installing"
                indeterminate: true
            }
            WRButton {
                objectName: "androidInstall"
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Install…")
                visible: !!page.support && page.support.available
                enabled: !!page.support && !page.support.busy
                fontPixelSize: page.bodySize; textColor: "white"; surfaceColor: "#40ffffff"; pressedSurfaceColor: "#60ffffff"
                onClicked: page.support.chooseAndInstall()
            }
        }

        Column {
            width: parent.width; spacing: 10
            visible: page.installed
            Text {
                text: qsTr("Actions:"); color: "white"; font.family: Fonts.family; font.pixelSize: page.headingSize
            }
            Text {
                width: content.width; wrapMode: Text.Wrap
                text: qsTr("Stopping Android will interrupt running Android applications, notifications and background services.")
                color: "#d4dadd"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.bodySize
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 18; topPadding: 16
                WRButton {
                    objectName: page.state === "running" || page.state === "starting" ? "androidStop" : "androidStart"
                    width: 176
                    text: page.state === "running" || page.state === "starting" ? qsTr("Stop") : qsTr("Start")
                    enabled: !!page.support && !page.support.busy
                    fontPixelSize: page.bodySize; textColor: "white"; surfaceColor: "#40ffffff"; pressedSurfaceColor: "#60ffffff"
                    onClicked: page.state === "running" || page.state === "starting" ? page.support.stop() : page.support.start()
                }
                WRButton {
                    objectName: "androidRestart"
                    width: 176
                    text: qsTr("Restart")
                    enabled: !!page.support && !page.support.busy && page.state === "running"
                    fontPixelSize: page.bodySize; textColor: "white"; surfaceColor: "#40ffffff"; pressedSurfaceColor: "#60ffffff"
                    onClicked: page.support.restart()
                }
            }
        }

        Row {
            width: parent.width; spacing: 22
            visible: page.installed
            leftPadding: 14; topPadding: 22
            WRSwitch {
                id: bootSwitch
                objectName: "androidStartOnBoot"
                anchors.top: parent.top; anchors.topMargin: 26
                checked: !!page.support && page.support.startOnBoot
                enabled: !!page.support && !page.support.busy
                onToggled: page.support.setStartOnBoot(checked)
            }
            Column {
                width: parent.width - bootSwitch.width - 36; spacing: 4
                Text {
                    width: parent.width; wrapMode: Text.Wrap
                    text: qsTr("Start Waydroid on startup:"); color: "white"; font.family: Fonts.family; font.pixelSize: page.headingSize
                }
                Text {
                    width: parent.width; wrapMode: Text.Wrap
                    text: qsTr("When disabled, Android starts only when needed. Notifications and background services are unavailable while Android is stopped.")
                    color: "#d4dadd"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.bodySize
                }
            }
        }

        Column {
            width: parent.width; spacing: 10
            visible: page.installed
            Text { text: qsTr("Licenses:"); color: "white"; font.family: Fonts.family; font.pixelSize: page.headingSize }
            Text {
                width: content.width; wrapMode: Text.Wrap
                text: qsTr("View software licenses for Android components.")
                color: "#d4dadd"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.bodySize
            }
            WRButton {
                objectName: "androidLicenses"
                anchors.horizontalCenter: parent.horizontalCenter
                width: 176; text: qsTr("Licenses")
                fontPixelSize: page.bodySize; textColor: "white"; surfaceColor: "#40ffffff"; pressedSurfaceColor: "#60ffffff"
                onClicked: page.openLicenses()
            }
        }

        Column {
            width: parent.width; spacing: 10
            visible: page.installed
            bottomPadding: 30
            Text { text: qsTr("Uninstall:"); color: "white"; font.family: Fonts.family; font.pixelSize: page.headingSize }
            Text {
                width: content.width; wrapMode: Text.Wrap
                text: page.support && page.support.operation === "removing" ? qsTr("Removing Android support. Confirm the removal when asked.")
                    : qsTr("Remove Android support. You can keep Android apps and data for a later reinstall.")
                color: "#d4dadd"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.bodySize
            }
            WRButton {
                objectName: "androidUninstall"
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Uninstall…")
                enabled: !!page.support && !page.support.busy
                fontPixelSize: page.bodySize; textColor: "#ffb4b4"; surfaceColor: "#40ffffff"; pressedSurfaceColor: "#60ffffff"
                onClicked: page.askUninstall()
            }
        }
    }

    ListView {
        id: licenseList
        objectName: "androidLicenseList"
        visible: page.view === "licenses"
        x: 10; width: parent.width - 20
        height: contentHeight
        interactive: false
        model: page.licenseEntries
        delegate: AbstractButton {
            id: licenseRow
            required property var modelData
            width: licenseList.width
            height: Math.max(84, rowText.implicitHeight + 28)
            onClicked: page.openLicense(modelData)
            background: Rectangle {
                color: licenseRow.down ? "#18ffffff" : "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#80ffffff" }
            }
            contentItem: Column {
                id: rowText
                topPadding: 12
                Text {
                    width: licenseRow.width - 20; elide: Text.ElideRight
                    text: licenseRow.modelData.title; textFormat: Text.PlainText
                    color: "white"; font.family: Fonts.family; font.weight: Font.ExtraLight; font.pixelSize: page.labelSize
                }
                Text {
                    width: licenseRow.width - 20; elide: Text.ElideRight
                    text: page.androidList ? qsTr("%n file(s)", "", licenseRow.modelData.files) : licenseRow.modelData.license
                    color: "#a9b0b5"; font.family: Fonts.family; font.pixelSize: page.bodySize - 4
                }
            }
        }
    }

    Text {
        id: licenseText
        objectName: "androidLicenseText"
        visible: page.view === "license"
        x: 20; width: parent.width - 40
        topPadding: 16; bottomPadding: 40
        text: page.licenseBody; textFormat: Text.PlainText; wrapMode: Text.Wrap
        color: "#e6eaec"; font.family: Fonts.family; font.pixelSize: page.bodySize - 4
    }
}
