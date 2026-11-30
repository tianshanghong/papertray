import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1240
    height: 780
    minimumWidth: 960
    minimumHeight: 580
    visible: true
    title: qsTr("Folio")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool forceClose: false
    readonly property bool textInputActive: activeFocusItem !== null &&
                                            (activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit)

    function requestQuit() {
        if (backend.hasUnsavedWork) {
            confirmDialog.openForQuit()
        } else {
            Qt.quit()
        }
    }

    onClosing: function(close) {
        if (backend.hasUnsavedWork && !win.forceClose) {
            close.accepted = false
            confirmDialog.openForQuit()
        }
    }

    Shortcut {
        sequence: "?"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: win.helpVisible = !win.helpVisible
    }
    Shortcut {
        sequence: "Q"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible
        onActivated: win.requestQuit()
    }
    Shortcut {
        sequence: "Space"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible
        onActivated: backend.scan()
    }
    Shortcut {
        sequence: "Shift+Space"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible
        onActivated: backend.scanBackSidesAndInterleave()
    }
    Shortcut {
        sequence: "Ctrl+O"
        context: Qt.ApplicationShortcut
        enabled: !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.openImportDialog()
    }
    Shortcut {
        sequence: "Ctrl+,"
        context: Qt.ApplicationShortcut
        onActivated: settingsDialog.openWithCurrent()
    }
    Shortcut {
        sequence: "Ctrl+Return"
        context: Qt.ApplicationShortcut
        enabled: !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.archiveDocument()
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive
        onActivated: backend.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive
        onActivated: backend.redo()
    }
    Shortcut {
        sequence: "["
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.rotatePage(backend.selectedPageIndex, -90)
    }
    Shortcut {
        sequence: "]"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.rotatePage(backend.selectedPageIndex, 90)
    }
    Shortcut {
        sequence: "I"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.combineSides()
    }
    Shortcut {
        sequences: [StandardKey.Delete, "Backspace"]
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.deletePage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "Up"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.selectPage(backend.selectedPageIndex - 1)
    }
    Shortcut {
        sequence: "Down"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.selectPage(backend.selectedPageIndex + 1)
    }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible) {
                win.helpVisible = false
            } else if (backend.scanning) {
                backend.cancelOperation()
            }
        }
    }

    Item {
        id: rootMirror
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        DropArea {
            id: windowDrop
            anchors.fill: parent
            onDropped: function(drop) {
                if (drop.hasUrls)
                    backend.importUrls(drop.urls)
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top action bar
            Rectangle {
                Layout.fillWidth: true
                height: 60
                color: "#151519"

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: "#262630"
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 6

                    ComboBox {
                        id: scannerCombo
                        Layout.preferredWidth: 210
                        Layout.minimumWidth: 150
                        enabled: !backend.busy && !backend.discoveringScanners && backend.scanners.length > 0
                        model: {
                            var _lang = translator.language
                            if (backend.discoveringScanners)
                                return [qsTr("Searching scanners...")]
                            if (backend.scanners.length === 0)
                                return [qsTr("No scanner detected")]
                            var labels = []
                            for (var i = 0; i < backend.scanners.length; ++i)
                                labels.push(backend.scanners[i].displayLabel)
                            return labels
                        }
                        function syncIndex() {
                            currentIndex = backend.scanners.length > 0 ? Math.max(0, backend.selectedScannerIndex) : 0
                        }
                        onModelChanged: syncIndex()
                        Component.onCompleted: syncIndex()
                        onActivated: function(idx) {
                            if (backend.scanners.length > 0)
                                backend.selectScannerAt(idx)
                        }
                    }

                    Button {
                        text: qsTr("Refresh")
                        flat: true
                        leftPadding: 8
                        rightPadding: 8
                        enabled: !backend.busy && !backend.discoveringScanners
                        onClicked: backend.refreshScanners()
                    }

                    // Source selector: Flatbed / ADF
                    Row {
                        spacing: 2
                        visible: backend.scanners.length > 0

                        Button {
                            text: qsTr("Flatbed")
                            checkable: true
                            checked: backend.scanSource === "Flatbed"
                            enabled: !backend.busy && backend.hasFlatbed
                            flat: true
                            leftPadding: 8
                            rightPadding: 8
                            Material.foreground: checked ? theme.accent : "#a8a9b4"
                            onClicked: backend.scanSource = "Flatbed"
                        }
                        Button {
                            text: qsTr("ADF")
                            checkable: true
                            checked: backend.scanSource === "ADF"
                            enabled: !backend.busy && backend.hasAdf
                            flat: true
                            leftPadding: 8
                            rightPadding: 8
                            Material.foreground: checked ? theme.accent : "#a8a9b4"
                            onClicked: backend.scanSource = "ADF"
                        }
                    }

                    // Mode selector: Color / Gray
                    Row {
                        spacing: 2
                        visible: backend.scanners.length > 0

                        Button {
                            text: qsTr("Color")
                            checkable: true
                            checked: backend.scanMode === "Color"
                            enabled: !backend.busy && backend.supportsColor
                            flat: true
                            leftPadding: 8
                            rightPadding: 8
                            Material.foreground: checked ? theme.accent : "#a8a9b4"
                            onClicked: backend.scanMode = "Color"
                        }
                        Button {
                            text: qsTr("Gray")
                            checkable: true
                            checked: backend.scanMode === "Gray"
                            enabled: !backend.busy && backend.supportsGray
                            flat: true
                            leftPadding: 8
                            rightPadding: 8
                            Material.foreground: checked ? theme.accent : "#a8a9b4"
                            onClicked: backend.scanMode = "Gray"
                        }
                    }

                    ComboBox {
                        id: dpiCombo
                        visible: backend.scanners.length > 0
                        Layout.preferredWidth: 118
                        enabled: !backend.busy
                        model: {
                            var list = backend.availableResolutions
                            var out = []
                            for (var i = 0; i < list.length; ++i)
                                out.push(list[i] + " DPI")
                            return out
                        }
                        function syncIndex() {
                            var list = backend.availableResolutions
                            var idx = list.indexOf(backend.scanDpi)
                            currentIndex = idx >= 0 ? idx : 0
                        }
                        onModelChanged: syncIndex()
                        Component.onCompleted: syncIndex()
                        onActivated: function(idx) {
                            var list = backend.availableResolutions
                            if (idx >= 0 && idx < list.length)
                                backend.scanDpi = list[idx]
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Button {
                        id: scanBtn
                        text: backend.scanning ? qsTr("Cancel") : qsTr("Scan")
                        enabled: backend.scanning || (!backend.busy && backend.scanners.length > 0)
                        leftPadding: 14
                        rightPadding: 14
                        contentItem: Label {
                            text: scanBtn.text
                            color: scanBtn.enabled
                                   ? (backend.scanning ? "white" : theme.accentForeground)
                                   : "#787985"
                            font.weight: Font.DemiBold
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            implicitHeight: 36
                            radius: Math.min(6, theme.radius)
                            color: !scanBtn.enabled
                                   ? "#24242d"
                                   : (backend.scanning ? "#d94f5c" : theme.accent)
                            opacity: scanBtn.down ? 0.85 : (scanBtn.hovered ? 0.92 : 1.0)
                        }
                        onClicked: {
                            if (backend.scanning)
                                backend.cancelOperation()
                            else
                                backend.scan()
                        }
                    }

                    Button {
                        text: qsTr("Scan Backs")
                        visible: backend.pageCount > 0 && backend.hasAdf
                        enabled: !backend.busy && backend.scanners.length > 0
                        leftPadding: 10
                        rightPadding: 10
                        onClicked: backend.scanBackSidesAndInterleave()
                    }

                    Button {
                        text: qsTr("Import")
                        enabled: !backend.busy
                        leftPadding: 10
                        rightPadding: 10
                        onClicked: backend.openImportDialog()
                    }

                    Button {
                        text: qsTr("Settings")
                        flat: true
                        leftPadding: 8
                        rightPadding: 8
                        onClicked: settingsDialog.openWithCurrent()
                    }

                    Button {
                        text: "?"
                        flat: true
                        Layout.preferredWidth: 34
                        onClicked: win.helpVisible = !win.helpVisible
                    }
                }
            }

            // Main 3-column workspace
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                PageStrip {
                    Layout.preferredWidth: 215
                    Layout.fillHeight: true
                    onRequestClear: confirmDialog.openForClear()
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: "#22222b"
                }

                PagePreview {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    dropHighlighted: windowDrop.containsDrag
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: "#22222b"
                }

                ArchivePanel {
                    Layout.preferredWidth: 340
                    Layout.fillHeight: true
                    onOpenSettingsRequested: settingsDialog.openWithCurrent()
                }
            }
        }

        SettingsDialog {
            id: settingsDialog
        }

        HelpOverlay {
            visible: win.helpVisible
            onCloseRequested: win.helpVisible = false
        }

        Dialog {
            id: confirmDialog
            anchors.centerIn: parent
            modal: true
            width: 400
            Material.roundedScale: theme.radius
            property string mode: "clear"

            function openForClear() {
                mode = "clear"
                title = qsTr("Clear scanned pages?")
                open()
            }

            function openForQuit() {
                mode = "quit"
                title = qsTr("Discard unarchived pages?")
                open()
            }

            contentItem: Label {
                text: confirmDialog.mode === "quit"
                      ? qsTr("You have %n page(s) that have not been archived yet.", "", backend.pageCount)
                      : qsTr("This removes all %n page(s) from the current workspace.", "", backend.pageCount)
                wrapMode: Text.WordWrap
                color: "#d8d8e0"
            }

            footer: DialogButtonBox {
                Button {
                    text: qsTr("Cancel")
                    DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                }
                Button {
                    text: confirmDialog.mode === "quit" ? qsTr("Quit") : qsTr("Clear")
                    Material.foreground: "#f7768e"
                    DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                }
            }

            onAccepted: {
                if (mode === "quit") {
                    win.forceClose = true
                    Qt.quit()
                } else {
                    backend.clearDocument()
                }
            }
        }
    }
}
