import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 640
    minimumHeight: 520
    visible: true
    title: qsTr("Papertray")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool forceClose: false
    readonly property bool compactLayout: width < 1040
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
        sequence: "Ctrl+G"
        context: Qt.ApplicationShortcut
        enabled: !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible
        onActivated: backend.autoFillWithAi()
    }
    Shortcut {
        sequence: "Ctrl+Shift+G"
        context: Qt.ApplicationShortcut
        enabled: !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount >= 2
        onActivated: backend.autoSplitWithAi()
    }
    Shortcut {
        sequence: "S"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.selectedPageIndex > 0
        onActivated: backend.toggleSplitAtPage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "Ctrl+,"
        context: Qt.ApplicationShortcut
        onActivated: settingsDialog.openWithCurrent()
    }
    Shortcut {
        sequence: "Ctrl+Return"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !settingsDialog.opened && !confirmDialog.opened && backend.pageCount > 0
        onActivated: {
            if (backend.documentCount > 1)
                backend.archiveAllDocuments()
            else
                backend.archiveDocument()
        }
    }
    Shortcut {
        sequence: "Ctrl+Shift+C"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.copyDocumentPdfToClipboard()
    }
    Shortcut {
        sequence: "Ctrl+Shift+S"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.saveDocumentPdfAs()
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.redo()
    }
    Shortcut {
        sequence: "["
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.rotatePage(backend.selectedPageIndex, -90)
    }
    Shortcut {
        sequence: "]"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.rotatePage(backend.selectedPageIndex, 90)
    }
    Shortcut {
        sequence: "I"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.combineSides()
    }
    Shortcut {
        sequence: "D"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.autoDeskewPage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "E"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.toggleEnhanceBar()
    }
    Shortcut {
        sequence: "C"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.toggleCropMode()
    }
    Shortcut {
        sequences: [StandardKey.Delete, "Backspace"]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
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
        sequence: "Left"
        context: Qt.ApplicationShortcut
        enabled: win.compactLayout && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.selectPage(backend.selectedPageIndex - 1)
    }
    Shortcut {
        sequence: "Right"
        context: Qt.ApplicationShortcut
        enabled: win.compactLayout && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened
        onActivated: backend.selectPage(backend.selectedPageIndex + 1)
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        context: Qt.ApplicationShortcut
        enabled: pagePreview.cropMode && !win.textInputActive && !settingsDialog.opened && !confirmDialog.opened && !win.helpVisible
        onActivated: pagePreview.cropMode = false
    }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible) {
                win.helpVisible = false
            } else if (pagePreview.cropMode) {
                pagePreview.cropMode = false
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

            // Primary header bar
            Rectangle {
                Layout.fillWidth: true
                height: 48
                color: "#151519"

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: "#23242e"
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 6

                    AppCombo {
                        id: scannerCombo
                        Layout.fillWidth: true
                        Layout.maximumWidth: 270
                        Layout.minimumWidth: 120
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

                    AppButton {
                        text: "↻"
                        variant: "secondary"
                        iconOnly: true
                        tooltipText: qsTr("Refresh")
                        enabled: !backend.busy && !backend.discoveringScanners
                        onClicked: backend.refreshScanners()
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 4
                    }

                    AppButton {
                        text: backend.scanning
                              ? qsTr("Cancel")
                              : (backend.awaitingBackSides ? qsTr("Scan Backs") : qsTr("Scan"))
                        variant: backend.scanning ? "danger" : "primary"
                        shortcutHint: (!win.compactLayout && !backend.scanning) ? "Space" : ""
                        enabled: backend.scanning || (!backend.busy && backend.scanners.length > 0)
                        onClicked: {
                            if (backend.scanning)
                                backend.cancelOperation()
                            else
                                backend.scan()
                        }
                    }

                    AppButton {
                        text: qsTr("Import")
                        variant: "secondary"
                        enabled: !backend.busy
                        onClicked: backend.openImportDialog()
                    }

                    AppButton {
                        text: win.width < 680 ? "⚙\uFE0E" : qsTr("Settings")
                        variant: "secondary"
                        iconOnly: win.width < 680
                        tooltipText: qsTr("Settings")
                        onClicked: settingsDialog.openWithCurrent()
                    }

                    AppButton {
                        text: "?"
                        variant: "secondary"
                        iconOnly: true
                        tooltipText: qsTr("Keyboard Shortcuts")
                        onClicked: win.helpVisible = !win.helpVisible
                    }
                }
            }

            // Secondary scanner options strip (auto-wraps on narrow tiles)
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: secBarFlow.implicitHeight + 10
                color: "#111115"
                visible: backend.scanners.length > 0

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: "#20212a"
                }

                Flow {
                    id: secBarFlow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 6

                    // Source segmented pill
                    Rectangle {
                        height: 28
                        width: sourceRow.implicitWidth + 6
                        radius: Math.min(5, theme.radius)
                        color: "#181920"
                        border.color: "#272934"

                        Row {
                            id: sourceRow
                            anchors.centerIn: parent
                            spacing: 2

                            AppButton {
                                text: qsTr("Flatbed")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.scanSource === "Flatbed"
                                enabled: !backend.busy && backend.hasFlatbed
                                onClicked: backend.scanSource = "Flatbed"
                            }
                            AppButton {
                                text: qsTr("ADF")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.scanSource === "ADF"
                                enabled: !backend.busy && backend.hasAdf
                                onClicked: backend.scanSource = "ADF"
                            }
                        }
                    }

                    // 1-Sided / 2-Sided manual duplex toggle for simplex ADF
                    Rectangle {
                        height: 28
                        width: duplexRow.implicitWidth + 6
                        radius: Math.min(5, theme.radius)
                        color: "#181920"
                        border.color: "#272934"
                        visible: backend.scanSource === "ADF" && backend.hasAdf

                        Row {
                            id: duplexRow
                            anchors.centerIn: parent
                            spacing: 2

                            AppButton {
                                text: qsTr("1-Sided")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: !backend.manualDuplexMode
                                enabled: !backend.busy
                                onClicked: backend.manualDuplexMode = false
                            }
                            AppButton {
                                text: qsTr("2-Sided")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.manualDuplexMode
                                enabled: !backend.busy
                                tooltipText: qsTr("Guided 2-step front and back scanning for single-sided feeders")
                                onClicked: backend.manualDuplexMode = true
                            }
                        }
                    }

                    // Color mode segmented pill
                    Rectangle {
                        height: 28
                        width: modeRow.implicitWidth + 6
                        radius: Math.min(5, theme.radius)
                        color: "#181920"
                        border.color: "#272934"

                        Row {
                            id: modeRow
                            anchors.centerIn: parent
                            spacing: 2

                            AppButton {
                                text: qsTr("Color")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.scanMode === "Color"
                                enabled: !backend.busy && backend.supportsColor
                                onClicked: backend.scanMode = "Color"
                            }
                            AppButton {
                                text: qsTr("Gray")
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.scanMode === "Gray"
                                enabled: !backend.busy && backend.supportsGray
                                onClicked: backend.scanMode = "Gray"
                            }
                        }
                    }

                    AppCombo {
                        id: dpiCombo
                        compact: true
                        width: 96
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

                    AppCombo {
                        id: pageSizeCombo
                        compact: true
                        width: 94
                        enabled: !backend.busy
                        readonly property var sizeKeys: ["Auto", "Letter", "A4", "A5", "Legal"]
                        model: {
                            var _l = translator.language
                            return [qsTr("Auto"), "Letter", "A4", "A5", "Legal"]
                        }
                        function syncIndex() {
                            var idx = sizeKeys.indexOf(backend.pageSize)
                            currentIndex = idx >= 0 ? idx : 0
                        }
                        onModelChanged: syncIndex()
                        Component.onCompleted: syncIndex()
                        Connections {
                            target: backend
                            function onScanParamsChanged() { pageSizeCombo.syncIndex() }
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < sizeKeys.length)
                                backend.pageSize = sizeKeys[idx]
                        }
                    }

                    AppButton {
                        text: qsTr("Scan Backs")
                        variant: "secondary"
                        compact: true
                        visible: backend.pageCount > 0 && backend.hasAdf && !backend.awaitingBackSides
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scanBackSidesAndInterleave()
                    }

                    AppButton {
                        text: qsTr("Combine Sides")
                        variant: "secondary"
                        compact: true
                        active: true
                        visible: backend.canCombineSides && !backend.awaitingBackSides
                        enabled: !backend.busy
                        onClicked: backend.combineSides()
                    }
                }
            }

            // Adaptive workspace
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left + Center region
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 0

                        PageStrip {
                            visible: !win.compactLayout && backend.pageCount > 0
                            horizontal: false
                            Layout.preferredWidth: 184
                            Layout.fillHeight: true
                            onRequestClear: confirmDialog.openForClear()
                        }

                        Rectangle {
                            visible: !win.compactLayout && backend.pageCount > 0
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            color: "#22222b"
                        }

                        PagePreview {
                            id: pagePreview
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            compact: win.compactLayout
                            dropHighlighted: windowDrop.containsDrag
                        }
                    }

                    Rectangle {
                        visible: win.compactLayout && backend.pageCount > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: "#22222b"
                    }

                    PageStrip {
                        visible: win.compactLayout && backend.pageCount > 0
                        horizontal: true
                        Layout.fillWidth: true
                        Layout.preferredHeight: 128
                        onRequestClear: confirmDialog.openForClear()
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: "#22222b"
                }

                ArchivePanel {
                    Layout.preferredWidth: win.compactLayout ? 296 : 332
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
            width: Math.min(parent.width - 32, 400)
            Material.theme: Material.Dark
            Material.background: "#15161d"
            Material.roundedScale: theme.radius
            property string mode: "clear"

            background: Rectangle {
                color: "#15161d"
                border.width: 1
                border.color: "#2b2d3b"
                radius: Math.min(8, theme.radius)
            }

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

            footer: Item {
                implicitHeight: 52
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 8

                    Item { Layout.fillWidth: true }

                    AppButton {
                        text: qsTr("Cancel")
                        variant: "secondary"
                        onClicked: confirmDialog.reject()
                    }
                    AppButton {
                        text: confirmDialog.mode === "quit" ? qsTr("Quit") : qsTr("Clear")
                        variant: "danger"
                        onClicked: confirmDialog.accept()
                    }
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
