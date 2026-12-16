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
    property var pendingBookletHints: null
    readonly property bool compactLayout: width < 1040
    readonly property bool modalDialogOpen: settingsDialog.opened || confirmDialog.opened ||
                                            presetEditorDialog.opened || bookletSplitDialog.opened ||
                                            bookletScanGuideDialog.opened

    Connections {
        target: backend
        function onBookletScanReady() {
            var hints = win.pendingBookletHints
            win.pendingBookletHints = null
            bookletSplitDialog.openForActiveDoc(hints)
        }
        function onBookletScanAborted() {
            win.pendingBookletHints = null
        }
        function onPagesChanged() {
            if (backend.pageCount === 0)
                win.pendingBookletHints = null
        }
        function onBusyChanged() {
            if (backend.busy && scanModesPopup.visible)
                scanModesPopup.close()
        }
    }
    readonly property bool textInputActive: activeFocusItem !== null &&
                                            (activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit)

    function requestQuit() {
        if (backend.hasUnsavedWork) {
            confirmDialog.openForQuit()
        } else {
            Qt.quit()
        }
    }

    function pageSizeDisplayLabel(key) {
        if (key === "Auto") return qsTr("Auto")
        if (key === "Env10") return qsTr("#10 Envelope")
        if (key === "Env9") return qsTr("#9 Envelope")
        if (key === "Env6_75") return qsTr("#6¾ Envelope")
        if (key === "Env6x9") return qsTr("6×9\" Envelope")
        if (key === "DL") return qsTr("DL Envelope")
        if (key === "C5") return qsTr("C5 Envelope")
        if (key === "C6") return qsTr("C6 Envelope")
        return key
    }

    function requestClearWorkspace() {
        if (backend.busy || backend.pageCount <= 0)
            return
        if (backend.hasUnsavedWork)
            confirmDialog.openForClear()
        else
            backend.clearDocument()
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
        enabled: !win.textInputActive && !win.modalDialogOpen
        onActivated: win.helpVisible = !win.helpVisible
    }
    Shortcut {
        sequence: "Q"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible
        onActivated: win.requestQuit()
    }
    Shortcut {
        sequence: "Space"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible
        onActivated: backend.scan()
    }
    Shortcut {
        sequence: "Shift+Space"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible
        onActivated: backend.scanBackSidesAndInterleave()
    }
    Shortcut {
        sequence: "Ctrl+O"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen
        onActivated: backend.openImportDialog()
    }
    Shortcut {
        sequence: "Ctrl+G"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen && !win.helpVisible
        onActivated: backend.autoFillWithAi()
    }
    Shortcut {
        sequence: "Ctrl+Shift+G"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen && !win.helpVisible && backend.pageCount >= 2
        onActivated: backend.autoSplitWithAi()
    }
    Shortcut {
        sequence: "S"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.selectedPageIndex > 0
        onActivated: backend.toggleSplitAtPage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "Ctrl+,"
        context: Qt.ApplicationShortcut
        enabled: !confirmDialog.opened && !presetEditorDialog.opened && !bookletSplitDialog.opened && !bookletScanGuideDialog.opened
        onActivated: settingsDialog.openWithCurrent()
    }
    Shortcut {
        sequence: "Ctrl+Return"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.modalDialogOpen && backend.pageCount > 0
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
        enabled: !backend.busy && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.copyDocumentPdfToClipboard()
    }
    Shortcut {
        sequence: "Ctrl+Shift+S"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.saveDocumentPdfAs()
    }
    Shortcut {
        sequence: "Ctrl+N"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: win.requestClearWorkspace()
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.redo()
    }
    Shortcut {
        sequence: "["
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.rotatePage(backend.selectedPageIndex, -90)
    }
    Shortcut {
        sequence: "]"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.rotatePage(backend.selectedPageIndex, 90)
    }
    Shortcut {
        sequence: "I"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !backend.awaitingBackSides && backend.canCombineSides &&
                 !win.textInputActive && !win.modalDialogOpen && !win.helpVisible
        onActivated: backend.combineSides()
    }
    Shortcut {
        sequence: "D"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: backend.autoDeskewPage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "E"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.toggleEnhanceBar()
    }
    Shortcut {
        sequence: "C"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.toggleCropMode()
    }
    Shortcut {
        sequence: "R"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.toggleRedactMode()
    }
    Shortcut {
        sequence: "M"
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen && !win.helpVisible && backend.canMergeTwoUp
        onActivated: backend.mergeSelectedWithAdjacentTwoUp()
    }
    Shortcut {
        sequences: ["Ctrl+=", "Ctrl++"]
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.zoomIn()
    }
    Shortcut {
        sequence: "Ctrl+-"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.zoomOut()
    }
    Shortcut {
        sequence: "Ctrl+0"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen && !win.helpVisible && backend.pageCount > 0
        onActivated: pagePreview.fitZoom()
    }
    Shortcut {
        sequences: [StandardKey.Delete, "Backspace"]
        context: Qt.ApplicationShortcut
        enabled: !backend.busy && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.deletePage(backend.selectedPageIndex)
    }
    Shortcut {
        sequence: "Up"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.selectPage(backend.selectedPageIndex - 1)
    }
    Shortcut {
        sequence: "Down"
        context: Qt.ApplicationShortcut
        enabled: !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.selectPage(backend.selectedPageIndex + 1)
    }
    Shortcut {
        sequence: "Left"
        context: Qt.ApplicationShortcut
        enabled: win.compactLayout && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.selectPage(backend.selectedPageIndex - 1)
    }
    Shortcut {
        sequence: "Right"
        context: Qt.ApplicationShortcut
        enabled: win.compactLayout && !win.textInputActive && !win.modalDialogOpen
        onActivated: backend.selectPage(backend.selectedPageIndex + 1)
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        context: Qt.ApplicationShortcut
        enabled: (pagePreview.cropMode || pagePreview.redactMode) && !win.textInputActive && !win.modalDialogOpen && !win.helpVisible
        onActivated: {
            pagePreview.cropMode = false
            pagePreview.redactMode = false
        }
    }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        enabled: !win.modalDialogOpen
        onActivated: {
            if (win.helpVisible) {
                win.helpVisible = false
            } else if (scanModesPopup.visible || profilePopup.visible || processPopup.visible) {
                scanModesPopup.close()
                profilePopup.close()
                processPopup.close()
            } else if (pagePreview.closeOpenPopups() || archivePanel.closeOpenPopups() ||
                       pageStripV.closeOpenPopups() || pageStripH.closeOpenPopups()) {
                return
            } else if (pagePreview.cropMode) {
                pagePreview.cropMode = false
            } else if (pagePreview.redactMode) {
                pagePreview.redactMode = false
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
                        visible: backend.scanning
                        text: qsTr("Cancel")
                        variant: "danger"
                        enabled: true
                        onClicked: backend.cancelOperation()
                    }

                    Item {
                        id: scanSplitWrapper
                        visible: !backend.scanning
                        implicitWidth: scanSplitGroup.implicitWidth
                        implicitHeight: 34

                        Rectangle {
                            id: scanSplitGroup
                            objectName: "scanSplitGroup"
                            anchors.fill: parent
                            implicitWidth: scanSplitRow.implicitWidth
                            implicitHeight: 34
                            readonly property bool canTrigger: !backend.busy && backend.scanners.length > 0
                            radius: Math.min(5, theme.radius)
                            clip: true
                            color: canTrigger ? theme.accent : "#1b1c23"
                            border.width: canTrigger ? 0 : 1
                            border.color: "#242530"

                            Row {
                                id: scanSplitRow
                                anchors.fill: parent
                                spacing: 0

                                AbstractButton {
                                    id: scanPrimaryBtn
                                    objectName: "scanPrimaryBtn"
                                    height: 34
                                    implicitWidth: scanPrimaryRow.implicitWidth + leftPadding + rightPadding
                                    leftPadding: 12
                                    rightPadding: 10
                                    topPadding: 0
                                    bottomPadding: 0
                                    hoverEnabled: true
                                    enabled: !backend.busy && backend.scanners.length > 0

                                    ToolTip.visible: hovered && !scanModesPopup.visible
                                    ToolTip.delay: 450
                                    ToolTip.text: backend.awaitingBackSides
                                                  ? qsTr("Scan back sides and interleave (Space)")
                                                  : qsTr("Scan pages (Space)")

                                    onClicked: {
                                        if (scanModesPopup.visible)
                                            scanModesPopup.close()
                                        backend.scan()
                                    }

                                    background: Rectangle {
                                        color: !scanPrimaryBtn.enabled
                                               ? "transparent"
                                               : (scanPrimaryBtn.down
                                                  ? Qt.darker(theme.accent, 1.15)
                                                  : (scanPrimaryBtn.hovered ? Qt.lighter(theme.accent, 1.07) : "transparent"))
                                    }

                                    contentItem: Item {
                                        implicitWidth: scanPrimaryRow.implicitWidth
                                        implicitHeight: scanPrimaryRow.implicitHeight

                                        Row {
                                            id: scanPrimaryRow
                                            anchors.centerIn: parent
                                            spacing: 6

                                            Label {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: backend.awaitingBackSides ? qsTr("Scan Backs") : qsTr("Scan")
                                                font.pixelSize: 13
                                                font.weight: Font.DemiBold
                                                color: scanPrimaryBtn.enabled ? theme.accentForeground : "#636572"
                                            }

                                            Label {
                                                anchors.verticalCenter: parent.verticalCenter
                                                visible: !win.compactLayout
                                                text: "Space"
                                                font.pixelSize: 10
                                                font.family: "monospace"
                                                color: !scanPrimaryBtn.enabled
                                                       ? "#4e505e"
                                                       : (theme.accentForeground === "black" ? "#80000000" : "#b3ffffff")
                                            }
                                        }
                                    }
                                }

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 1
                                    height: 20
                                    color: !scanSplitGroup.canTrigger
                                           ? "#2d2f3c"
                                           : (theme.accentForeground === "black" ? "#33000000" : "#40ffffff")
                                }

                                AbstractButton {
                                    id: scanModesBtn
                                    objectName: "scanModesBtn"
                                    width: 28
                                    height: 34
                                    hoverEnabled: true
                                    enabled: !backend.busy && backend.scanners.length > 0

                                    ToolTip.visible: hovered && !scanModesPopup.visible
                                    ToolTip.delay: 450
                                    ToolTip.text: qsTr("More scan modes (Booklet, Back Sides)")

                                    onClicked: {
                                        if (profilePopup.visible)
                                            profilePopup.close()
                                        if (processPopup.visible)
                                            processPopup.close()
                                        scanModesPopup.visible ? scanModesPopup.close() : scanModesPopup.open()
                                    }

                                    background: Rectangle {
                                        color: !scanModesBtn.enabled
                                               ? "transparent"
                                               : (scanModesBtn.down || scanModesPopup.visible
                                                  ? Qt.darker(theme.accent, 1.15)
                                                  : (scanModesBtn.hovered ? Qt.lighter(theme.accent, 1.07) : "transparent"))
                                    }

                                    contentItem: Label {
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        text: "▾"
                                        font.pixelSize: 11
                                        color: scanModesBtn.enabled ? theme.accentForeground : "#636572"
                                    }
                                }
                            }
                        }

                        Popup {
                            id: scanModesPopup
                            objectName: "scanModesPopup"
                            y: scanSplitWrapper.height + 4
                            width: Math.min(312, Math.max(264, win.width - 24))
                            padding: 6
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                            onAboutToShow: {
                                var pos = scanSplitWrapper.mapToItem(win.contentItem, 0, 0)
                                var desiredX = (Qt.application.layoutDirection === Qt.RightToLeft)
                                               ? 0
                                               : (scanSplitWrapper.width - width)
                                if (pos.x + desiredX + width > win.width - 8)
                                    desiredX = win.width - 8 - pos.x - width
                                if (pos.x + desiredX < 8)
                                    desiredX = 8 - pos.x
                                x = desiredX
                            }

                            background: Rectangle {
                                color: "#181922"
                                border.width: 1
                                border.color: "#323444"
                                radius: Math.min(6, theme.radius)
                            }

                            contentItem: ColumnLayout {
                                spacing: 4

                                ItemDelegate {
                                    id: scanBookletItem
                                    objectName: "scanBookletMenuItem"
                                    Layout.fillWidth: true
                                    implicitHeight: scanBookletCol.implicitHeight + 12
                                    leftPadding: 10
                                    rightPadding: 10
                                    topPadding: 6
                                    bottomPadding: 6
                                    hoverEnabled: true
                                    enabled: !backend.busy && backend.scanners.length > 0 && !backend.awaitingBackSides

                                    background: Rectangle {
                                        radius: Math.min(4, theme.radius)
                                        color: (scanBookletItem.enabled && scanBookletItem.hovered) ? "#242736" : "transparent"
                                    }

                                    contentItem: ColumnLayout {
                                        id: scanBookletCol
                                        spacing: 2

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Scan Booklet...")
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            color: !scanBookletItem.enabled ? "#5d606e" : (scanBookletItem.hovered ? "#ffffff" : "#ececf2")
                                            elide: Text.ElideRight
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Guided saddle-stitch scan & automatic page split")
                                            font.pixelSize: 10
                                            color: !scanBookletItem.enabled ? "#4a4d5a" : "#82869a"
                                            wrapMode: Text.WordWrap
                                        }
                                    }

                                    onClicked: {
                                        scanModesPopup.close()
                                        bookletScanGuideDialog.open()
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 1
                                    color: "#252734"
                                }

                                ItemDelegate {
                                    id: scanBackSidesItem
                                    objectName: "scanBackSidesMenuItem"
                                    Layout.fillWidth: true
                                    implicitHeight: scanBackSidesCol.implicitHeight + 12
                                    leftPadding: 10
                                    rightPadding: 10
                                    topPadding: 6
                                    bottomPadding: 6
                                    hoverEnabled: true
                                    enabled: !backend.busy && backend.scanners.length > 0 && backend.hasAdf && backend.pageCount > 0

                                    background: Rectangle {
                                        radius: Math.min(4, theme.radius)
                                        color: (scanBackSidesItem.enabled && scanBackSidesItem.hovered) ? "#242736" : "transparent"
                                    }

                                    contentItem: ColumnLayout {
                                        id: scanBackSidesCol
                                        spacing: 2

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Label {
                                                Layout.fillWidth: true
                                                text: qsTr("Scan Back Sides")
                                                font.pixelSize: 12
                                                font.weight: Font.Medium
                                                color: !scanBackSidesItem.enabled ? "#5d606e" : (scanBackSidesItem.hovered ? "#ffffff" : "#ececf2")
                                                elide: Text.ElideRight
                                            }

                                            Label {
                                                text: "Shift+Space"
                                                font.pixelSize: 10
                                                font.family: "monospace"
                                                color: !scanBackSidesItem.enabled ? "#4a4d5a" : "#7f8294"
                                            }
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Feed flipped stack to interleave back pages")
                                            font.pixelSize: 10
                                            color: !scanBackSidesItem.enabled ? "#4a4d5a" : "#82869a"
                                            wrapMode: Text.WordWrap
                                        }
                                    }

                                    onClicked: {
                                        scanModesPopup.close()
                                        backend.scanBackSidesAndInterleave()
                                    }
                                }
                            }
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

                    // Scan profiles selector (orthogonal content-type pipelines + transparent summary popup)
                    AbstractButton {
                        id: profileTrigger
                        objectName: "profileCombo"
                        width: 148
                        height: 28
                        hoverEnabled: true
                        leftPadding: 10
                        rightPadding: 8
                        topPadding: 0
                        bottomPadding: 0
                        enabled: !backend.busy

                        ToolTip.visible: hovered && !profilePopup.visible
                        ToolTip.delay: 450
                        ToolTip.text: currentPipelineTooltip()

                        function enhanceLabel(mode) {
                            if (mode === "document")
                                return qsTr("Whiten")
                            if (mode === "bw")
                                return qsTr("Crisp B&W")
                            return qsTr("Original")
                        }

                        function activeProfileLabel() {
                            var _l = translator.language
                            var activeId = backend.activeScanProfileId
                            if (activeId.length === 0)
                                return qsTr("Custom")
                            var list = backend.scanProfiles
                            for (var i = 0; i < list.length; ++i) {
                                if (list[i].id === activeId)
                                    return list[i].builtIn ? qsTr(list[i].name) : list[i].name
                            }
                            return qsTr("Custom")
                        }

                        function collectProfileParts(p, verbose) {
                            var _l = translator.language
                            var parts = []
                            if (!p)
                                return parts
                            if (p.scanSource && p.scanSource.length > 0)
                                parts.push(p.scanSource === "Flatbed" ? qsTr("Flatbed") : qsTr("ADF"))
                            if (p.duplexMode !== undefined && p.duplexMode >= 0)
                                parts.push(p.duplexMode > 0 ? qsTr("2-Sided") : qsTr("1-Sided"))
                            if (p.scanMode && p.scanMode.length > 0)
                                parts.push(p.scanMode === "Gray" ? qsTr("Gray") : qsTr("Color"))
                            if (p.scanDpi && p.scanDpi > 0)
                                parts.push(p.scanDpi + " DPI")
                            if (p.pageSize && p.pageSize.length > 0 && (verbose || p.pageSize !== "Auto" || !p.builtIn))
                                parts.push(win.pageSizeDisplayLabel(p.pageSize))
                            if (p.enhanceMode && p.enhanceMode.length > 0)
                                parts.push(enhanceLabel(p.enhanceMode))

                            var ac = (p.autoCrop !== undefined) ? Number(p.autoCrop) : -1
                            var ad = (p.autoDeskew !== undefined) ? Number(p.autoDeskew) : -1
                            var sb = (p.skipBlankPages !== undefined) ? Number(p.skipBlankPages) : -1

                            if (ac === 1)
                                parts.push(qsTr("Auto-Crop"))
                            else if (verbose && ac === 0)
                                parts.push(qsTr("Auto-Crop: Off"))

                            if (ad === 1)
                                parts.push(qsTr("Deskew"))
                            else if (verbose && ad === 0)
                                parts.push(qsTr("Deskew: Off"))

                            if (sb === 1)
                                parts.push(qsTr("Skip Blanks"))
                            else if (verbose && sb === 0)
                                parts.push(qsTr("Skip Blanks: Off"))

                            if (!verbose && parts.length === 0) {
                                if (ac === 0) parts.push(qsTr("No Auto-Crop"))
                                if (ad === 0) parts.push(qsTr("No Deskew"))
                                if (sb === 0) parts.push(qsTr("Keep Blanks"))
                            }
                            return parts
                        }

                        function profileSummary(p) {
                            return collectProfileParts(p, false).join(" · ")
                        }

                        function profileVerboseSummary(p) {
                            return collectProfileParts(p, true).join(" · ")
                        }

                        function currentPipelineTooltip() {
                            var _l = translator.language
                            var parts = [enhanceLabel(backend.defaultEnhanceMode)]
                            if (backend.autoCrop)
                                parts.push(qsTr("Auto-Crop"))
                            if (backend.autoDeskew)
                                parts.push(qsTr("Deskew"))
                            if (backend.skipBlankPages)
                                parts.push(qsTr("Skip Blanks"))
                            return activeProfileLabel() + " · " + parts.join(" · ")
                        }

                        onClicked: {
                            if (processPopup.visible)
                                processPopup.close()
                            if (scanModesPopup.visible)
                                scanModesPopup.close()
                            profilePopup.visible ? profilePopup.close() : profilePopup.open()
                        }

                        background: Rectangle {
                            radius: Math.min(5, theme.radius)
                            color: profileTrigger.enabled ? (profileTrigger.hovered ? "#20222d" : "#191a22") : "#14151b"
                            border.width: 1
                            border.color: (profileTrigger.activeFocus || profileTrigger.pressed || profilePopup.visible)
                                          ? theme.accent
                                          : (profileTrigger.hovered ? "#3a3d4e" : "#2b2d39")
                        }

                        contentItem: RowLayout {
                            spacing: 4

                            Label {
                                Layout.fillWidth: true
                                text: profileTrigger.activeProfileLabel()
                                font.pixelSize: 12
                                color: profileTrigger.enabled ? "#ececf2" : "#6d6f7b"
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }

                            Label {
                                text: "▾"
                                font.pixelSize: 11
                                color: profileTrigger.enabled ? "#9a9ca8" : "#555763"
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        Popup {
                            id: profilePopup
                            objectName: "profilePopup"
                            y: profileTrigger.height + 4
                            width: Math.min(340, Math.max(268, win.width - 24))
                            padding: 6
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                            onAboutToShow: {
                                var pos = profileTrigger.mapToItem(win.contentItem, 0, 0)
                                var desiredX = 0
                                if (pos.x + width > win.width - 8)
                                    desiredX = win.width - 8 - pos.x - width
                                if (pos.x + desiredX < 8)
                                    desiredX = 8 - pos.x
                                x = desiredX
                            }

                            background: Rectangle {
                                color: "#181922"
                                border.width: 1
                                border.color: "#323444"
                                radius: Math.min(6, theme.radius)
                            }

                            contentItem: ColumnLayout {
                                spacing: 4

                                Flickable {
                                    id: profilesFlick
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: Math.min(280, profilesCol.implicitHeight)
                                    clip: true
                                    contentWidth: width
                                    contentHeight: profilesCol.implicitHeight
                                    boundsBehavior: Flickable.StopAtBounds

                                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                                    ColumnLayout {
                                        id: profilesCol
                                        width: profilesFlick.width
                                        spacing: 2

                                        Repeater {
                                            model: profilePopup.visible ? backend.scanProfiles : []

                                            delegate: Rectangle {
                                                id: profRow
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 44
                                                radius: Math.min(4, theme.radius)
                                                readonly property bool isCur: Boolean(modelData && backend.activeScanProfileId === modelData.id)
                                                color: isCur
                                                       ? "#1e2436"
                                                       : (profRowMouse.containsMouse ? "#232533" : "transparent")

                                                ToolTip.visible: profRowMouse.containsMouse && Boolean(modelData)
                                                ToolTip.delay: 450
                                                ToolTip.text: modelData ? profileTrigger.profileVerboseSummary(modelData) : ""

                                                Rectangle {
                                                    visible: profRow.isCur
                                                    anchors.left: parent.left
                                                    anchors.top: parent.top
                                                    anchors.bottom: parent.bottom
                                                    anchors.topMargin: 6
                                                    anchors.bottomMargin: 6
                                                    width: 2
                                                    radius: 1
                                                    color: theme.accent
                                                }

                                                MouseArea {
                                                    id: profRowMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: {
                                                        if (modelData)
                                                            backend.applyScanProfile(modelData.id)
                                                        profilePopup.close()
                                                    }
                                                }

                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 10
                                                    anchors.rightMargin: 6
                                                    spacing: 6

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 1

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: {
                                                                var _l = translator.language
                                                                if (!modelData)
                                                                    return ""
                                                                return modelData.builtIn ? qsTr(modelData.name) : modelData.name
                                                            }
                                                            font.pixelSize: 12
                                                            font.weight: profRow.isCur ? Font.DemiBold : Font.Medium
                                                            color: profRow.isCur ? "#ffffff" : "#ececf2"
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: modelData ? profileTrigger.profileSummary(modelData) : ""
                                                            font.pixelSize: 10
                                                            color: "#848696"
                                                            elide: Text.ElideRight
                                                        }
                                                    }

                                                    Row {
                                                        spacing: 2

                                                        AppButton {
                                                            visible: Boolean(modelData && modelData.builtIn)
                                                            text: "⧉"
                                                            variant: "ghost"
                                                            compact: true
                                                            iconOnly: true
                                                            tooltipText: qsTr("Duplicate as custom preset")
                                                            onClicked: {
                                                                if (modelData) {
                                                                    var copyTarget = modelData
                                                                    profilePopup.close()
                                                                    presetEditorDialog.openDuplicate(copyTarget)
                                                                }
                                                            }
                                                        }

                                                        AppButton {
                                                            visible: Boolean(modelData && !modelData.builtIn)
                                                            text: "✎"
                                                            variant: "ghost"
                                                            compact: true
                                                            iconOnly: true
                                                            tooltipText: qsTr("Edit custom scan preset")
                                                            onClicked: {
                                                                if (modelData) {
                                                                    var editTarget = modelData
                                                                    profilePopup.close()
                                                                    presetEditorDialog.openEdit(editTarget)
                                                                }
                                                            }
                                                        }

                                                        AppButton {
                                                            visible: Boolean(modelData && !modelData.builtIn)
                                                            text: "✕"
                                                            variant: "ghost-danger"
                                                            compact: true
                                                            iconOnly: true
                                                            tooltipText: qsTr("Delete custom scan preset")
                                                            onClicked: {
                                                                if (modelData)
                                                                    backend.deleteScanProfile(modelData.id)
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.topMargin: 2
                                    Layout.bottomMargin: 2
                                    height: 1
                                    color: "#252734"
                                }

                                AppButton {
                                    Layout.fillWidth: true
                                    text: qsTr("+ New Preset...")
                                    variant: "ghost"
                                    compact: true
                                    onClicked: {
                                        profilePopup.close()
                                        presetEditorDialog.openNew(false)
                                    }
                                }
                            }
                        }
                    }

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
                                text: {
                                    var _l = translator.language
                                    return backend.hasHardwareDuplex ? qsTr("2-Sided (Auto)") : qsTr("2-Sided")
                                }
                                variant: "segment"
                                compact: true
                                implicitHeight: 22
                                active: backend.manualDuplexMode
                                enabled: !backend.busy
                                tooltipText: backend.hasHardwareDuplex
                                             ? qsTr("Scan both sides automatically in one pass using hardware duplex")
                                             : qsTr("Guided 2-step front and back scanning for single-sided feeders")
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
                        objectName: "pageSizeCombo"
                        compact: true
                        width: 126
                        popupMinWidth: 190
                        enabled: !backend.busy
                        readonly property var sizeKeys: ["Auto", "Letter", "Legal", "A4", "A5", "A6", "B5", "A3", "Env10", "Env9", "Env6_75", "Env6x9", "DL", "C5", "C6"]
                        model: {
                            var _l = translator.language
                            var out = []
                            for (var i = 0; i < sizeKeys.length; ++i)
                                out.push(win.pageSizeDisplayLabel(sizeKeys[i]))
                            return out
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

                    // Pre-scan Auto-Processing quick trigger & popover
                    AbstractButton {
                        id: processTrigger
                        objectName: "processTrigger"
                        height: 28
                        width: Math.min(208, Math.max(114, processTriggerRow.implicitWidth + 18))
                        hoverEnabled: true
                        leftPadding: 9
                        rightPadding: 9
                        topPadding: 0
                        bottomPadding: 0
                        enabled: !backend.busy

                        readonly property bool anyProcessActive:
                            backend.defaultEnhanceMode !== "none" ||
                            backend.autoCrop ||
                            backend.autoDeskew ||
                            backend.skipBlankPages

                        function activeProcessTokens() {
                            var _l = translator.language
                            var list = []
                            if (backend.defaultEnhanceMode === "document")
                                list.push(qsTr("Whiten"))
                            else if (backend.defaultEnhanceMode === "bw")
                                list.push(qsTr("Crisp B&W"))
                            if (backend.autoCrop)
                                list.push(qsTr("Auto-Crop"))
                            if (backend.autoDeskew)
                                list.push(qsTr("Deskew"))
                            if (backend.skipBlankPages)
                                list.push(qsTr("Skip Blanks"))
                            return list
                        }

                        function summaryBadgeText() {
                            var _l = translator.language
                            var tokens = activeProcessTokens()
                            if (tokens.length === 0)
                                return qsTr("Process: Off")
                            if (tokens.length <= 2)
                                return tokens.join(" · ")
                            return tokens[0] + " · " + tokens[1] + " · +" + (tokens.length - 2)
                        }

                        ToolTip.visible: hovered && !processPopup.visible
                        ToolTip.delay: 450
                        ToolTip.text: {
                            var _l = translator.language
                            var tokens = activeProcessTokens()
                            return tokens.length > 0 ? tokens.join(" · ") : qsTr("No automatic post-processing")
                        }

                        onClicked: {
                            if (profilePopup.visible)
                                profilePopup.close()
                            if (scanModesPopup.visible)
                                scanModesPopup.close()
                            processPopup.visible ? processPopup.close() : processPopup.open()
                        }

                        background: Rectangle {
                            radius: Math.min(5, theme.radius)
                            color: processTrigger.enabled
                                   ? (processTrigger.hovered ? "#20222d" : "#191a22")
                                   : "#14151b"
                            border.width: 1
                            border.color: (processTrigger.activeFocus || processTrigger.pressed || processPopup.visible)
                                          ? theme.accent
                                          : (processTrigger.hovered ? "#3a3d4e" : "#2b2d39")
                        }

                        contentItem: RowLayout {
                            id: processTriggerRow
                            spacing: 6

                            Rectangle {
                                width: 6
                                height: 6
                                radius: 3
                                color: processTrigger.anyProcessActive ? theme.accent : "#4b4e60"
                            }

                            Label {
                                Layout.fillWidth: true
                                text: processTrigger.summaryBadgeText()
                                font.pixelSize: 12
                                color: !processTrigger.enabled
                                       ? "#6d6f7b"
                                       : (processTrigger.anyProcessActive ? "#ececf2" : "#9a9ca8")
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }

                            Label {
                                text: "▾"
                                font.pixelSize: 11
                                color: processTrigger.enabled ? "#9a9ca8" : "#555763"
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        Popup {
                            id: processPopup
                            objectName: "processPopup"
                            y: processTrigger.height + 4
                            width: Math.min(320, Math.max(276, win.width - 24))
                            padding: 12
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                            onAboutToShow: {
                                var pos = processTrigger.mapToItem(win.contentItem, 0, 0)
                                var desiredX = 0
                                if (pos.x + width > win.width - 8)
                                    desiredX = win.width - 8 - pos.x - width
                                if (pos.x + desiredX < 8)
                                    desiredX = 8 - pos.x
                                x = desiredX
                            }

                            background: Rectangle {
                                color: "#181922"
                                border.width: 1
                                border.color: "#323444"
                                radius: Math.min(6, theme.radius)
                            }

                            contentItem: ColumnLayout {
                                spacing: 10

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Auto-Process on Scan")
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                        color: "#f2f2f6"
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Applied automatically to newly scanned pages.")
                                        font.pixelSize: 11
                                        color: "#8b8d9c"
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 5

                                    Label {
                                        text: qsTr("Tone Enhancement")
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                        color: "#8c8e9b"
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        height: 28
                                        radius: Math.min(5, theme.radius)
                                        color: "#111218"
                                        border.width: 1
                                        border.color: "#272934"

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.margins: 2
                                            spacing: 2

                                            Repeater {
                                                model: {
                                                    var _l = translator.language
                                                    return [
                                                        { label: qsTr("Original"), mode: "none" },
                                                        { label: qsTr("Whiten"), mode: "document" },
                                                        { label: qsTr("Crisp B&W"), mode: "bw" }
                                                    ]
                                                }
                                                delegate: AppButton {
                                                    Layout.fillWidth: true
                                                    implicitHeight: 22
                                                    text: modelData.label
                                                    variant: "segment"
                                                    compact: true
                                                    active: backend.defaultEnhanceMode === modelData.mode
                                                    onClicked: backend.defaultEnhanceMode = modelData.mode
                                                }
                                            }
                                        }
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: {
                                            var _l = translator.language
                                            if (backend.defaultEnhanceMode === "document")
                                                return qsTr("Removes gray or yellowed paper tint while keeping colored stamps and signatures.")
                                            if (backend.defaultEnhanceMode === "bw")
                                                return qsTr("Converts pages into high-contrast black and white for crisp text documents.")
                                            return qsTr("Keeps original scanned colors and tones without altering brightness.")
                                        }
                                        font.pixelSize: 10
                                        color: "#7f8191"
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 1
                                    color: "#252734"
                                }

                                Repeater {
                                    model: {
                                        var _l = translator.language
                                        return [
                                            {
                                                title: qsTr("Auto-Crop"),
                                                desc: qsTr("Trim dark lid or flatbed borders automatically"),
                                                checked: backend.autoCrop,
                                                key: "autoCrop"
                                            },
                                            {
                                                title: qsTr("Auto-Deskew"),
                                                desc: qsTr("Straighten slightly tilted pages automatically"),
                                                checked: backend.autoDeskew,
                                                key: "autoDeskew"
                                            },
                                            {
                                                title: qsTr("Skip Blank Pages"),
                                                desc: qsTr("Drop empty backsides from duplex/feeder scans"),
                                                checked: backend.skipBlankPages,
                                                key: "skipBlankPages"
                                            }
                                        ]
                                    }

                                    delegate: RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 10

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 1

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.title
                                                font.pixelSize: 12
                                                font.weight: Font.Medium
                                                color: "#e6e7ef"
                                                elide: Text.ElideRight
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.desc
                                                font.pixelSize: 10
                                                color: "#808292"
                                                wrapMode: Text.WordWrap
                                            }
                                        }

                                        AppSwitch {
                                            checked: modelData.checked
                                            onToggled: {
                                                if (modelData.key === "autoCrop")
                                                    backend.autoCrop = checked
                                                else if (modelData.key === "autoDeskew")
                                                    backend.autoDeskew = checked
                                                else
                                                    backend.skipBlankPages = checked
                                            }
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 1
                                    color: "#252734"
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    AppButton {
                                        text: qsTr("Turn All Off")
                                        variant: "ghost"
                                        compact: true
                                        enabled: processTrigger.anyProcessActive
                                        onClicked: {
                                            backend.defaultEnhanceMode = "none"
                                            backend.autoCrop = false
                                            backend.autoDeskew = false
                                            backend.skipBlankPages = false
                                        }
                                    }

                                    Item { Layout.fillWidth: true }

                                    AppButton {
                                        text: qsTr("Save as Preset...")
                                        variant: "secondary"
                                        compact: true
                                        onClicked: {
                                            processPopup.close()
                                            presetEditorDialog.openNew(true)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Unsaved draft crash recovery banner
            Rectangle {
                objectName: "recoveryBanner"
                Layout.fillWidth: true
                visible: backend.hasRecoverableSession
                Layout.preferredHeight: recoveryRow.implicitHeight + 14
                color: "#161926"

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 3
                    color: theme.accent
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: "#2b3048"
                }

                RowLayout {
                    id: recoveryRow
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 12
                    anchors.topMargin: 7
                    anchors.bottomMargin: 7
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        color: "#e6e8f2"
                        text: {
                            var _l = translator.language
                            var base = qsTr("Recovered unsaved session (%n page(s))", "", backend.recoverablePageCount)
                            return backend.recoverableTimestamp.length >= 16
                                   ? base + " · " + backend.recoverableTimestamp.slice(0, 16).replace("T", " ")
                                   : base
                        }
                    }

                    AppButton {
                        text: qsTr("Restore")
                        variant: "primary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.restoreRecoverableSession()
                    }

                    AppButton {
                        text: qsTr("Discard")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.discardRecoverableSession()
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
                            id: pageStripV
                            visible: !win.compactLayout && backend.pageCount > 0
                            horizontal: false
                            Layout.preferredWidth: 184
                            Layout.fillHeight: true
                            onRequestClear: win.requestClearWorkspace()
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
                            onOpenBookletDialogRequested: bookletSplitDialog.openForActiveDoc(null)
                        }
                    }

                    Rectangle {
                        visible: win.compactLayout && backend.pageCount > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: "#22222b"
                    }

                    PageStrip {
                        id: pageStripH
                        visible: win.compactLayout && backend.pageCount > 0
                        horizontal: true
                        Layout.fillWidth: true
                        Layout.preferredHeight: 128
                        onRequestClear: win.requestClearWorkspace()
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: "#22222b"
                }

                ArchivePanel {
                    id: archivePanel
                    Layout.preferredWidth: win.compactLayout ? 296 : 332
                    Layout.fillHeight: true
                    onOpenSettingsRequested: settingsDialog.openWithCurrent()
                    onRequestOverwriteOriginal: confirmDialog.openForOverwrite()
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

            function openForOverwrite() {
                mode = "overwrite"
                title = qsTr("Overwrite original PDF?")
                open()
            }

            contentItem: Label {
                text: confirmDialog.mode === "quit"
                      ? qsTr("You have %n page(s) that have not been archived yet.", "", backend.pageCount)
                      : (confirmDialog.mode === "overwrite"
                             ? qsTr("Replace \"%1\" on disk with the edited %n page(s)?", "", backend.pageCount)
                                   .arg(backend.editableSourcePdfName)
                             : qsTr("This removes all %n page(s) from the current workspace.", "", backend.pageCount))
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
                        text: confirmDialog.mode === "quit"
                              ? qsTr("Quit")
                              : (confirmDialog.mode === "overwrite" ? qsTr("Overwrite") : qsTr("Clear"))
                        variant: "danger"
                        onClicked: confirmDialog.accept()
                    }
                }
            }

            onAccepted: {
                if (mode === "quit") {
                    backend.discardUnsavedSession()
                    win.forceClose = true
                    Qt.quit()
                } else if (mode === "overwrite") {
                    backend.overwriteSourcePdf()
                } else {
                    backend.clearDocument()
                }
            }
        }

        PresetEditorDialog {
            id: presetEditorDialog
        }

        BookletScanGuideDialog {
            id: bookletScanGuideDialog
            onStartScanRequested: function(outerFirst, feedOrientation) {
                win.pendingBookletHints = {
                    outerFirst: outerFirst,
                    feedOrientation: feedOrientation
                }
                backend.startBookletScan()
            }
            onImportRequested: backend.openImportDialog()
        }

        BookletSplitDialog {
            id: bookletSplitDialog
        }
    }
}
