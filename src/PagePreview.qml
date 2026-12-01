import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: stage
    color: "#0b0b0e"

    property bool compact: false
    property bool dropHighlighted: false
    property bool enhanceBarOpen: false
    property bool cropMode: false
    property string cropPreset: "free"
    property real draftX: 0.0
    property real draftY: 0.0
    property real draftW: 1.0
    property real draftH: 1.0

    readonly property var cropPresetDefs: [
        { key: "free",     wMm: 0,     hMm: 0 },
        { key: "env10",    wMm: 241.3, hMm: 104.8 },
        { key: "dl",       wMm: 220.0, hMm: 110.0 },
        { key: "check",    wMm: 152.4, hMm: 69.9 },
        { key: "photo4x6", wMm: 152.4, hMm: 101.6 },
        { key: "a5",       wMm: 148.0, hMm: 210.0 },
        { key: "custom",   wMm: 0,     hMm: 0 }
    ]

    function cropWidthMm() {
        return draftW * backend.selectedPageWidthMm
    }

    function cropHeightMm() {
        return draftH * backend.selectedPageHeightMm
    }

    function formatDimValue(mmVal) {
        if (backend.cropUnit === "in")
            return (mmVal / 25.4).toFixed(2)
        return mmVal.toFixed(1)
    }

    function formatDimLabel() {
        if (backend.cropUnit === "in")
            return (cropWidthMm() / 25.4).toFixed(2) + " × " + (cropHeightMm() / 25.4).toFixed(2) + " in"
        return Math.round(cropWidthMm()) + " × " + Math.round(cropHeightMm()) + " mm"
    }

    function syncDimInputs() {
        if (cropWidthInput && !cropWidthInput.activeFocus)
            cropWidthInput.text = formatDimValue(cropWidthMm())
        if (cropHeightInput && !cropHeightInput.activeFocus)
            cropHeightInput.text = formatDimValue(cropHeightMm())
    }

    function syncDraftFromBackend() {
        var r = backend.selectedPageCropRect
        draftX = r.x
        draftY = r.y
        draftW = r.width
        draftH = r.height
        if (!backend.selectedPageHasCrop && cropPreset !== "custom")
            cropPreset = "free"
        syncDimInputs()
    }

    function applyPhysicalDimensions(wMm, hMm, allowAutoRotatePreset) {
        if (backend.selectedPageIndex < 0)
            return
        var pageW = Math.max(1.0, backend.selectedPageWidthMm)
        var pageH = Math.max(1.0, backend.selectedPageHeightMm)
        var targetW = wMm
        var targetH = hMm
        if (allowAutoRotatePreset && (targetW > pageW || targetH > pageH) &&
                targetH <= pageW && targetW <= pageH) {
            targetW = hMm
            targetH = wMm
        }
        var nw = Math.min(1.0, Math.max(0.03, targetW / pageW))
        var nh = Math.min(1.0, Math.max(0.03, targetH / pageH))
        var cx = draftX + draftW * 0.5
        var cy = draftY + draftH * 0.5
        draftX = Math.max(0.0, Math.min(1.0 - nw, cx - nw * 0.5))
        draftY = Math.max(0.0, Math.min(1.0 - nh, cy - nh * 0.5))
        draftW = nw
        draftH = nh
        syncDimInputs()
        backend.setPageCropRect(backend.selectedPageIndex, draftX, draftY, draftW, draftH)
    }

    function swapDraftDimensions() {
        var curW = cropWidthMm()
        var curH = cropHeightMm()
        if (cropPreset === "free")
            cropPreset = "custom"
        applyPhysicalDimensions(curH, curW, false)
    }

    function applyManualDimInputs() {
        var wRaw = parseFloat(cropWidthInput.text.replace(",", "."))
        var hRaw = parseFloat(cropHeightInput.text.replace(",", "."))
        if (!isFinite(wRaw) || !isFinite(hRaw) || wRaw <= 0 || hRaw <= 0) {
            syncDimInputs()
            return
        }
        var factor = (backend.cropUnit === "in") ? 25.4 : 1.0
        var wMm = wRaw * factor
        var hMm = hRaw * factor
        if (Math.abs(wMm - cropWidthMm()) < 0.2 && Math.abs(hMm - cropHeightMm()) < 0.2) {
            syncDimInputs()
            return
        }
        cropPreset = "custom"
        applyPhysicalDimensions(wMm, hMm, false)
    }

    function toggleEnhanceBar() {
        if (backend.pageCount > 0) {
            enhanceBarOpen = !enhanceBarOpen
            if (enhanceBarOpen)
                cropMode = false
        }
    }

    function toggleCropMode() {
        if (backend.pageCount > 0) {
            cropMode = !cropMode
            if (cropMode) {
                enhanceBarOpen = false
                syncDraftFromBackend()
            }
        }
    }

    Connections {
        target: backend
        function onSelectedPageChanged() {
            if (backend.pageCount === 0) {
                stage.cropMode = false
                stage.enhanceBarOpen = false
                return
            }
            if (stage.cropMode && !cropDragArea.pressed)
                stage.syncDraftFromBackend()
        }
        function onPagesChanged() {
            if (backend.pageCount === 0) {
                stage.cropMode = false
                stage.enhanceBarOpen = false
            }
        }
        function onSettingsChanged() {
            if (stage.cropMode)
                stage.syncDimInputs()
        }
    }

    // Center preview when pages exist
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: backend.pageCount > 0

        // Preview toolbar
        Rectangle {
            Layout.fillWidth: true
            height: 40
            color: "#121216"

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                Label {
                    text: {
                        var _l = translator.language
                        return qsTr("Page %1 of %2")
                            .arg((backend.selectedPageIndex + 1).toLocaleString(Qt.locale(), 'f', 0))
                            .arg(backend.pageCount.toLocaleString(Qt.locale(), 'f', 0))
                    }
                    color: "#c8c9d4"
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                AppButton {
                    text: {
                        var _l = translator.language
                        return backend.selectedStartsNewDoc
                               ? (stage.compact ? "✂" : qsTr("Merge"))
                               : (stage.compact ? "✂" : qsTr("Split"))
                    }
                    variant: backend.selectedStartsNewDoc ? "primary" : "secondary"
                    compact: true
                    iconOnly: stage.compact
                    visible: backend.canSplitAtSelected
                    tooltipText: backend.selectedStartsNewDoc
                                 ? qsTr("Merge with previous document (S)")
                                 : qsTr("Start new document at this page (S)")
                    enabled: !backend.busy
                    onClicked: backend.toggleSplitAtPage(backend.selectedPageIndex)
                }

                AppButton {
                    text: {
                        var _l = translator.language
                        return stage.compact ? "✦" : qsTr("Enhance")
                    }
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    active: stage.enhanceBarOpen || backend.selectedPageHasEnhancement
                    tooltipText: qsTr("Straighten, whiten, and clean scans (E)")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: stage.toggleEnhanceBar()
                }

                AppButton {
                    text: {
                        var _l = translator.language
                        return stage.compact ? "⊞" : qsTr("Crop")
                    }
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    active: stage.cropMode || backend.selectedPageHasCrop
                    tooltipText: qsTr("Crop page or non-standard size (C)")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: stage.toggleCropMode()
                }

                AppButton {
                    text: stage.compact ? "↺" : qsTr("Rotate Left")
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Rotate Left")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, -90)
                }

                AppButton {
                    text: stage.compact ? "↻" : qsTr("Rotate Right")
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Rotate Right")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, 90)
                }

                AppButton {
                    text: stage.compact ? "✕" : qsTr("Delete")
                    variant: "danger"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Delete")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.deletePage(backend.selectedPageIndex)
                }
            }
        }

        // Collapsible scan enhancement strip (deskew, tone enhance, blank removal)
        Rectangle {
            Layout.fillWidth: true
            visible: stage.enhanceBarOpen && backend.pageCount > 0
            implicitHeight: enhanceFlow.implicitHeight + 12
            color: "#111115"

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#20212a"
            }

            Flow {
                id: enhanceFlow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                // Fine tilt & auto-deskew pill
                Rectangle {
                    height: 28
                    width: tiltRow.implicitWidth + 8
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: Math.abs(backend.selectedPageFineAngle) >= 0.05 ? theme.accent : "#272934"

                    Row {
                        id: tiltRow
                        anchors.centerIn: parent
                        spacing: 3

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Deskew")
                            variant: "secondary"
                            compact: true
                            implicitHeight: 22
                            tooltipText: qsTr("Auto-deskew selected page (D)")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.autoDeskewPage(backend.selectedPageIndex)
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "−"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt -0.5°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, -0.5)
                        }

                        Slider {
                            id: tiltSlider
                            anchors.verticalCenter: parent.verticalCenter
                            from: -8.0
                            to: 8.0
                            stepSize: 0.2
                            implicitWidth: 88
                            implicitHeight: 22
                            enabled: !backend.busy && backend.selectedPageIndex >= 0

                            function syncFromBackend() {
                                if (!pressed)
                                    value = backend.selectedPageFineAngle
                            }

                            Component.onCompleted: syncFromBackend()
                            onPressedChanged: {
                                if (!pressed)
                                    backend.setPageFineAngle(backend.selectedPageIndex, Math.round(value * 10) / 10)
                            }

                            Connections {
                                target: backend
                                function onSelectedPageChanged() { tiltSlider.syncFromBackend() }
                            }
                            Connections {
                                target: stage
                                function onEnhanceBarOpenChanged() {
                                    if (stage.enhanceBarOpen)
                                        tiltSlider.syncFromBackend()
                                }
                            }

                            background: Item {
                                x: tiltSlider.leftPadding
                                y: tiltSlider.topPadding + tiltSlider.availableHeight / 2 - 4
                                width: tiltSlider.availableWidth
                                height: 8

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width
                                    height: 3
                                    radius: 1
                                    color: "#2a2c38"
                                }

                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 1
                                    height: 8
                                    color: "#4d5064"
                                }

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Math.min(0.5, tiltSlider.visualPosition) * parent.width
                                    width: Math.abs(tiltSlider.visualPosition - 0.5) * parent.width
                                    height: 3
                                    radius: 1
                                    color: theme.accent
                                }
                            }

                            handle: Rectangle {
                                x: tiltSlider.leftPadding + tiltSlider.visualPosition * (tiltSlider.availableWidth - width)
                                y: tiltSlider.topPadding + (tiltSlider.availableHeight - height) / 2
                                implicitWidth: 11
                                implicitHeight: 11
                                radius: Math.min(6, theme.radius)
                                color: tiltSlider.pressed ? theme.accent : "#e6e7ef"
                                border.width: 1
                                border.color: theme.accent
                            }
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "+"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt +0.5°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, 0.5)
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 44
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 11
                            font.family: "monospace"
                            text: {
                                var a = tiltSlider.pressed ? tiltSlider.value : backend.selectedPageFineAngle
                                return (a > 0.05 ? "+" : "") + a.toFixed(1) + "°"
                            }
                            color: Math.abs(tiltSlider.pressed ? tiltSlider.value : backend.selectedPageFineAngle) >= 0.05
                                   ? theme.accent
                                   : "#8c8e9b"
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Math.abs(backend.selectedPageFineAngle) >= 0.05
                            text: "0°"
                            variant: "ghost"
                            compact: true
                            implicitHeight: 22
                            leftPadding: 4
                            rightPadding: 4
                            tooltipText: qsTr("Reset tilt")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageFineAngle(backend.selectedPageIndex, 0.0)
                        }
                    }
                }

                // Tone / Appearance segmented pill
                Rectangle {
                    height: 28
                    width: toneRow.implicitWidth + 6
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: "#272934"

                    Row {
                        id: toneRow
                        anchors.centerIn: parent
                        spacing: 2

                        AppButton {
                            text: qsTr("Original")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "none"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "none")
                        }
                        AppButton {
                            text: qsTr("Whiten")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "document"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "document")
                        }
                        AppButton {
                            text: qsTr("Crisp B&W")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "bw"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "bw")
                        }
                    }
                }

                // Batch actions
                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Apply All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Apply tone mode to all pages")
                    enabled: !backend.busy
                    onClicked: backend.applyEnhanceModeToAll(backend.selectedPageEnhanceMode)
                }

                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Deskew All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Auto-deskew all pages")
                    enabled: !backend.busy
                    onClicked: backend.autoDeskewAllPages()
                }

                AppButton {
                    visible: backend.pageCount > 0
                    text: qsTr("Remove Blanks")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Detect and remove blank pages")
                    enabled: !backend.busy
                    onClicked: backend.removeBlankPages()
                }
            }
        }

        // Collapsible crop toolbar (auto-crop, presets, W×H physical dims, batch apply)
        Rectangle {
            Layout.fillWidth: true
            visible: stage.cropMode && backend.pageCount > 0
            implicitHeight: cropFlow.implicitHeight + 12
            color: "#111115"

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#20212a"
            }

            Flow {
                id: cropFlow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                AppButton {
                    text: qsTr("Auto-Crop")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Detect document or envelope edges automatically")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.autoCropPage(backend.selectedPageIndex)
                }

                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Auto-Crop All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Auto-crop all pages")
                    enabled: !backend.busy
                    onClicked: backend.autoCropAllPages()
                }

                AppCombo {
                    id: cropPresetCombo
                    compact: true
                    width: 132
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    readonly property var presetKeys: ["free", "env10", "dl", "check", "photo4x6", "a5", "custom"]
                    model: {
                        var _l = translator.language
                        return [
                            qsTr("Free"),
                            qsTr("#10 Envelope"),
                            qsTr("DL Envelope"),
                            qsTr("Check"),
                            qsTr("4×6\" Photo"),
                            "A5",
                            qsTr("Custom")
                        ]
                    }
                    function syncIndex() {
                        var idx = presetKeys.indexOf(stage.cropPreset)
                        currentIndex = idx >= 0 ? idx : 0
                    }
                    onModelChanged: syncIndex()
                    Component.onCompleted: syncIndex()
                    Connections {
                        target: stage
                        function onCropPresetChanged() { cropPresetCombo.syncIndex() }
                    }
                    onActivated: function(idx) {
                        if (idx < 0 || idx >= stage.cropPresetDefs.length)
                            return
                        var def = stage.cropPresetDefs[idx]
                        stage.cropPreset = def.key
                        if (def.key === "custom") {
                            cropWidthInput.forceActiveFocus()
                            cropWidthInput.selectAll()
                        } else if (def.wMm > 0 && def.hMm > 0) {
                            stage.applyPhysicalDimensions(def.wMm, def.hMm, true)
                        }
                    }
                }

                // Manual W × H dimensions + swap + unit pill
                Rectangle {
                    height: 28
                    width: dimsRow.implicitWidth + 8
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: (cropWidthInput.activeFocus || cropHeightInput.activeFocus) ? theme.accent : "#272934"

                    Row {
                        id: dimsRow
                        anchors.centerIn: parent
                        spacing: 3

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 48
                            height: 22
                            radius: Math.min(3, theme.radius)
                            color: "#101116"
                            border.width: 1
                            border.color: cropWidthInput.activeFocus ? theme.accent : "#272934"

                            TextInput {
                                id: cropWidthInput
                                anchors.fill: parent
                                anchors.leftMargin: 5
                                anchors.rightMargin: 5
                                verticalAlignment: TextInput.AlignVCenter
                                horizontalAlignment: TextInput.AlignHCenter
                                font.pixelSize: 11
                                font.family: "monospace"
                                color: enabled ? "#f0f1f6" : "#6c6e7b"
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                clip: true
                                selectByMouse: true
                                enabled: !backend.busy && backend.selectedPageIndex >= 0
                                validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                onAccepted: {
                                    stage.applyManualDimInputs()
                                    focus = false
                                }
                                onEditingFinished: stage.applyManualDimInputs()
                                Keys.onEscapePressed: {
                                    stage.syncDimInputs()
                                    focus = false
                                }
                            }
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "×"
                            font.pixelSize: 11
                            color: "#8c8e9b"
                        }

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 48
                            height: 22
                            radius: Math.min(3, theme.radius)
                            color: "#101116"
                            border.width: 1
                            border.color: cropHeightInput.activeFocus ? theme.accent : "#272934"

                            TextInput {
                                id: cropHeightInput
                                anchors.fill: parent
                                anchors.leftMargin: 5
                                anchors.rightMargin: 5
                                verticalAlignment: TextInput.AlignVCenter
                                horizontalAlignment: TextInput.AlignHCenter
                                font.pixelSize: 11
                                font.family: "monospace"
                                color: enabled ? "#f0f1f6" : "#6c6e7b"
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                clip: true
                                selectByMouse: true
                                enabled: !backend.busy && backend.selectedPageIndex >= 0
                                validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                onAccepted: {
                                    stage.applyManualDimInputs()
                                    focus = false
                                }
                                onEditingFinished: stage.applyManualDimInputs()
                                Keys.onEscapePressed: {
                                    stage.syncDimInputs()
                                    focus = false
                                }
                            }
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "⇄"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Swap width and height")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: stage.swapDraftDimensions()
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "mm"
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.cropUnit === "mm"
                            onClicked: backend.cropUnit = "mm"
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "in"
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.cropUnit === "in"
                            onClicked: backend.cropUnit = "in"
                        }
                    }
                }

                // Manual tilt / straighten pill
                Rectangle {
                    height: 28
                    width: cropTiltRow.implicitWidth + 8
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: Math.abs(backend.selectedPageFineAngle) >= 0.05 ? theme.accent : "#272934"

                    Row {
                        id: cropTiltRow
                        anchors.centerIn: parent
                        spacing: 3

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "−"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt -0.2°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, -0.2)
                        }

                        Slider {
                            id: cropTiltSlider
                            anchors.verticalCenter: parent.verticalCenter
                            from: -8.0
                            to: 8.0
                            stepSize: 0.1
                            implicitWidth: 76
                            implicitHeight: 22
                            enabled: !backend.busy && backend.selectedPageIndex >= 0

                            function syncFromBackend() {
                                if (!pressed)
                                    value = backend.selectedPageFineAngle
                            }

                            Component.onCompleted: syncFromBackend()
                            onPressedChanged: {
                                if (!pressed)
                                    backend.setPageFineAngle(backend.selectedPageIndex, Math.round(value * 10) / 10)
                            }

                            Connections {
                                target: backend
                                function onSelectedPageChanged() { cropTiltSlider.syncFromBackend() }
                            }
                            Connections {
                                target: stage
                                function onCropModeChanged() {
                                    if (stage.cropMode)
                                        cropTiltSlider.syncFromBackend()
                                }
                            }

                            background: Item {
                                x: cropTiltSlider.leftPadding
                                y: cropTiltSlider.topPadding + cropTiltSlider.availableHeight / 2 - 4
                                width: cropTiltSlider.availableWidth
                                height: 8

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width
                                    height: 3
                                    radius: 1
                                    color: "#2a2c38"
                                }

                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 1
                                    height: 8
                                    color: "#4d5064"
                                }

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Math.min(0.5, cropTiltSlider.visualPosition) * parent.width
                                    width: Math.abs(cropTiltSlider.visualPosition - 0.5) * parent.width
                                    height: 3
                                    radius: 1
                                    color: theme.accent
                                }
                            }

                            handle: Rectangle {
                                x: cropTiltSlider.leftPadding + cropTiltSlider.visualPosition * (cropTiltSlider.availableWidth - width)
                                y: cropTiltSlider.topPadding + (cropTiltSlider.availableHeight - height) / 2
                                implicitWidth: 11
                                implicitHeight: 11
                                radius: Math.min(6, theme.radius)
                                color: cropTiltSlider.pressed ? theme.accent : "#e6e7ef"
                                border.width: 1
                                border.color: theme.accent
                            }
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "+"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt +0.2°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, 0.2)
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 44
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 11
                            font.family: "monospace"
                            text: {
                                var a = cropTiltSlider.pressed ? cropTiltSlider.value : backend.selectedPageFineAngle
                                return (a > 0.05 ? "+" : "") + a.toFixed(1) + "°"
                            }
                            color: Math.abs(cropTiltSlider.pressed ? cropTiltSlider.value : backend.selectedPageFineAngle) >= 0.05
                                   ? theme.accent
                                   : "#8c8e9b"
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Math.abs(backend.selectedPageFineAngle) >= 0.05
                            text: "0°"
                            variant: "ghost"
                            compact: true
                            implicitHeight: 22
                            leftPadding: 4
                            rightPadding: 4
                            tooltipText: qsTr("Reset tilt")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageFineAngle(backend.selectedPageIndex, 0.0)
                        }
                    }
                }

                AppButton {
                    visible: backend.documentCount > 1 && backend.activeDocPageCount > 1
                    text: qsTr("Apply to Doc")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Apply this crop area to all pages in the current document")
                    enabled: !backend.busy
                    onClicked: backend.applyCropRectToActiveDoc(stage.draftX, stage.draftY, stage.draftW, stage.draftH)
                }

                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Apply All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Apply this crop area to all pages")
                    enabled: !backend.busy
                    onClicked: backend.applyCropRectToAll(stage.draftX, stage.draftY, stage.draftW, stage.draftH)
                }

                AppButton {
                    visible: backend.selectedPageHasCrop
                    text: qsTr("Reset")
                    variant: "secondary"
                    compact: true
                    enabled: !backend.busy
                    onClicked: {
                        stage.cropPreset = "free"
                        backend.resetPageCrop(backend.selectedPageIndex)
                    }
                }

                AppButton {
                    text: qsTr("Done")
                    variant: "primary"
                    compact: true
                    onClicked: stage.cropMode = false
                }
            }
        }

        // Guided Step 2 Manual Duplex banner
        Rectangle {
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.bottomMargin: 0
            visible: backend.awaitingBackSides
            implicitHeight: duplexCol.implicitHeight + 18
            radius: Math.min(6, theme.radius)
            color: "#181a24"
            border.width: 1
            border.color: theme.accent

            ColumnLayout {
                id: duplexCol
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Step 2 of 2: Flip stack and reload into ADF")
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#f2f3f8"
                    wrapMode: Text.WordWrap
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6

                    AppButton {
                        text: backend.reverseBackOrder
                              ? qsTr("Back order: Reversed")
                              : qsTr("Back order: Forward")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.reverseBackOrder = !backend.reverseBackOrder
                    }

                    AppButton {
                        text: qsTr("Scan Back Sides")
                        variant: "primary"
                        compact: true
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scanBackSidesAndInterleave()
                    }

                    AppButton {
                        text: qsTr("Keep 1-Sided")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.skipBackSides()
                    }
                }
            }
        }

        // Document page canvas
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            Image {
                id: pageImage
                anchors.fill: parent
                anchors.margins: stage.compact ? 14 : 22
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                smooth: true
                transformOrigin: Item.Center
                rotation: tiltSlider.pressed
                          ? (tiltSlider.value - backend.selectedPageFineAngle)
                          : (cropTiltSlider.pressed ? (cropTiltSlider.value - backend.selectedPageFineAngle) : 0)
                source: stage.cropMode ? backend.selectedUncroppedPreviewUrl : backend.selectedPreviewUrl
            }

            // Interactive crop overlay aligned strictly to pageImage's painted bounds
            Item {
                id: cropOverlay
                visible: stage.cropMode && pageImage.status === Image.Ready &&
                         pageImage.paintedWidth > 10 && pageImage.paintedHeight > 10
                x: pageImage.x + (pageImage.width - pageImage.paintedWidth) * 0.5
                y: pageImage.y + (pageImage.height - pageImage.paintedHeight) * 0.5
                width: pageImage.paintedWidth
                height: pageImage.paintedHeight

                readonly property real bx: stage.draftX * width
                readonly property real by: stage.draftY * height
                readonly property real bw: stage.draftW * width
                readonly property real bh: stage.draftH * height
                readonly property real br: bx + bw
                readonly property real bb: by + bh

                // Dark semi-transparent scrim outside the crop box
                Rectangle {
                    x: 0; y: 0
                    width: parent.width; height: Math.max(0, cropOverlay.by)
                    color: "#9909090d"
                }
                Rectangle {
                    x: 0; y: cropOverlay.bb
                    width: parent.width; height: Math.max(0, parent.height - cropOverlay.bb)
                    color: "#9909090d"
                }
                Rectangle {
                    x: 0; y: cropOverlay.by
                    width: Math.max(0, cropOverlay.bx); height: cropOverlay.bh
                    color: "#9909090d"
                }
                Rectangle {
                    x: cropOverlay.br; y: cropOverlay.by
                    width: Math.max(0, parent.width - cropOverlay.br); height: cropOverlay.bh
                    color: "#9909090d"
                }

                // Rule-of-thirds (or 6x6 straightening) guides + crop outline
                Item {
                    x: cropOverlay.bx
                    y: cropOverlay.by
                    width: cropOverlay.bw
                    height: cropOverlay.bh
                    readonly property int gridDivs: cropTiltSlider.pressed ? 6 : 3
                    readonly property color guideColor: cropTiltSlider.pressed ? "#55ffffff" : "#40ffffff"

                    Repeater {
                        model: parent.gridDivs - 1
                        Rectangle {
                            x: parent.width * (index + 1) / parent.gridDivs
                            y: 0
                            width: 1
                            height: parent.height
                            color: parent.guideColor
                        }
                    }
                    Repeater {
                        model: parent.gridDivs - 1
                        Rectangle {
                            x: 0
                            y: parent.height * (index + 1) / parent.gridDivs
                            width: parent.width
                            height: 1
                            color: parent.guideColor
                        }
                    }

                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.width: 2
                        border.color: theme.accent
                    }
                }

                // 4 corner handles
                Rectangle {
                    x: cropOverlay.bx - 5; y: cropOverlay.by - 5
                    width: 10; height: 10; radius: 2
                    color: theme.accent; border.width: 1; border.color: "#0b0b0e"
                }
                Rectangle {
                    x: cropOverlay.br - 5; y: cropOverlay.by - 5
                    width: 10; height: 10; radius: 2
                    color: theme.accent; border.width: 1; border.color: "#0b0b0e"
                }
                Rectangle {
                    x: cropOverlay.bx - 5; y: cropOverlay.bb - 5
                    width: 10; height: 10; radius: 2
                    color: theme.accent; border.width: 1; border.color: "#0b0b0e"
                }
                Rectangle {
                    x: cropOverlay.br - 5; y: cropOverlay.bb - 5
                    width: 10; height: 10; radius: 2
                    color: theme.accent; border.width: 1; border.color: "#0b0b0e"
                }

                // 4 edge midpoint bars
                Rectangle {
                    x: cropOverlay.bx + cropOverlay.bw * 0.5 - 8; y: cropOverlay.by - 2
                    width: 16; height: 4; radius: 2; color: theme.accent
                }
                Rectangle {
                    x: cropOverlay.bx + cropOverlay.bw * 0.5 - 8; y: cropOverlay.bb - 2
                    width: 16; height: 4; radius: 2; color: theme.accent
                }
                Rectangle {
                    x: cropOverlay.bx - 2; y: cropOverlay.by + cropOverlay.bh * 0.5 - 8
                    width: 4; height: 16; radius: 2; color: theme.accent
                }
                Rectangle {
                    x: cropOverlay.br - 2; y: cropOverlay.by + cropOverlay.bh * 0.5 - 8
                    width: 4; height: 16; radius: 2; color: theme.accent
                }

                // Live physical size badge (placed cleanly outside the crop box when room allows)
                Rectangle {
                    id: dimBadge
                    width: dimBadgeLabel.implicitWidth + 12
                    height: 20
                    radius: Math.min(4, theme.radius)
                    color: "#dd14151c"
                    border.width: 1
                    border.color: "#383b4a"
                    x: Math.max(4, Math.min(cropOverlay.width - width - 4, cropOverlay.bx))
                    y: {
                        var below = cropOverlay.bb + 9
                        if (below + height <= cropOverlay.height - 2)
                            return below
                        var above = cropOverlay.by - height - 9
                        if (above >= 2)
                            return above
                        return Math.max(6, Math.min(cropOverlay.height - height - 6, cropOverlay.by + 8))
                    }

                    Label {
                        id: dimBadgeLabel
                        anchors.centerIn: parent
                        text: stage.formatDimLabel()
                        font.pixelSize: 11
                        font.family: "monospace"
                        color: theme.accent
                    }
                }

                MouseArea {
                    id: cropDragArea
                    anchors.fill: parent
                    hoverEnabled: true

                    property string activeHandle: ""
                    property real startMouseX: 0
                    property real startMouseY: 0
                    property real startX: 0
                    property real startY: 0
                    property real startW: 1
                    property real startH: 1
                    property bool movedEnough: false

                    function hitTest(mx, my) {
                        var bx = cropOverlay.bx
                        var by = cropOverlay.by
                        var br = cropOverlay.br
                        var bb = cropOverlay.bb

                        var cornerR = 13
                        var corners = [
                            { id: "tl", cx: bx, cy: by },
                            { id: "tr", cx: br, cy: by },
                            { id: "bl", cx: bx, cy: bb },
                            { id: "br", cx: br, cy: bb }
                        ]
                        var bestCorner = ""
                        var bestDist = cornerR * cornerR + 1
                        for (var i = 0; i < corners.length; ++i) {
                            var dx = mx - corners[i].cx
                            var dy = my - corners[i].cy
                            var d2 = dx * dx + dy * dy
                            if (d2 <= cornerR * cornerR && d2 < bestDist) {
                                bestDist = d2
                                bestCorner = corners[i].id
                            }
                        }
                        if (bestCorner.length > 0)
                            return bestCorner

                        var edgeR = 8
                        var nearX = ""
                        var distX = edgeR + 1
                        if (my >= by - edgeR && my <= bb + edgeR) {
                            var dl = Math.abs(mx - bx)
                            var dr = Math.abs(mx - br)
                            if (dl <= edgeR && dl <= dr) { nearX = "l"; distX = dl }
                            else if (dr <= edgeR) { nearX = "r"; distX = dr }
                        }
                        var nearY = ""
                        var distY = edgeR + 1
                        if (mx >= bx - edgeR && mx <= br + edgeR) {
                            var dt = Math.abs(my - by)
                            var db = Math.abs(my - bb)
                            if (dt <= edgeR && dt <= db) { nearY = "t"; distY = dt }
                            else if (db <= edgeR) { nearY = "b"; distY = db }
                        }
                        if (nearX.length > 0 && nearY.length > 0)
                            return distX <= distY ? nearX : nearY
                        if (nearX.length > 0)
                            return nearX
                        if (nearY.length > 0)
                            return nearY

                        if (mx >= bx && mx <= br && my >= by && my <= bb)
                            return "move"
                        return "draw"
                    }

                    function cursorForHandle(h) {
                        if (h === "tl" || h === "br") return Qt.SizeFDiagCursor
                        if (h === "tr" || h === "bl") return Qt.SizeBDiagCursor
                        if (h === "l" || h === "r") return Qt.SizeHorCursor
                        if (h === "t" || h === "b") return Qt.SizeVerCursor
                        if (h === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        return Qt.CrossCursor
                    }

                    cursorShape: cursorForHandle(pressed ? activeHandle : hitTest(mouseX, mouseY))

                    onPressed: function(mouse) {
                        if (cropWidthInput.activeFocus)
                            cropWidthInput.focus = false
                        if (cropHeightInput.activeFocus)
                            cropHeightInput.focus = false
                        activeHandle = hitTest(mouse.x, mouse.y)
                        startMouseX = mouse.x
                        startMouseY = mouse.y
                        startX = stage.draftX
                        startY = stage.draftY
                        startW = stage.draftW
                        startH = stage.draftH
                        movedEnough = false
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed || cropOverlay.width <= 1 || cropOverlay.height <= 1)
                            return
                        var minSpan = 0.03
                        var dxPx = mouse.x - startMouseX
                        var dyPx = mouse.y - startMouseY
                        if (activeHandle === "draw") {
                            if (!movedEnough && Math.abs(dxPx) <= 4 && Math.abs(dyPx) <= 4)
                                return
                            movedEnough = true
                            var nx1 = Math.max(0.0, Math.min(1.0, startMouseX / cropOverlay.width))
                            var ny1 = Math.max(0.0, Math.min(1.0, startMouseY / cropOverlay.height))
                            var nx2 = Math.max(0.0, Math.min(1.0, mouse.x / cropOverlay.width))
                            var ny2 = Math.max(0.0, Math.min(1.0, mouse.y / cropOverlay.height))
                            var dl = Math.min(nx1, nx2)
                            var dr = Math.max(nx1, nx2)
                            var dt = Math.min(ny1, ny2)
                            var db = Math.max(ny1, ny2)
                            if (dr - dl < minSpan) {
                                if (nx2 >= nx1) dr = Math.min(1.0, dl + minSpan)
                                else dl = Math.max(0.0, dr - minSpan)
                            }
                            if (db - dt < minSpan) {
                                if (ny2 >= ny1) db = Math.min(1.0, dt + minSpan)
                                else dt = Math.max(0.0, db - minSpan)
                            }
                            stage.draftX = dl
                            stage.draftY = dt
                            stage.draftW = Math.max(minSpan, dr - dl)
                            stage.draftH = Math.max(minSpan, db - dt)
                            stage.cropPreset = "free"
                        } else if (activeHandle === "move") {
                            if (Math.abs(dxPx) > 1 || Math.abs(dyPx) > 1)
                                movedEnough = true
                            var dxNorm = dxPx / cropOverlay.width
                            var dyNorm = dyPx / cropOverlay.height
                            stage.draftX = Math.max(0.0, Math.min(1.0 - startW, startX + dxNorm))
                            stage.draftY = Math.max(0.0, Math.min(1.0 - startH, startY + dyNorm))
                        } else {
                            if (Math.abs(dxPx) > 1 || Math.abs(dyPx) > 1)
                                movedEnough = true
                            var dxN = dxPx / cropOverlay.width
                            var dyN = dyPx / cropOverlay.height
                            var l = startX
                            var t = startY
                            var r = startX + startW
                            var b = startY + startH
                            if (activeHandle.indexOf("l") >= 0)
                                l = Math.max(0.0, Math.min(r - minSpan, startX + dxN))
                            if (activeHandle.indexOf("r") >= 0)
                                r = Math.min(1.0, Math.max(l + minSpan, startX + startW + dxN))
                            if (activeHandle.indexOf("t") >= 0)
                                t = Math.max(0.0, Math.min(b - minSpan, startY + dyN))
                            if (activeHandle.indexOf("b") >= 0)
                                b = Math.min(1.0, Math.max(t + minSpan, startY + startH + dyN))
                            stage.draftX = l
                            stage.draftY = t
                            stage.draftW = r - l
                            stage.draftH = b - t
                            stage.cropPreset = "free"
                        }
                        stage.syncDimInputs()
                    }

                    onReleased: {
                        if (movedEnough && backend.selectedPageIndex >= 0)
                            backend.setPageCropRect(backend.selectedPageIndex, stage.draftX, stage.draftY, stage.draftW, stage.draftH)
                        activeHandle = ""
                        movedEnough = false
                    }

                    onCanceled: {
                        activeHandle = ""
                        movedEnough = false
                        stage.syncDraftFromBackend()
                    }
                }
            }

            BusyIndicator {
                anchors.centerIn: parent
                running: pageImage.status === Image.Loading
                visible: running
            }
        }
    }

    // Empty state
    Item {
        anchors.fill: parent
        visible: backend.pageCount === 0

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 420)
            height: emptyCol.implicitHeight + 52
            radius: Math.min(8, theme.radius)
            color: stage.dropHighlighted ? "#1a1b24" : "#131419"
            border.width: stage.dropHighlighted ? 2 : 1
            border.color: stage.dropHighlighted ? theme.accent : "#252632"

            ColumnLayout {
                id: emptyCol
                anchors.centerIn: parent
                width: parent.width - 44
                spacing: 14

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    width: 48
                    height: 48
                    radius: Math.min(6, theme.radius)
                    color: "#1b1c24"
                    border.color: "#2b2d3b"

                    Label {
                        anchors.centerIn: parent
                        text: "▤"
                        font.pixelSize: 22
                        color: theme.accent
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Ready to scan or archive")
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: "#f2f2f6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Load pages in your scanner and press Space, or drop a PDF or image onto this window.")
                    font.pixelSize: 13
                    color: "#989aa6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 10

                    AppButton {
                        text: qsTr("Scan")
                        variant: "primary"
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scan()
                    }

                    AppButton {
                        text: qsTr("Import")
                        variant: "secondary"
                        enabled: !backend.busy
                        onClicked: backend.openImportDialog()
                    }
                }
            }
        }
    }

    // Drop target overlay when pages already exist
    Rectangle {
        anchors.fill: parent
        anchors.margins: 12
        visible: backend.pageCount > 0 && stage.dropHighlighted
        radius: Math.min(8, theme.radius)
        color: "#aa13141a"
        border.width: 2
        border.color: theme.accent

        Label {
            anchors.centerIn: parent
            text: qsTr("Drop PDF or images to append")
            font.pixelSize: 17
            font.weight: Font.DemiBold
            color: theme.accent
        }
    }
}
