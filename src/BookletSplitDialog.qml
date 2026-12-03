import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "bookletSplitDialog"
    anchors.centerIn: parent
    modal: true
    width: Math.max(560, parent ? (parent.width - 28) : 1140)
    height: Math.max(460, parent ? (parent.height - 28) : 740)
    Material.theme: Material.Dark
    Material.background: "#15161d"
    Material.roundedScale: theme.radius
    padding: 0
    topPadding: 0
    bottomPadding: 0

    readonly property bool wideInspectorLayout: dialog.width >= 960

    property int currentStep: 0 // 0 = Step 1 (Align, Crop & Fold), 1 = Step 2 (Verify Order & Split)
    property int previewSheetIndex: 0
    property int previewSide: 0 // 0 = Front, 1 = Back
    property real step1Zoom: 1.0
    property bool spacePanActive: false
    property bool symmetricLR: true
    property string selectedPresetKey: "auto"

    property bool duplex: true
    property bool reverseBackPass: true
    property bool outerFirst: true
    property bool swapFrontBack: false
    property bool rtl: false
    property int frontRotation: 0
    property int backRotation: 0
    property real splitRatio: 0.5
    property real gutterTrimMm: 0.0
    property bool removeTrailingBlanks: true

    // Outer crop rectangle in canonical upright Front sheet coordinates [0..1]
    // (horizontally mirrored on Back only when Front/Back rotations differ by 180°)
    property real cropL: 0.0
    property real cropT: 0.0
    property real cropR: 1.0
    property real cropB: 1.0

    property bool advancedExpanded: false
    property bool detecting: false
    property bool autoCropping: false
    property string autoCropNoticeKey: ""
    property bool userAdjustedOrientation: false
    property bool userAdjustedCrop: false
    property var previewState: ({ valid: false, cornerPages: [] })
    property var lastSessionCalib: null

    readonly property int totalSides: dialog.previewState.sideCount || ((dialog.previewState.sheetCount || 1) * 2)
    readonly property int currentSidePosition: dialog.previewSheetIndex * 2 + dialog.previewSide
    readonly property bool mirrorBackCrop: (((frontRotation - backRotation + 360) % 360) === 180)
    readonly property bool rotationParityMismatch: (((frontRotation - backRotation + 360) % 180) === 90)
    readonly property bool hasActiveCrop: cropL > 0.002 || cropT > 0.002 || cropR < 0.998 || cropB < 0.998
    readonly property bool textInputActive: spreadWidthInput.activeFocus ||
                                            spreadHeightInput.activeFocus ||
                                            foldInput.activeFocus ||
                                            gutterInput.activeFocus

    // Canonical Front sheet coordinates used so W/H never flip unexpectedly on Back tab
    function spreadFullWidthMm() {
        var val = previewState.sheetFrontWidthMm
        return (val && val > 10) ? Number(val) : 297.0
    }

    function spreadFullHeightMm() {
        var val = previewState.sheetFrontHeightMm
        return (val && val > 10) ? Number(val) : 210.0
    }

    function rotateCrop90Cw() {
        if (!hasActiveCrop)
            return
        var nl = Math.max(0.0, Math.min(0.89, 1.0 - cropB))
        var nt = Math.max(0.0, Math.min(0.89, cropL))
        var nr = Math.min(1.0, Math.max(nl + 0.10, 1.0 - cropT))
        var nb = Math.min(1.0, Math.max(nt + 0.10, cropR))
        cropL = nl
        cropT = nt
        cropR = nr
        cropB = nb
        if (selectedPresetKey !== "auto")
            selectedPresetKey = "custom"
    }

    function croppedWidthMm() {
        return Math.max(10.0, (cropR - cropL) * spreadFullWidthMm())
    }

    function croppedHeightMm() {
        return Math.max(10.0, (cropB - cropT) * spreadFullHeightMm())
    }

    function formatDimValue(mmVal) {
        if (backend.cropUnit === "in")
            return (mmVal / 25.4).toFixed(2)
        return mmVal.toFixed(1)
    }

    function formatMmScalar(v) {
        return Math.abs(v - Math.round(v)) < 0.05 ? Math.round(v).toString() : v.toFixed(1)
    }

    function formatPresetDims(wMm, hMm) {
        if (backend.cropUnit === "in")
            return (wMm / 25.4).toFixed(2) + " × " + (hMm / 25.4).toFixed(2) + " in"
        return formatMmScalar(wMm) + " × " + formatMmScalar(hMm) + " mm"
    }

    function activeBookletPresetLabel() {
        var _l = translator.language
        if (selectedPresetKey === "auto")
            return qsTr("Auto / Free")
        if (selectedPresetKey === "custom")
            return qsTr("Custom")
        var list = backend.bookletSizePresets
        for (var i = 0; i < list.length; ++i) {
            if (list[i].key === selectedPresetKey)
                return qsTr(list[i].name)
        }
        return qsTr("Auto / Free")
    }

    function formattedSinglePageSize() {
        var singleW = Math.max(5.0, croppedWidthMm() * 0.5 - gutterTrimMm * 0.5)
        var singleH = croppedHeightMm()
        if (backend.cropUnit === "in")
            return (singleW / 25.4).toFixed(2) + " × " + (singleH / 25.4).toFixed(2) + " in"
        return Math.round(singleW) + " × " + Math.round(singleH) + " mm"
    }

    function syncNumericInputs(force) {
        if (spreadWidthInput && (force || !spreadWidthInput.activeFocus))
            spreadWidthInput.text = formatDimValue(croppedWidthMm())
        if (spreadHeightInput && (force || !spreadHeightInput.activeFocus))
            spreadHeightInput.text = formatDimValue(croppedHeightMm())
        if (foldInput && (force || !foldInput.activeFocus)) {
            var visPct = (previewSide === 0 ? splitRatio : (1.0 - splitRatio)) * 100.0
            foldInput.text = visPct.toFixed(1)
        }
        if (gutterInput && (force || !gutterInput.activeFocus))
            gutterInput.text = gutterTrimMm.toFixed(1)
    }

    function clearNumericFocus() {
        if (bookletSizePresetPopup && bookletSizePresetPopup.visible)
            bookletSizePresetPopup.close()
        if (spreadWidthInput.activeFocus) spreadWidthInput.focus = false
        if (spreadHeightInput.activeFocus) spreadHeightInput.focus = false
        if (foldInput.activeFocus) foldInput.focus = false
        if (gutterInput.activeFocus) gutterInput.focus = false
    }

    function setStep1Zoom(newZoom, focusX, focusY) {
        var z = Math.max(1.0, Math.min(5.0, newZoom))
        if (z < 1.03)
            z = 1.0
        var vpW = Math.max(1, step1Flick.width)
        var vpH = Math.max(1, step1Flick.height)
        var fx = (focusX !== undefined && focusX !== null) ? focusX : vpW * 0.5
        var fy = (focusY !== undefined && focusY !== null) ? focusY : vpH * 0.5
        var oldCW = Math.max(vpW, step1Flick.contentWidth)
        var oldCH = Math.max(vpH, step1Flick.contentHeight)
        var relX = (step1Flick.contentX + fx) / oldCW
        var relY = (step1Flick.contentY + fy) / oldCH

        dialog.step1Zoom = z

        var newCW = vpW * z
        var newCH = vpH * z
        if (z <= 1.01) {
            step1Flick.contentX = 0
            step1Flick.contentY = 0
        } else {
            step1Flick.contentX = Math.max(0, Math.min(newCW - vpW, relX * newCW - fx))
            step1Flick.contentY = Math.max(0, Math.min(newCH - vpH, relY * newCH - fy))
        }
    }

    function step1ZoomIn() { setStep1Zoom(dialog.step1Zoom * 1.25) }
    function step1ZoomOut() { setStep1Zoom(dialog.step1Zoom / 1.25) }
    function step1FitZoom() { setStep1Zoom(1.0) }

    function centerOnCropBox() {
        var vpW = Math.max(1, step1Flick.width)
        var vpH = Math.max(1, step1Flick.height)
        var maxX = Math.max(0, step1Flick.contentWidth - vpW)
        var maxY = Math.max(0, step1Flick.contentHeight - vpH)
        var cx = spreadOverlay.x + spreadOverlay.boxX + spreadOverlay.boxW * 0.5
        var cy = spreadOverlay.y + spreadOverlay.boxY + spreadOverlay.boxH * 0.5
        step1Flick.contentX = Math.max(0, Math.min(maxX, cx - vpW * 0.5))
        step1Flick.contentY = Math.max(0, Math.min(maxY, cy - vpH * 0.5))
    }

    function step1FitCrop() {
        if (!dialog.hasActiveCrop || spreadOverlay.boxW < 10 || spreadOverlay.boxH < 10) {
            step1FitZoom()
            return
        }
        var vpW = Math.max(1, step1Flick.width)
        var vpH = Math.max(1, step1Flick.height)
        var spanW = Math.max(0.10, spreadOverlay.visR - spreadOverlay.visL)
        var spanH = Math.max(0.10, spreadOverlay.visB - spreadOverlay.visT)
        var curCenterRelX = (spreadOverlay.x + (spreadOverlay.visL + spanW * 0.5) * spreadOverlay.width) /
                            Math.max(1, step1ZoomStage.width)
        var curCenterRelY = (spreadOverlay.y + (spreadOverlay.visT + spanH * 0.5) * spreadOverlay.height) /
                            Math.max(1, step1ZoomStage.height)
        var scaleFactor = Math.min((vpW * 0.92) / spreadOverlay.boxW, (vpH * 0.92) / spreadOverlay.boxH)
        var targetZoom = Math.max(1.0, Math.min(5.0, dialog.step1Zoom * scaleFactor))
        if (targetZoom < 1.03) {
            step1FitZoom()
            return
        }
        dialog.step1Zoom = targetZoom
        var newCW = vpW * targetZoom
        var newCH = vpH * targetZoom
        step1Flick.contentX = Math.max(0, Math.min(newCW - vpW, curCenterRelX * newCW - vpW * 0.5))
        step1Flick.contentY = Math.max(0, Math.min(newCH - vpH, curCenterRelY * newCH - vpH * 0.5))
        Qt.callLater(dialog.centerOnCropBox)
    }

    function applyCropRect(r) {
        if (r && r.width > 0.05 && r.height > 0.05 && (r.width < 0.995 || r.height < 0.995)) {
            cropL = Math.max(0.0, Math.min(0.89, Number(r.x)))
            cropT = Math.max(0.0, Math.min(0.89, Number(r.y)))
            cropR = Math.min(1.0, Math.max(cropL + 0.10, cropL + Number(r.width)))
            cropB = Math.min(1.0, Math.max(cropT + 0.10, cropT + Number(r.height)))
            return true
        }
        return false
    }

    function resetCropBox() {
        cropL = 0.0
        cropT = 0.0
        cropR = 1.0
        cropB = 1.0
    }

    function applySpreadPhysicalSizeMm(wMm, hMm, presetKey) {
        var fullW = spreadFullWidthMm()
        var fullH = spreadFullHeightMm()
        var newW = Math.max(0.10, Math.min(1.0, wMm / fullW))
        var newH = Math.max(0.10, Math.min(1.0, hMm / fullH))

        var foldFrontX = cropL + splitRatio * (cropR - cropL)
        var nl = cropL
        var nr = cropR
        if (symmetricLR) {
            nl = foldFrontX - newW * 0.5
            nr = foldFrontX + newW * 0.5
            if (nl < 0.0) {
                nr = Math.min(1.0, nr - nl)
                nl = 0.0
            }
            if (nr > 1.0) {
                nl = Math.max(0.0, nl - (nr - 1.0))
                nr = 1.0
            }
            var centeredFold = (foldFrontX - nl) / Math.max(0.01, nr - nl)
            if (Math.abs(centeredFold - 0.5) < 0.002)
                splitRatio = 0.5
            else
                splitRatio = Math.max(0.30, Math.min(0.70, centeredFold))
        } else {
            var cx = 0.5 * (cropL + cropR)
            nl = cx - newW * 0.5
            nr = cx + newW * 0.5
            if (nl < 0.0) { nr = Math.min(1.0, nr - nl); nl = 0.0 }
            if (nr > 1.0) { nl = Math.max(0.0, nl - (nr - 1.0)); nr = 1.0 }
            splitRatio = Math.max(0.30, Math.min(0.70, (foldFrontX - nl) / Math.max(0.01, nr - nl)))
        }

        var nt = cropT
        var nb = cropB
        if (cropT <= 0.01) {
            nt = 0.0
            nb = newH
        } else if (cropB >= 0.99) {
            nb = 1.0
            nt = Math.max(0.0, 1.0 - newH)
        } else {
            var cy = 0.5 * (cropT + cropB)
            nt = cy - newH * 0.5
            nb = cy + newH * 0.5
            if (nt < 0.0) { nb = Math.min(1.0, nb - nt); nt = 0.0 }
            if (nb > 1.0) { nt = Math.max(0.0, nt - (nb - 1.0)); nb = 1.0 }
        }

        cropL = nl
        cropR = nr
        cropT = nt
        cropB = nb
        selectedPresetKey = presetKey || "custom"
        userAdjustedCrop = true
        if (selectedPresetKey !== "custom" && (wMm > fullW + 1.0 || hMm > fullH + 1.0))
            autoCropNoticeKey = "preset_exceeds"
        else
            autoCropNoticeKey = ""
        syncNumericInputs()
    }

    function applyManualSpreadSize() {
        var wRaw = parseFloat(spreadWidthInput.text.replace(",", "."))
        var hRaw = parseFloat(spreadHeightInput.text.replace(",", "."))
        if (!isFinite(wRaw) || !isFinite(hRaw) || wRaw <= 0 || hRaw <= 0) {
            syncNumericInputs()
            return
        }
        var factor = (backend.cropUnit === "in") ? 25.4 : 1.0
        var wMm = wRaw * factor
        var hMm = hRaw * factor
        if (Math.abs(wMm - croppedWidthMm()) < 0.2 && Math.abs(hMm - croppedHeightMm()) < 0.2) {
            syncNumericInputs()
            return
        }
        applySpreadPhysicalSizeMm(wMm, hMm, "custom")
    }

    function swapSpreadDimensions() {
        clearNumericFocus()
        var curW = croppedWidthMm()
        var curH = croppedHeightMm()
        if (Math.abs(curW - curH) < 0.2)
            return
        var targetKey = (selectedPresetKey === "auto") ? "custom" : selectedPresetKey
        applySpreadPhysicalSizeMm(curH, curW, targetKey)
    }

    function applyManualFoldInput() {
        var raw = parseFloat(foldInput.text.replace(",", "."))
        if (!isFinite(raw)) {
            syncNumericInputs()
            return
        }
        var clampedVis = Math.max(30.0, Math.min(70.0, raw)) / 100.0
        splitRatio = (previewSide === 0) ? clampedVis : (1.0 - clampedVis)
        syncNumericInputs()
    }

    function nudgeFoldPct(deltaVisPct) {
        clearNumericFocus()
        var visRatio = (previewSide === 0) ? splitRatio : (1.0 - splitRatio)
        var nextVis = Math.max(0.30, Math.min(0.70, visRatio + deltaVisPct / 100.0))
        splitRatio = (previewSide === 0) ? nextVis : (1.0 - nextVis)
    }

    function applyManualGutterInput() {
        var raw = parseFloat(gutterInput.text.replace(",", "."))
        if (!isFinite(raw)) {
            syncNumericInputs()
            return
        }
        gutterTrimMm = Math.max(0.0, Math.min(15.0, Math.round(raw * 10.0) / 10.0))
        gutterSlider.value = Math.min(10.0, gutterTrimMm)
        syncNumericInputs()
    }

    function currentOptionsMap() {
        var cropObj = dialog.hasActiveCrop
                      ? {
                            x: dialog.cropL,
                            y: dialog.cropT,
                            width: dialog.cropR - dialog.cropL,
                            height: dialog.cropB - dialog.cropT
                        }
                      : null
        return {
            duplex: dialog.duplex,
            reverseBackPass: dialog.reverseBackPass,
            outerFirst: dialog.outerFirst,
            swapFrontBack: dialog.swapFrontBack,
            rtl: dialog.rtl,
            frontRotation: dialog.frontRotation,
            backRotation: dialog.backRotation,
            splitRatio: dialog.splitRatio,
            gutterTrimMm: dialog.gutterTrimMm,
            removeTrailingBlanks: dialog.removeTrailingBlanks,
            autoCropBorders: dialog.hasActiveCrop,
            spreadCropRect: cropObj,
            previewSheetIndex: dialog.previewSheetIndex
        }
    }

    function refreshPreview() {
        previewState = backend.bookletPreviewState(currentOptionsMap())
        if (previewState && previewState.valid && previewState.sheetIndex !== undefined)
            previewSheetIndex = previewState.sheetIndex
        syncNumericInputs()
    }

    function saveCalibrationToSession() {
        lastSessionCalib = {
            docFingerprint: backend.activeDocFingerprint,
            sideCount: backend.activeDocPageCount,
            duplex: dialog.duplex,
            reverseBackPass: dialog.reverseBackPass,
            outerFirst: dialog.outerFirst,
            swapFrontBack: dialog.swapFrontBack,
            rtl: dialog.rtl,
            frontRotation: dialog.frontRotation,
            backRotation: dialog.backRotation,
            splitRatio: dialog.splitRatio,
            gutterTrimMm: dialog.gutterTrimMm,
            removeTrailingBlanks: dialog.removeTrailingBlanks,
            symmetricLR: dialog.symmetricLR,
            selectedPresetKey: dialog.selectedPresetKey,
            cropL: dialog.cropL,
            cropT: dialog.cropT,
            cropR: dialog.cropR,
            cropB: dialog.cropB
        }
    }

    function openForActiveDoc(hints) {
        step1Zoom = 1.0
        spacePanActive = false
        var hasHints = hints !== undefined && hints !== null
        if (!hasHints && lastSessionCalib &&
            lastSessionCalib.sideCount === backend.activeDocPageCount &&
            lastSessionCalib.docFingerprint === backend.activeDocFingerprint) {
            duplex = lastSessionCalib.duplex
            reverseBackPass = lastSessionCalib.reverseBackPass
            outerFirst = lastSessionCalib.outerFirst
            swapFrontBack = lastSessionCalib.swapFrontBack
            rtl = lastSessionCalib.rtl
            frontRotation = lastSessionCalib.frontRotation
            backRotation = lastSessionCalib.backRotation
            splitRatio = lastSessionCalib.splitRatio
            gutterTrimMm = lastSessionCalib.gutterTrimMm
            removeTrailingBlanks = lastSessionCalib.removeTrailingBlanks
            symmetricLR = lastSessionCalib.symmetricLR !== undefined ? lastSessionCalib.symmetricLR : true
            selectedPresetKey = lastSessionCalib.selectedPresetKey || "auto"
            cropL = lastSessionCalib.cropL
            cropT = lastSessionCalib.cropT
            cropR = lastSessionCalib.cropR
            cropB = lastSessionCalib.cropB

            currentStep = 0
            previewSheetIndex = 0
            previewSide = 0
            advancedExpanded = false
            detecting = false
            autoCropping = false
            autoCropNoticeKey = ""
            userAdjustedOrientation = true
            userAdjustedCrop = true
            gutterSlider.value = Math.min(10.0, gutterTrimMm)
            reverseBackSwitch.checked = reverseBackPass
            removeBlanksSwitch.checked = removeTrailingBlanks
            refreshPreview()
            open()
            step1Pane.forceActiveFocus()
            return
        }

        var defs = backend.detectBookletDefaults(false)
        duplex = defs.duplex !== undefined ? defs.duplex : true
        reverseBackPass = defs.reverseBackPass !== undefined ? defs.reverseBackPass : true
        outerFirst = (hasHints && hints.outerFirst !== undefined)
                     ? !!hints.outerFirst
                     : (defs.outerFirst !== undefined ? defs.outerFirst : true)
        swapFrontBack = defs.swapFrontBack !== undefined ? defs.swapFrontBack : false
        rtl = defs.rtl !== undefined ? defs.rtl : false
        frontRotation = defs.frontRotation !== undefined ? defs.frontRotation : 0
        backRotation = defs.backRotation !== undefined ? defs.backRotation : 0
        splitRatio = defs.splitRatio !== undefined ? defs.splitRatio : 0.5
        gutterTrimMm = defs.gutterTrimMm !== undefined ? defs.gutterTrimMm : 0.0
        removeTrailingBlanks = defs.removeTrailingBlanks !== undefined ? defs.removeTrailingBlanks : true
        symmetricLR = true
        selectedPresetKey = "auto"
        resetCropBox()

        userAdjustedOrientation = false
        if (hasHints && hints.feedOrientation === "upright") {
            frontRotation = 0
            backRotation = 0
            userAdjustedOrientation = true
        } else if (hasHints && hints.feedOrientation === "sideways") {
            frontRotation = 90
            backRotation = 270
            userAdjustedOrientation = false
        }

        currentStep = 0
        previewSheetIndex = 0
        previewSide = 0
        advancedExpanded = false
        autoCropping = false
        autoCropNoticeKey = ""
        userAdjustedCrop = false
        gutterSlider.value = Math.min(10.0, gutterTrimMm)
        reverseBackSwitch.checked = reverseBackPass
        removeBlanksSwitch.checked = removeTrailingBlanks
        refreshPreview()
        var canDetect = !!(previewState && previewState.valid)
        detecting = canDetect
        open()
        step1Pane.forceActiveFocus()
        if (canDetect)
            backend.detectBookletOrientation(dialog.currentOptionsMap())
    }

    onCropLChanged: syncNumericInputs()
    onCropRChanged: syncNumericInputs()
    onCropTChanged: syncNumericInputs()
    onCropBChanged: syncNumericInputs()
    onSplitRatioChanged: syncNumericInputs()
    onGutterTrimMmChanged: syncNumericInputs()
    onPreviewSideChanged: syncNumericInputs()
    onCurrentStepChanged: {
        spacePanActive = false
        if (bookletSizePresetPopup && bookletSizePresetPopup.visible)
            bookletSizePresetPopup.close()
    }
    onClosed: {
        spacePanActive = false
        detecting = false
        autoCropping = false
        backend.cancelBookletDetection()
        if (bookletSizePresetPopup && bookletSizePresetPopup.visible)
            bookletSizePresetPopup.close()
    }

    Shortcut {
        sequences: ["Ctrl+=", "Ctrl++"]
        context: Qt.ApplicationShortcut
        enabled: dialog.opened && dialog.currentStep === 0 && !dialog.textInputActive
        onActivated: dialog.step1ZoomIn()
    }
    Shortcut {
        sequence: "Ctrl+-"
        context: Qt.ApplicationShortcut
        enabled: dialog.opened && dialog.currentStep === 0 && !dialog.textInputActive
        onActivated: dialog.step1ZoomOut()
    }
    Shortcut {
        sequence: "Ctrl+0"
        context: Qt.ApplicationShortcut
        enabled: dialog.opened && dialog.currentStep === 0 && !dialog.textInputActive
        onActivated: dialog.step1FitZoom()
    }

    Connections {
        target: backend
        function onPagesChanged() {
            if (backend.pageCount === 0)
                dialog.lastSessionCalib = null
        }
        function onSettingsChanged() {
            dialog.syncNumericInputs()
        }
        function onBookletOrientationDetected(fRot, bRot, confidentOrientation, cropRect) {
            if (!dialog.opened)
                return
            dialog.detecting = false
            var changed = false
            var rotMatches = (dialog.frontRotation === fRot && dialog.backRotation === bRot)
            if (!dialog.userAdjustedOrientation && confidentOrientation && !rotMatches) {
                dialog.frontRotation = fRot
                dialog.backRotation = bRot
                rotMatches = true
                changed = true
            }
            if (!dialog.userAdjustedCrop) {
                if (rotMatches) {
                    if (dialog.applyCropRect(cropRect))
                        changed = true
                } else {
                    dialog.autoCropping = true
                    backend.requestBookletAutoCrop(dialog.frontRotation, dialog.backRotation, dialog.currentOptionsMap())
                }
            }
            if (changed)
                dialog.refreshPreview()
        }
        function onBookletOuterCropDetected(cropRect, found) {
            if (!dialog.opened)
                return
            dialog.autoCropping = false
            if (found && dialog.applyCropRect(cropRect)) {
                dialog.selectedPresetKey = "auto"
                dialog.userAdjustedCrop = true
                dialog.autoCropNoticeKey = ""
                if (dialog.currentStep === 1)
                    dialog.refreshPreview()
            } else {
                dialog.autoCropNoticeKey = "no_margins"
            }
        }
    }

    background: Rectangle {
        color: "#15161d"
        border.width: 1
        border.color: "#2b2d3b"
        radius: Math.min(8, theme.radius)
    }

    header: Item {
        implicitHeight: headerCol.implicitHeight + 14

        ColumnLayout {
            id: headerCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: 0

            GridLayout {
                Layout.fillWidth: true
                columns: dialog.width >= 860 ? 2 : 1
                columnSpacing: 10
                rowSpacing: 6

                Flow {
                    Layout.fillWidth: true
                    spacing: 10

                    Label {
                        height: 26
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("Unfold Booklet (Saddle-Stitch)")
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: "#f2f2f6"
                    }

                    // 2-Step Wizard Bar
                    Row {
                        visible: !!dialog.previewState.valid
                        height: 26
                        spacing: 6

                        AppButton {
                            objectName: "bookletStep1Tab"
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("1. Align, Crop & Fold")
                            variant: "segment"
                            compact: true
                            implicitHeight: 24
                            active: dialog.currentStep === 0
                            onClicked: dialog.currentStep = 0
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: Qt.application.layoutDirection === Qt.RightToLeft ? "←" : "→"
                            font.pixelSize: 11
                            color: "#5f6478"
                        }

                        AppButton {
                            objectName: "bookletStep2Tab"
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("2. Verify Order & Split")
                            variant: "segment"
                            compact: true
                            implicitHeight: 24
                            enabled: !dialog.detecting && !dialog.autoCropping
                            active: dialog.currentStep === 1
                            onClicked: {
                                dialog.clearNumericFocus()
                                dialog.currentStep = 1
                                dialog.refreshPreview()
                            }
                        }
                    }
                }

                Row {
                    spacing: 8
                    Layout.alignment: dialog.width >= 860 ? (Qt.AlignRight | Qt.AlignVCenter) : Qt.AlignLeft

                    Rectangle {
                        visible: dialog.detecting || dialog.autoCropping
                        implicitWidth: detectingLabel.implicitWidth + 14
                        implicitHeight: 22
                        radius: Math.min(4, theme.radius)
                        color: "#1b1d28"
                        border.width: 1
                        border.color: "#2b2f42"

                        Label {
                            id: detectingLabel
                            anchors.centerIn: parent
                            font.pixelSize: 10
                            color: "#a7adc4"
                            text: dialog.autoCropping
                                  ? qsTr("Detecting outer margins...")
                                  : qsTr("Detecting orientation...")
                        }
                    }

                    Rectangle {
                        visible: !!dialog.previewState.valid
                        implicitWidth: summaryBadgeLabel.implicitWidth + 14
                        implicitHeight: 22
                        radius: Math.min(4, theme.radius)
                        color: "#1c202c"
                        border.width: 1
                        border.color: "#2e354a"

                        Label {
                            id: summaryBadgeLabel
                            anchors.centerIn: parent
                            font.pixelSize: 11
                            color: "#c8d0ea"
                            text: qsTr("%1 sides → %2 sheets · %3 pages")
                                      .arg(dialog.previewState.sideCount || 0)
                                      .arg(dialog.previewState.sheetCount || 0)
                                      .arg(dialog.previewState.outputPageCount || 0)
                        }
                    }
                }
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: "#242632"
        }
    }

    contentItem: Item {
        clip: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 8

            // Validation warning banner (odd/empty page count)
            Rectangle {
                Layout.fillWidth: true
                visible: !dialog.previewState.valid
                implicitHeight: warnLabel.implicitHeight + 18
                radius: Math.min(5, theme.radius)
                color: "#26181a"
                border.width: 1
                border.color: "#6b3137"

                Label {
                    id: warnLabel
                    anchors.fill: parent
                    anchors.margins: 9
                    text: dialog.previewState.error || qsTr("Booklet unfolding requires an even number of pages.")
                    font.pixelSize: 12
                    color: "#f2b8bd"
                    wrapMode: Text.WordWrap
                }
            }

            // =================================================================
            // STEP 1: ALIGN, OUTER CROP & CENTER FOLD (Responsive Studio)
            // =================================================================
            GridLayout {
                id: step1Pane
                objectName: "bookletStep1Pane"
                visible: dialog.currentStep === 0 && !!dialog.previewState.valid
                Layout.fillWidth: true
                Layout.fillHeight: true
                columns: dialog.wideInspectorLayout ? 2 : 1
                columnSpacing: 10
                rowSpacing: 8
                focus: true

                onActiveFocusChanged: {
                    if (!activeFocus)
                        dialog.spacePanActive = false
                }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Space && !dialog.textInputActive && !event.isAutoRepeat) {
                        dialog.spacePanActive = true
                        event.accepted = true
                    }
                }
                Keys.onReleased: function(event) {
                    if (event.key === Qt.Key_Space && !event.isAutoRepeat) {
                        dialog.spacePanActive = false
                        event.accepted = true
                    }
                }

                // Left / Main Spread Area
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 6

                    // Top bar: Sequential side stepper + Front/Back + Rotate Front/Back
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8

                        Rectangle {
                            height: 28
                            width: sheetRow.implicitWidth + 6
                            radius: Math.min(5, theme.radius)
                            color: "#181920"
                            border.width: 1
                            border.color: "#272934"

                            Row {
                                id: sheetRow
                                anchors.centerIn: parent
                                spacing: 2

                                AppButton {
                                    objectName: "bookletPrevSheetBtn"
                                    text: Qt.application.layoutDirection === Qt.RightToLeft ? "▶" : "◀"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 22
                                    enabled: dialog.currentSidePosition > 0
                                    tooltipText: qsTr("Previous scanned side")
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        var prevPos = Math.max(0, dialog.currentSidePosition - 1)
                                        dialog.previewSheetIndex = Math.floor(prevPos / 2)
                                        dialog.previewSide = prevPos % 2
                                        dialog.refreshPreview()
                                    }
                                }

                                Label {
                                    objectName: "bookletSheetCounter"
                                    anchors.verticalCenter: parent.verticalCenter
                                    leftPadding: 4
                                    rightPadding: 4
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    color: "#dcdfec"
                                    text: qsTr("Sheet %1/%2 · %3 (%4/%5)")
                                              .arg(dialog.previewSheetIndex + 1)
                                              .arg(dialog.previewState.sheetCount || 1)
                                              .arg(dialog.previewSide === 0 ? qsTr("Front") : qsTr("Back"))
                                              .arg(dialog.currentSidePosition + 1)
                                              .arg(dialog.totalSides)
                                }

                                AppButton {
                                    objectName: "bookletNextSheetBtn"
                                    text: Qt.application.layoutDirection === Qt.RightToLeft ? "◀" : "▶"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 22
                                    enabled: dialog.currentSidePosition + 1 < dialog.totalSides
                                    tooltipText: qsTr("Next scanned side")
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        var nextPos = Math.min(Math.max(0, dialog.totalSides - 1), dialog.currentSidePosition + 1)
                                        dialog.previewSheetIndex = Math.floor(nextPos / 2)
                                        dialog.previewSide = nextPos % 2
                                        dialog.refreshPreview()
                                    }
                                }
                            }
                        }

                        Rectangle {
                            height: 28
                            width: sideTabsRow.implicitWidth + 6
                            radius: Math.min(5, theme.radius)
                            color: "#181920"
                            border.width: 1
                            border.color: "#272934"

                            Row {
                                id: sideTabsRow
                                anchors.centerIn: parent
                                spacing: 2

                                AppButton {
                                    objectName: "bookletFrontTabBtn"
                                    text: qsTr("Front (#%1)").arg(dialog.previewState.sheetFrontSourceSide || 1)
                                    variant: "segment"
                                    compact: true
                                    implicitHeight: 22
                                    active: dialog.previewSide === 0
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        dialog.previewSide = 0
                                    }
                                }
                                AppButton {
                                    objectName: "bookletBackTabBtn"
                                    text: qsTr("Back (#%1)").arg(dialog.previewState.sheetBackSourceSide || 2)
                                    variant: "segment"
                                    compact: true
                                    implicitHeight: 22
                                    active: dialog.previewSide === 1
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        dialog.previewSide = 1
                                    }
                                }
                            }
                        }

                        AppButton {
                            objectName: "bookletRotateFrontBtn"
                            compact: true
                            variant: "secondary"
                            text: qsTr("Rotate Front ↻ (%1°)").arg(dialog.frontRotation)
                            tooltipText: qsTr("Rotate all front scanned sheets 90° clockwise")
                            onClicked: {
                                dialog.clearNumericFocus()
                                dialog.previewSide = 0
                                dialog.userAdjustedOrientation = true
                                dialog.rotateCrop90Cw()
                                dialog.frontRotation = (dialog.frontRotation + 90) % 360
                                dialog.step1FitZoom()
                                dialog.refreshPreview()
                            }
                        }

                        AppButton {
                            objectName: "bookletRotateBackBtn"
                            compact: true
                            variant: "secondary"
                            text: qsTr("Rotate Back ↻ (%1°)").arg(dialog.backRotation)
                            tooltipText: qsTr("Rotate all back scanned sheets 90° clockwise")
                            onClicked: {
                                dialog.clearNumericFocus()
                                dialog.previewSide = 1
                                dialog.userAdjustedOrientation = true
                                dialog.backRotation = (dialog.backRotation + 90) % 360
                                dialog.step1FitZoom()
                                dialog.refreshPreview()
                            }
                        }
                    }

                    // Giant Spread Canvas (Zoomable & Pannable)
                    Rectangle {
                        id: step1Canvas
                        objectName: "bookletStep1Canvas"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 200
                        LayoutMirroring.enabled: false
                        LayoutMirroring.childrenInherit: true
                        radius: Math.min(6, theme.radius)
                        color: "#0b0c10"
                        border.width: 1
                        border.color: "#242634"
                        clip: true

                        Flickable {
                            id: step1Flick
                            anchors.fill: parent
                            clip: true
                            contentWidth: step1ZoomStage.width
                            contentHeight: step1ZoomStage.height
                            interactive: dialog.step1Zoom > 1.01
                            boundsBehavior: Flickable.StopAtBounds

                            ScrollBar.vertical: ScrollBar { policy: dialog.step1Zoom > 1.01 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
                            ScrollBar.horizontal: ScrollBar { policy: dialog.step1Zoom > 1.01 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

                            Item {
                                id: step1ZoomStage
                                width: Math.max(1, step1Flick.width * dialog.step1Zoom)
                                height: Math.max(1, step1Flick.height * dialog.step1Zoom)

                                TapHandler {
                                    acceptedButtons: Qt.LeftButton
                                    onDoubleTapped: function(eventPoint) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        if (dialog.step1Zoom <= 1.01) {
                                            var p = step1ZoomStage.mapToItem(step1Canvas, eventPoint.position.x, eventPoint.position.y)
                                            dialog.setStep1Zoom(2.0, p.x, p.y)
                                        } else {
                                            dialog.step1FitZoom()
                                        }
                                    }
                                }

                                Image {
                                    id: spreadImage
                                    anchors.fill: parent
                                    anchors.margins: 14
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: false
                                    cache: true
                                    smooth: true
                                    sourceSize: Qt.size(2000, 2000)
                                    source: dialog.previewSide === 0
                                            ? (dialog.previewState.sheetFrontUrl || "")
                                            : (dialog.previewState.sheetBackUrl || "")
                                }

                                Item {
                                    id: spreadOverlay
                                    objectName: "bookletSpreadOverlay"
                                    visible: spreadImage.paintedWidth > 10 && spreadImage.paintedHeight > 10
                                    x: spreadImage.x + (spreadImage.width - spreadImage.paintedWidth) * 0.5
                                    y: spreadImage.y + (spreadImage.height - spreadImage.paintedHeight) * 0.5
                                    width: spreadImage.paintedWidth
                                    height: spreadImage.paintedHeight

                                    readonly property bool mirrorBack: dialog.previewSide === 1 && dialog.mirrorBackCrop
                                    readonly property real visL: mirrorBack ? (1.0 - dialog.cropR) : dialog.cropL
                                    readonly property real visR: mirrorBack ? (1.0 - dialog.cropL) : dialog.cropR
                                    readonly property real visT: dialog.cropT
                                    readonly property real visB: dialog.cropB

                                    readonly property real boxX: visL * width
                                    readonly property real boxY: visT * height
                                    readonly property real boxW: Math.max(12, (visR - visL) * width)
                                    readonly property real boxH: Math.max(12, (visB - visT) * height)

                                    readonly property real effSplit: dialog.previewSide === 0 ? dialog.splitRatio : (1.0 - dialog.splitRatio)
                                    readonly property real foldAbsX: visL + effSplit * (visR - visL)
                                    readonly property real foldX: foldAbsX * width
                                    readonly property real gutterPx: Math.min(boxW * 0.40,
                                                                              (dialog.gutterTrimMm / Math.max(20.0, dialog.spreadFullWidthMm())) * width)

                                    function applyVisHoriz(newVisL, newVisR, newEffSplit) {
                                        if (spreadOverlay.mirrorBack) {
                                            dialog.cropL = 1.0 - newVisR
                                            dialog.cropR = 1.0 - newVisL
                                        } else {
                                            dialog.cropL = newVisL
                                            dialog.cropR = newVisR
                                        }
                                        dialog.splitRatio = dialog.previewSide === 0 ? newEffSplit : (1.0 - newEffSplit)
                                    }

                                // Darkened masks outside active outer crop box
                                Rectangle { x: 0; y: 0; width: parent.width; height: spreadOverlay.boxY; color: "#96000000" }
                                Rectangle {
                                    x: 0
                                    y: spreadOverlay.boxY + spreadOverlay.boxH
                                    width: parent.width
                                    height: Math.max(0, parent.height - (spreadOverlay.boxY + spreadOverlay.boxH))
                                    color: "#96000000"
                                }
                                Rectangle {
                                    x: 0
                                    y: spreadOverlay.boxY
                                    width: spreadOverlay.boxX
                                    height: spreadOverlay.boxH
                                    color: "#96000000"
                                }
                                Rectangle {
                                    x: spreadOverlay.boxX + spreadOverlay.boxW
                                    y: spreadOverlay.boxY
                                    width: Math.max(0, parent.width - (spreadOverlay.boxX + spreadOverlay.boxW))
                                    height: spreadOverlay.boxH
                                    color: "#96000000"
                                }

                                // Outer crop frame outline
                                Rectangle {
                                    x: spreadOverlay.boxX
                                    y: spreadOverlay.boxY
                                    width: spreadOverlay.boxW
                                    height: spreadOverlay.boxH
                                    color: "transparent"
                                    border.width: 1.5
                                    border.color: dialog.hasActiveCrop ? "#67b3ff" : "#55ffffff"
                                }

                                // Center trim gutter removal zone
                                Rectangle {
                                    visible: dialog.gutterTrimMm > 0
                                    x: spreadOverlay.foldX - width * 0.5
                                    y: spreadOverlay.boxY
                                    width: Math.max(2, spreadOverlay.gutterPx)
                                    height: spreadOverlay.boxH
                                    color: "#55e05656"
                                }

                                // Center fold crease line + draggable fold grip pills
                                Rectangle {
                                    x: spreadOverlay.foldX - 1
                                    y: spreadOverlay.boxY
                                    width: 2
                                    height: spreadOverlay.boxH
                                    color: theme.accent
                                }
                                Rectangle {
                                    x: spreadOverlay.foldX - 7
                                    y: spreadOverlay.boxY + 6
                                    width: 14
                                    height: 18
                                    radius: 3
                                    color: theme.accent
                                    border.width: 1
                                    border.color: "#15161d"
                                    Label { anchors.centerIn: parent; text: "↔"; font.pixelSize: 9; color: theme.accentForeground }
                                }
                                Rectangle {
                                    x: spreadOverlay.foldX - 7
                                    y: spreadOverlay.boxY + spreadOverlay.boxH - 24
                                    width: 14
                                    height: 18
                                    radius: 3
                                    color: theme.accent
                                    border.width: 1
                                    border.color: "#15161d"
                                    Label { anchors.centerIn: parent; text: "↔"; font.pixelSize: 9; color: theme.accentForeground }
                                }

                                // Mid-edge visual crop handle tabs
                                Rectangle {
                                    x: spreadOverlay.boxX - 2
                                    y: spreadOverlay.boxY + spreadOverlay.boxH * 0.5 - 12
                                    width: 5; height: 24; radius: 2
                                    color: "#dce8ff"; border.width: 1; border.color: "#1b2234"
                                }
                                Rectangle {
                                    x: spreadOverlay.boxX + spreadOverlay.boxW - 3
                                    y: spreadOverlay.boxY + spreadOverlay.boxH * 0.5 - 12
                                    width: 5; height: 24; radius: 2
                                    color: "#dce8ff"; border.width: 1; border.color: "#1b2234"
                                }
                                Rectangle {
                                    x: spreadOverlay.boxX + spreadOverlay.boxW * 0.5 - 12
                                    y: spreadOverlay.boxY - 2
                                    width: 24; height: 5; radius: 2
                                    color: "#dce8ff"; border.width: 1; border.color: "#1b2234"
                                }
                                Rectangle {
                                    x: spreadOverlay.boxX + spreadOverlay.boxW * 0.5 - 12
                                    y: spreadOverlay.boxY + spreadOverlay.boxH - 3
                                    width: 24; height: 5; radius: 2
                                    color: "#dce8ff"; border.width: 1; border.color: "#1b2234"
                                }

                                // Resulting Left & Right half page badges (slim & translucent)
                                Rectangle {
                                    x: spreadOverlay.boxX + 6
                                    y: spreadOverlay.boxY + 6
                                    implicitWidth: leftHalfBadgeLbl.implicitWidth + 8
                                    implicitHeight: 17
                                    radius: 3
                                    color: "#b014161e"
                                    border.width: 1
                                    border.color: "#447fa2ff"
                                    Label {
                                        id: leftHalfBadgeLbl
                                        anchors.centerIn: parent
                                        font.pixelSize: 9
                                        font.weight: Font.DemiBold
                                        color: "#eef2ff"
                                        text: "P" + (dialog.previewSide === 0
                                                     ? (dialog.previewState.sheetFrontLeftPage || 1)
                                                     : (dialog.previewState.sheetBackLeftPage || 2))
                                    }
                                }

                                Rectangle {
                                    x: spreadOverlay.boxX + spreadOverlay.boxW - implicitWidth - 6
                                    y: spreadOverlay.boxY + 6
                                    implicitWidth: rightHalfBadgeLbl.implicitWidth + 8
                                    implicitHeight: 17
                                    radius: 3
                                    color: "#b014161e"
                                    border.width: 1
                                    border.color: "#447fa2ff"
                                    Label {
                                        id: rightHalfBadgeLbl
                                        anchors.centerIn: parent
                                        font.pixelSize: 9
                                        font.weight: Font.DemiBold
                                        color: "#eef2ff"
                                        text: "P" + (dialog.previewSide === 0
                                                     ? (dialog.previewState.sheetFrontRightPage || 1)
                                                     : (dialog.previewState.sheetBackRightPage || 2))
                                    }
                                }

                                // Drag interior of highlighted outer crop box to reposition without changing W x H or fold ratio
                                MouseArea {
                                    id: cropBoxMoveArea
                                    objectName: "bookletCropMoveArea"
                                    x: spreadOverlay.boxX
                                    y: spreadOverlay.boxY
                                    width: spreadOverlay.boxW
                                    height: spreadOverlay.boxH
                                    z: 2
                                    enabled: dialog.hasActiveCrop && !dialog.spacePanActive
                                    preventStealing: true
                                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor

                                    property real startPtX: 0
                                    property real startPtY: 0
                                    property real startVisL: 0
                                    property real startVisR: 1
                                    property real startVisT: 0
                                    property real startVisB: 1
                                    property real startEffSplit: 0.5
                                    property bool dragging: false

                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        dragging = true
                                        var pt = cropBoxMoveArea.mapToItem(spreadOverlay, mouse.x, mouse.y)
                                        startPtX = pt.x
                                        startPtY = pt.y
                                        startVisL = spreadOverlay.visL
                                        startVisR = spreadOverlay.visR
                                        startVisT = spreadOverlay.visT
                                        startVisB = spreadOverlay.visB
                                        startEffSplit = spreadOverlay.effSplit
                                    }

                                    onPositionChanged: function(mouse) {
                                        if (!pressed || !dragging)
                                            return
                                        var pt = cropBoxMoveArea.mapToItem(spreadOverlay, mouse.x, mouse.y)
                                        var dx = (pt.x - startPtX) / Math.max(1, spreadOverlay.width)
                                        var dy = (pt.y - startPtY) / Math.max(1, spreadOverlay.height)
                                        var spanW = startVisR - startVisL
                                        var spanH = startVisB - startVisT
                                        var newVisL = Math.max(0.0, Math.min(1.0 - spanW, startVisL + dx))
                                        var newVisR = newVisL + spanW
                                        var newVisT = Math.max(0.0, Math.min(1.0 - spanH, startVisT + dy))
                                        var newVisB = newVisT + spanH
                                        spreadOverlay.applyVisHoriz(newVisL, newVisR, startEffSplit)
                                        dialog.cropT = newVisT
                                        dialog.cropB = newVisB
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                    }

                                    onReleased: dragging = false
                                    onCanceled: dragging = false

                                    onDoubleClicked: function(mouse) {
                                        dragging = false
                                        dialog.clearNumericFocus()
                                        if (dialog.step1Zoom <= 1.01) {
                                            var p = cropBoxMoveArea.mapToItem(step1Canvas, mouse.x, mouse.y)
                                            dialog.setStep1Zoom(2.0, p.x, p.y)
                                        } else {
                                            dialog.step1FitZoom()
                                        }
                                    }
                                }

                                // Draggable Fold Line MouseArea
                                MouseArea {
                                    id: foldMouseArea
                                    objectName: "bookletFoldHandle"
                                    x: spreadOverlay.foldX - 14
                                    y: spreadOverlay.boxY + 12
                                    width: 28
                                    height: Math.max(20, spreadOverlay.boxH - 24)
                                    z: 3
                                    preventStealing: true
                                    cursorShape: Qt.SplitHCursor
                                    hoverEnabled: true

                                    function updateFold(mouseX) {
                                        var pt = foldMouseArea.mapToItem(spreadOverlay, mouseX, 0)
                                        var ratio = (pt.x - spreadOverlay.boxX) / Math.max(1, spreadOverlay.boxW)
                                        var clamped = Math.max(0.30, Math.min(0.70, ratio))
                                        dialog.splitRatio = dialog.previewSide === 0 ? clamped : (1.0 - clamped)
                                    }
                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        updateFold(mouse.x)
                                    }
                                    onPositionChanged: function(mouse) { if (pressed) updateFold(mouse.x) }
                                }

                                // Draggable Left Outer Crop Handle (fold-axis symmetric when symmetricLR is true)
                                MouseArea {
                                    id: leftCropHandle
                                    objectName: "bookletCropLeftHandle"
                                    x: spreadOverlay.boxX - 9
                                    y: spreadOverlay.boxY + 10
                                    width: 18
                                    height: Math.max(20, spreadOverlay.boxH - 20)
                                    z: 4
                                    preventStealing: true
                                    cursorShape: Qt.SizeHorCursor

                                    function updateEdge(mouseX) {
                                        var pt = leftCropHandle.mapToItem(spreadOverlay, mouseX, 0)
                                        var nx = Math.max(0.0, Math.min(1.0, pt.x / Math.max(1, spreadOverlay.width)))
                                        var foldXNorm = spreadOverlay.foldAbsX
                                        if (dialog.symmetricLR) {
                                            var maxHalf = Math.min(foldXNorm, 1.0 - foldXNorm)
                                            var minHalf = Math.min(0.05, maxHalf)
                                            var halfSpan = Math.max(minHalf, Math.min(maxHalf, foldXNorm - nx))
                                            spreadOverlay.applyVisHoriz(foldXNorm - halfSpan, foldXNorm + halfSpan, 0.5)
                                        } else {
                                            var newVisL = Math.max(0.0, Math.min(spreadOverlay.visR - 0.10, nx))
                                            var curVisR = spreadOverlay.visR
                                            var newEff = Math.max(0.30, Math.min(0.70, (foldXNorm - newVisL) / Math.max(0.01, curVisR - newVisL)))
                                            spreadOverlay.applyVisHoriz(newVisL, curVisR, newEff)
                                        }
                                        dialog.selectedPresetKey = "custom"
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                    }
                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        updateEdge(mouse.x)
                                    }
                                    onPositionChanged: function(mouse) { if (pressed) updateEdge(mouse.x) }
                                }

                                // Draggable Right Outer Crop Handle (fold-axis symmetric when symmetricLR is true)
                                MouseArea {
                                    id: rightCropHandle
                                    objectName: "bookletCropRightHandle"
                                    x: spreadOverlay.boxX + spreadOverlay.boxW - 9
                                    y: spreadOverlay.boxY + 10
                                    width: 18
                                    height: Math.max(20, spreadOverlay.boxH - 20)
                                    z: 4
                                    preventStealing: true
                                    cursorShape: Qt.SizeHorCursor

                                    function updateEdge(mouseX) {
                                        var pt = rightCropHandle.mapToItem(spreadOverlay, mouseX, 0)
                                        var nx = Math.max(0.0, Math.min(1.0, pt.x / Math.max(1, spreadOverlay.width)))
                                        var foldXNorm = spreadOverlay.foldAbsX
                                        if (dialog.symmetricLR) {
                                            var maxHalf = Math.min(foldXNorm, 1.0 - foldXNorm)
                                            var minHalf = Math.min(0.05, maxHalf)
                                            var halfSpan = Math.max(minHalf, Math.min(maxHalf, nx - foldXNorm))
                                            spreadOverlay.applyVisHoriz(foldXNorm - halfSpan, foldXNorm + halfSpan, 0.5)
                                        } else {
                                            var curVisL = spreadOverlay.visL
                                            var newVisR = Math.min(1.0, Math.max(curVisL + 0.10, nx))
                                            var newEff = Math.max(0.30, Math.min(0.70, (foldXNorm - curVisL) / Math.max(0.01, newVisR - curVisL)))
                                            spreadOverlay.applyVisHoriz(curVisL, newVisR, newEff)
                                        }
                                        dialog.selectedPresetKey = "custom"
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                    }
                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        updateEdge(mouse.x)
                                    }
                                    onPositionChanged: function(mouse) { if (pressed) updateEdge(mouse.x) }
                                }

                                // Draggable Top Outer Crop Handle
                                MouseArea {
                                    id: topCropHandle
                                    objectName: "bookletCropTopHandle"
                                    x: spreadOverlay.boxX + 10
                                    y: spreadOverlay.boxY - 9
                                    width: Math.max(20, spreadOverlay.boxW - 20)
                                    height: 18
                                    z: 4
                                    preventStealing: true
                                    cursorShape: Qt.SizeVerCursor

                                    function updateEdge(mouseY) {
                                        var pt = topCropHandle.mapToItem(spreadOverlay, 0, mouseY)
                                        dialog.cropT = Math.max(0.0, Math.min(dialog.cropB - 0.10, pt.y / Math.max(1, spreadOverlay.height)))
                                        dialog.selectedPresetKey = "custom"
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                    }
                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        updateEdge(mouse.y)
                                    }
                                    onPositionChanged: function(mouse) { if (pressed) updateEdge(mouse.y) }
                                }

                                // Draggable Bottom Outer Crop Handle
                                MouseArea {
                                    id: bottomCropHandle
                                    objectName: "bookletCropBottomHandle"
                                    x: spreadOverlay.boxX + 10
                                    y: spreadOverlay.boxY + spreadOverlay.boxH - 9
                                    width: Math.max(20, spreadOverlay.boxW - 20)
                                    height: 18
                                    z: 4
                                    preventStealing: true
                                    cursorShape: Qt.SizeVerCursor

                                    function updateEdge(mouseY) {
                                        var pt = bottomCropHandle.mapToItem(spreadOverlay, 0, mouseY)
                                        dialog.cropB = Math.min(1.0, Math.max(dialog.cropT + 0.10, pt.y / Math.max(1, spreadOverlay.height)))
                                        dialog.selectedPresetKey = "custom"
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                    }
                                    onPressed: function(mouse) {
                                        dialog.clearNumericFocus()
                                        step1Pane.forceActiveFocus()
                                        updateEdge(mouse.y)
                                    }
                                    onPositionChanged: function(mouse) { if (pressed) updateEdge(mouse.y) }
                                }
                            }
                        }
                    }

                    // Middle / Right drag panning when zoomed (no cursor override so crop/fold hover cursors stay intact)
                    MouseArea {
                        id: panMouseArea
                        objectName: "bookletPanArea"
                        anchors.fill: parent
                        z: 12
                        enabled: dialog.step1Zoom > 1.01
                        acceptedButtons: Qt.MiddleButton | Qt.RightButton
                        property real lastX: 0
                        property real lastY: 0

                        onPressed: function(mouse) {
                            dialog.clearNumericFocus()
                            lastX = mouse.x
                            lastY = mouse.y
                        }
                        onPositionChanged: function(mouse) {
                            if (!pressed)
                                return
                            var dx = mouse.x - lastX
                            var dy = mouse.y - lastY
                            lastX = mouse.x
                            lastY = mouse.y
                            var maxX = Math.max(0, step1Flick.contentWidth - step1Flick.width)
                            var maxY = Math.max(0, step1Flick.contentHeight - step1Flick.height)
                            step1Flick.contentX = Math.max(0, Math.min(maxX, step1Flick.contentX - dx))
                            step1Flick.contentY = Math.max(0, Math.min(maxY, step1Flick.contentY - dy))
                        }
                    }

                    // Space+Left drag panning when zoomed
                    MouseArea {
                        id: spacePanMouseArea
                        objectName: "bookletSpacePanArea"
                        anchors.fill: parent
                        z: 13
                        enabled: dialog.step1Zoom > 1.01 && dialog.spacePanActive
                        acceptedButtons: Qt.LeftButton
                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        property real lastX: 0
                        property real lastY: 0

                        onPressed: function(mouse) {
                            dialog.clearNumericFocus()
                            lastX = mouse.x
                            lastY = mouse.y
                        }
                        onPositionChanged: function(mouse) {
                            if (!pressed)
                                return
                            var dx = mouse.x - lastX
                            var dy = mouse.y - lastY
                            lastX = mouse.x
                            lastY = mouse.y
                            var maxX = Math.max(0, step1Flick.contentWidth - step1Flick.width)
                            var maxY = Math.max(0, step1Flick.contentHeight - step1Flick.height)
                            step1Flick.contentX = Math.max(0, Math.min(maxX, step1Flick.contentX - dx))
                            step1Flick.contentY = Math.max(0, Math.min(maxY, step1Flick.contentY - dy))
                        }
                    }

                    // Wheel zoom (Ctrl+Wheel) & wheel pan when zoomed
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.NoButton
                        z: 10
                        onWheel: function(wheel) {
                            if (wheel.modifiers & Qt.ControlModifier) {
                                wheel.accepted = true
                                var factor = wheel.angleDelta.y > 0 ? 1.18 : (1.0 / 1.18)
                                dialog.setStep1Zoom(dialog.step1Zoom * factor, wheel.x, wheel.y)
                            } else if (dialog.step1Zoom > 1.01) {
                                wheel.accepted = true
                                var dx = (wheel.modifiers & Qt.ShiftModifier) ? wheel.angleDelta.y : wheel.angleDelta.x
                                var dy = (wheel.modifiers & Qt.ShiftModifier) ? 0 : wheel.angleDelta.y
                                var maxX = Math.max(0, step1Flick.contentWidth - step1Flick.width)
                                var maxY = Math.max(0, step1Flick.contentHeight - step1Flick.height)
                                step1Flick.contentX = Math.max(0, Math.min(maxX, step1Flick.contentX - dx * 0.6))
                                step1Flick.contentY = Math.max(0, Math.min(maxY, step1Flick.contentY - dy * 0.6))
                            } else {
                                wheel.accepted = false
                            }
                        }
                    }

                    // Floating bottom-right Zoom HUD pill (includes Fit Crop button)
                    Rectangle {
                        id: bookletZoomHud
                        objectName: "bookletZoomHud"
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 8
                        z: 20
                        height: 28
                        width: bookletZoomRow.implicitWidth + 6
                        radius: Math.min(5, theme.radius)
                        color: "#dd15161e"
                        border.width: 1
                        border.color: "#2f3140"

                        Row {
                            id: bookletZoomRow
                            anchors.centerIn: parent
                            spacing: 2

                            AppButton {
                                objectName: "bookletZoomOutBtn"
                                text: "−"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: dialog.step1Zoom > 1.01
                                tooltipText: qsTr("Zoom out (Ctrl+-)")
                                onClicked: dialog.step1ZoomOut()
                            }

                            AppButton {
                                objectName: "bookletZoomResetBtn"
                                variant: "ghost"
                                compact: true
                                implicitHeight: 22
                                font.family: "monospace"
                                font.pixelSize: 11
                                text: {
                                    var _l = translator.language
                                    return dialog.step1Zoom <= 1.01
                                           ? qsTr("Fit")
                                           : Math.round(dialog.step1Zoom * 100) + "%"
                                }
                                tooltipText: {
                                    var _l = translator.language
                                    return dialog.step1Zoom <= 1.01
                                           ? qsTr("Zoom to 200%")
                                           : qsTr("Fit page (Ctrl+0)")
                                }
                                onClicked: dialog.step1Zoom <= 1.01 ? dialog.setStep1Zoom(2.0) : dialog.step1FitZoom()
                            }

                            AppButton {
                                objectName: "bookletZoomCropBtn"
                                variant: "ghost"
                                compact: true
                                implicitHeight: 22
                                font.pixelSize: 11
                                text: qsTr("Fit Crop")
                                enabled: dialog.hasActiveCrop
                                tooltipText: qsTr("Zoom in to fill canvas with the cropped booklet area")
                                onClicked: dialog.step1FitCrop()
                            }

                            AppButton {
                                objectName: "bookletZoomInBtn"
                                text: "+"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: dialog.step1Zoom < 4.99
                                tooltipText: qsTr("Zoom in (Ctrl+=)")
                                onClicked: dialog.step1ZoomIn()
                            }
                        }
                    }
                    }
                }

                // Geometry & Exact Numeric Calibration Inspector
                // (Right sidebar on wide windows >= 960px, compact bottom panel on narrow windows)
                Rectangle {
                    id: step1InspectorCard
                    objectName: "bookletInspectorCard"
                    Layout.fillWidth: !dialog.wideInspectorLayout
                    Layout.fillHeight: dialog.wideInspectorLayout
                    Layout.preferredWidth: dialog.wideInspectorLayout ? 286 : -1
                    Layout.minimumWidth: dialog.wideInspectorLayout ? 270 : -1
                    Layout.maximumWidth: dialog.wideInspectorLayout ? 310 : 16777215
                    Layout.preferredHeight: dialog.wideInspectorLayout ? -1 : Math.min(220, geomFlick.contentHeight + 16)
                    radius: Math.min(5, theme.radius)
                    color: "#111218"
                    border.width: 1
                    border.color: "#242634"

                    Flickable {
                        id: geomFlick
                        anchors.fill: parent
                        anchors.margins: 8
                        clip: true
                        contentWidth: width
                        contentHeight: geomCol.implicitHeight
                        flickableDirection: Flickable.VerticalFlick
                        interactive: contentHeight > height + 2
                        boundsBehavior: Flickable.StopAtBounds

                        ScrollBar.vertical: ScrollBar { policy: geomFlick.contentHeight > geomFlick.height + 2 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

                        ColumnLayout {
                            id: geomCol
                            width: geomFlick.width
                            spacing: dialog.wideInspectorLayout ? 10 : 7

                            // Group 1: Auto-Crop, Reset, Symmetric L/R
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                AppButton {
                                    objectName: "bookletAutoCropBtn"
                                    compact: true
                                    variant: "secondary"
                                    enabled: !dialog.autoCropping && !dialog.detecting
                                    text: dialog.autoCropping ? qsTr("Detecting...") : qsTr("Auto-Crop")
                                    tooltipText: qsTr("Automatically detect smaller outer sheet or dark scanner margins")
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        dialog.autoCropNoticeKey = ""
                                        dialog.autoCropping = true
                                        backend.requestBookletAutoCrop(dialog.frontRotation, dialog.backRotation, dialog.currentOptionsMap())
                                    }
                                }

                                AppButton {
                                    objectName: "bookletResetGeomBtn"
                                    compact: true
                                    variant: "ghost"
                                    text: qsTr("Reset")
                                    enabled: dialog.hasActiveCrop || Math.abs(dialog.splitRatio - 0.5) > 0.002 || dialog.gutterTrimMm > 0 || dialog.selectedPresetKey !== "auto"
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        dialog.resetCropBox()
                                        dialog.selectedPresetKey = "auto"
                                        dialog.splitRatio = 0.5
                                        dialog.gutterTrimMm = 0.0
                                        gutterSlider.value = 0.0
                                        dialog.userAdjustedCrop = true
                                        dialog.autoCropNoticeKey = ""
                                        dialog.syncNumericInputs()
                                    }
                                }

                                AppButton {
                                    objectName: "bookletSymmetricBtn"
                                    compact: true
                                    variant: "secondary"
                                    active: dialog.symmetricLR
                                    text: qsTr("Symmetric L/R")
                                    tooltipText: qsTr("Mirror left and right outer margins symmetrically around the fold line")
                                    onClicked: {
                                        dialog.clearNumericFocus()
                                        dialog.symmetricLR = !dialog.symmetricLR
                                    }
                                }
                            }

                            // Group 2: Booklet Size Preset + Physical Spread Size W x H + Page Output Size
                            Flow {
                                Layout.fillWidth: true
                                spacing: 8

                                // Standard Booklet Size Preset Picker
                                AbstractButton {
                                    id: bookletSizePresetTrigger
                                    objectName: "bookletSizePresetTrigger"
                                    height: 28
                                    width: dialog.wideInspectorLayout
                                           ? Math.max(120, geomCol.width)
                                           : Math.min(186, Math.max(122, bookletPresetTriggerRow.implicitWidth + 18))
                                    hoverEnabled: true
                                    leftPadding: 9
                                    rightPadding: 8
                                    topPadding: 0
                                    bottomPadding: 0

                                    ToolTip.visible: hovered && !bookletSizePresetPopup.visible
                                    ToolTip.delay: 450
                                    ToolTip.text: qsTr("Choose a standard folded booklet page size")

                                    onClicked: {
                                        if (spreadWidthInput.activeFocus) spreadWidthInput.focus = false
                                        if (spreadHeightInput.activeFocus) spreadHeightInput.focus = false
                                        if (foldInput.activeFocus) foldInput.focus = false
                                        if (gutterInput.activeFocus) gutterInput.focus = false
                                        bookletSizePresetPopup.visible ? bookletSizePresetPopup.close() : bookletSizePresetPopup.open()
                                    }

                                    background: Rectangle {
                                        radius: Math.min(5, theme.radius)
                                        color: bookletSizePresetTrigger.hovered ? "#20222d" : "#191a22"
                                        border.width: 1
                                        border.color: (bookletSizePresetTrigger.activeFocus || bookletSizePresetTrigger.pressed ||
                                                       bookletSizePresetPopup.visible ||
                                                       (dialog.selectedPresetKey !== "auto" && dialog.selectedPresetKey !== "custom"))
                                                      ? theme.accent
                                                      : (bookletSizePresetTrigger.hovered ? "#3a3d4e" : "#2b2d39")
                                    }

                                    contentItem: RowLayout {
                                        id: bookletPresetTriggerRow
                                        spacing: 5

                                        Label {
                                            Layout.fillWidth: true
                                            text: dialog.activeBookletPresetLabel()
                                            font.pixelSize: 11
                                            color: (dialog.selectedPresetKey !== "auto" && dialog.selectedPresetKey !== "custom")
                                                   ? "#eef2ff"
                                                   : "#d8dae6"
                                            elide: Text.ElideRight
                                            verticalAlignment: Text.AlignVCenter
                                        }

                                        Label {
                                            text: "▾"
                                            font.pixelSize: 11
                                            color: "#9a9ca8"
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }

                                    Popup {
                                        id: bookletSizePresetPopup
                                        objectName: "bookletSizePresetPopup"
                                        property real maxPopupHeight: 360
                                        width: Math.min(340, Math.max(276, dialog.width - 28))
                                        padding: 6
                                        focus: true
                                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                                        onAboutToShow: {
                                            var pos = bookletSizePresetTrigger.mapToItem(dialog.contentItem, 0, 0)
                                            var maxW = Math.max(80, dialog.contentItem.width)
                                            var maxH = Math.max(80, dialog.contentItem.height)
                                            var desiredX = 0
                                            if (pos.x + desiredX + width > maxW - 8)
                                                desiredX = maxW - 8 - pos.x - width
                                            if (pos.x + desiredX < 8)
                                                desiredX = 8 - pos.x
                                            x = desiredX

                                            var spaceBelow = Math.max(0, maxH - (pos.y + bookletSizePresetTrigger.height + 10))
                                            var spaceAbove = Math.max(0, pos.y - 10)
                                            var useBelow = (spaceBelow >= 220 || spaceBelow >= spaceAbove)
                                            maxPopupHeight = Math.max(140, (useBelow ? spaceBelow : spaceAbove) - 8)
                                            var capH = Math.min(bookletPresetListCol.implicitHeight + 12, maxPopupHeight + 12)
                                            if (useBelow)
                                                y = bookletSizePresetTrigger.height + 4
                                            else
                                                y = -Math.min(capH, spaceAbove) - 4
                                        }

                                        background: Rectangle {
                                            color: "#181922"
                                            border.width: 1
                                            border.color: "#323444"
                                            radius: Math.min(6, theme.radius)
                                        }

                                    contentItem: Flickable {
                                        id: bookletPresetFlick
                                        implicitHeight: Math.min(bookletPresetListCol.implicitHeight, bookletSizePresetPopup.maxPopupHeight)
                                        clip: true
                                        contentWidth: width
                                        contentHeight: bookletPresetListCol.implicitHeight
                                        flickableDirection: Flickable.VerticalFlick
                                        boundsBehavior: Flickable.StopAtBounds

                                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                                        ColumnLayout {
                                            id: bookletPresetListCol
                                            width: bookletPresetFlick.width
                                            spacing: 2

                                            ItemDelegate {
                                                id: autoPresetDelegate
                                                objectName: "bookletPresetItem_auto"
                                                Layout.fillWidth: true
                                                implicitHeight: autoPresetCol.implicitHeight + 10
                                                leftPadding: 10
                                                rightPadding: 10
                                                topPadding: 5
                                                bottomPadding: 5
                                                hoverEnabled: true

                                                background: Rectangle {
                                                    radius: Math.min(4, theme.radius)
                                                    color: autoPresetDelegate.hovered
                                                           ? "#242736"
                                                           : (dialog.selectedPresetKey === "auto" ? "#1d2233" : "transparent")
                                                    border.width: dialog.selectedPresetKey === "auto" ? 1 : 0
                                                    border.color: "#3a4566"
                                                }

                                                contentItem: ColumnLayout {
                                                    id: autoPresetCol
                                                    spacing: 1

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: qsTr("Auto / Free")
                                                        font.pixelSize: 12
                                                        font.weight: dialog.selectedPresetKey === "auto" ? Font.DemiBold : Font.Medium
                                                        color: dialog.selectedPresetKey === "auto" ? theme.accent : "#ececf2"
                                                        elide: Text.ElideRight
                                                    }

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: qsTr("Free manual crop (no fixed preset)")
                                                        font.pixelSize: 10
                                                        color: "#82869a"
                                                        elide: Text.ElideRight
                                                    }
                                                }

                                                onClicked: {
                                                    dialog.selectedPresetKey = "auto"
                                                    bookletSizePresetPopup.close()
                                                }
                                            }

                                            Rectangle {
                                                Layout.fillWidth: true
                                                Layout.topMargin: 2
                                                Layout.bottomMargin: 2
                                                height: 1
                                                color: "#252734"
                                            }

                                            Repeater {
                                                model: backend.bookletSizePresets

                                                delegate: ItemDelegate {
                                                    id: presetItemDelegate
                                                    objectName: "bookletPresetItem_" + modelData.key
                                                    readonly property bool isSelected: dialog.selectedPresetKey === modelData.key
                                                    Layout.fillWidth: true
                                                    implicitHeight: presetItemCol.implicitHeight + 10
                                                    leftPadding: 10
                                                    rightPadding: 10
                                                    topPadding: 5
                                                    bottomPadding: 5
                                                    hoverEnabled: true

                                                    background: Rectangle {
                                                        radius: Math.min(4, theme.radius)
                                                        color: presetItemDelegate.hovered
                                                               ? "#242736"
                                                               : (presetItemDelegate.isSelected ? "#1d2233" : "transparent")
                                                        border.width: presetItemDelegate.isSelected ? 1 : 0
                                                        border.color: "#3a4566"
                                                    }

                                                    contentItem: ColumnLayout {
                                                        id: presetItemCol
                                                        spacing: 2

                                                        RowLayout {
                                                            Layout.fillWidth: true
                                                            spacing: 8

                                                            Label {
                                                                Layout.fillWidth: true
                                                                text: {
                                                                    var _l = translator.language
                                                                    return qsTr(modelData.name)
                                                                }
                                                                font.pixelSize: 12
                                                                font.weight: presetItemDelegate.isSelected ? Font.DemiBold : Font.Medium
                                                                color: presetItemDelegate.isSelected ? theme.accent : "#ececf2"
                                                                elide: Text.ElideRight
                                                            }

                                                            Label {
                                                                text: dialog.formatPresetDims(modelData.pageWidthMm, modelData.pageHeightMm)
                                                                font.pixelSize: 11
                                                                font.family: "monospace"
                                                                color: presetItemDelegate.isSelected ? "#d6e2ff" : "#aeb4cc"
                                                            }
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: {
                                                                var _l = translator.language
                                                                return qsTr(modelData.standard) + " · " +
                                                                       qsTr("Spread: %1").arg(dialog.formatPresetDims(modelData.spreadWidthMm, modelData.spreadHeightMm))
                                                            }
                                                            font.pixelSize: 10
                                                            color: "#82869a"
                                                            elide: Text.ElideRight
                                                        }
                                                    }

                                                    onClicked: {
                                                        dialog.applySpreadPhysicalSizeMm(modelData.spreadWidthMm,
                                                                                         modelData.spreadHeightMm,
                                                                                         modelData.key)
                                                        bookletSizePresetPopup.close()
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Physical Spread Size W x H [mm | in]
                            Rectangle {
                                height: 28
                                width: spreadSizeRow.implicitWidth + 8
                                radius: Math.min(5, theme.radius)
                                color: "#181920"
                                border.width: 1
                                border.color: "#272934"

                                Row {
                                    id: spreadSizeRow
                                    anchors.centerIn: parent
                                    spacing: 4

                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "W"
                                        font.pixelSize: 10
                                        color: "#808498"
                                    }

                                    Rectangle {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 48
                                        height: 22
                                        radius: Math.min(3, theme.radius)
                                        color: "#101116"
                                        border.width: 1
                                        border.color: spreadWidthInput.activeFocus ? theme.accent : "#272934"

                                        TextInput {
                                            id: spreadWidthInput
                                            objectName: "bookletWidthInput"
                                            property bool cancellingEdit: false
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            anchors.rightMargin: 4
                                            verticalAlignment: TextInput.AlignVCenter
                                            horizontalAlignment: TextInput.AlignHCenter
                                            font.pixelSize: 11
                                            font.family: "monospace"
                                            color: "#f0f1f6"
                                            selectionColor: theme.accent
                                            selectedTextColor: theme.accentForeground
                                            clip: true
                                            selectByMouse: true
                                            validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                            onActiveFocusChanged: if (activeFocus) cancellingEdit = false
                                            onAccepted: {
                                                dialog.applyManualSpreadSize()
                                                focus = false
                                            }
                                            onEditingFinished: if (!cancellingEdit) dialog.applyManualSpreadSize()
                                            Keys.onEscapePressed: {
                                                cancellingEdit = true
                                                dialog.syncNumericInputs(true)
                                                focus = false
                                                cancellingEdit = false
                                            }
                                        }
                                    }

                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "×"
                                        font.pixelSize: 11
                                        color: "#8c8e9b"
                                    }

                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "H"
                                        font.pixelSize: 10
                                        color: "#808498"
                                    }

                                    Rectangle {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 48
                                        height: 22
                                        radius: Math.min(3, theme.radius)
                                        color: "#101116"
                                        border.width: 1
                                        border.color: spreadHeightInput.activeFocus ? theme.accent : "#272934"

                                        TextInput {
                                            id: spreadHeightInput
                                            objectName: "bookletHeightInput"
                                            property bool cancellingEdit: false
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            anchors.rightMargin: 4
                                            verticalAlignment: TextInput.AlignVCenter
                                            horizontalAlignment: TextInput.AlignHCenter
                                            font.pixelSize: 11
                                            font.family: "monospace"
                                            color: "#f0f1f6"
                                            selectionColor: theme.accent
                                            selectedTextColor: theme.accentForeground
                                            clip: true
                                            selectByMouse: true
                                            validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                            onActiveFocusChanged: if (activeFocus) cancellingEdit = false
                                            onAccepted: {
                                                dialog.applyManualSpreadSize()
                                                focus = false
                                            }
                                            onEditingFinished: if (!cancellingEdit) dialog.applyManualSpreadSize()
                                            Keys.onEscapePressed: {
                                                cancellingEdit = true
                                                dialog.syncNumericInputs(true)
                                                focus = false
                                                cancellingEdit = false
                                            }
                                        }
                                    }

                                    AppButton {
                                        objectName: "bookletSwapDimsBtn"
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "⇄"
                                        variant: "ghost"
                                        compact: true
                                        iconOnly: true
                                        implicitHeight: 22
                                        tooltipText: qsTr("Swap width and height")
                                        onClicked: dialog.swapSpreadDimensions()
                                    }

                                    AppButton {
                                        objectName: "bookletUnitMmBtn"
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "mm"
                                        variant: "segment"
                                        compact: true
                                        implicitHeight: 22
                                        active: backend.cropUnit === "mm"
                                        onClicked: backend.cropUnit = "mm"
                                    }

                                    AppButton {
                                        objectName: "bookletUnitInBtn"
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

                                Label {
                                    id: pageSizeReadoutLabel
                                    objectName: "bookletPageSizeReadout"
                                    width: dialog.wideInspectorLayout
                                           ? geomCol.width
                                           : Math.min(geomCol.width, Math.ceil(pageSizeReadoutMetrics.advanceWidth) + 2)
                                    wrapMode: Text.WordWrap
                                    font.pixelSize: 11
                                    color: dialog.rotationParityMismatch
                                           ? "#f0999f"
                                           : (dialog.autoCropNoticeKey.length > 0 ? "#c8a978" : "#8fb3f2")
                                    text: {
                                        var _l = translator.language
                                        var _u = backend.cropUnit
                                        if (dialog.rotationParityMismatch)
                                            return qsTr("Front and Back have mismatched 90° orientation — rotate one side to match.")
                                        if (dialog.autoCropNoticeKey === "preset_exceeds")
                                            return qsTr("Preset exceeds scanned sheet size; fitted to sheet bounds.")
                                        if (dialog.autoCropNoticeKey === "no_margins")
                                            return qsTr("No smaller outer margins detected.")
                                        return qsTr("Page: %1").arg(dialog.formattedSinglePageSize())
                                    }

                                    TextMetrics {
                                        id: pageSizeReadoutMetrics
                                        font: pageSizeReadoutLabel.font
                                        text: pageSizeReadoutLabel.text
                                    }
                                }
                            }

                            // Group 3: Exact Fold % + Nudge + Center Trim Slider + Exact mm Input
                            Flow {
                                Layout.fillWidth: true
                                spacing: 10

                                Rectangle {
                                    height: 28
                                    width: foldRow.implicitWidth + 8
                                    radius: Math.min(5, theme.radius)
                                    color: "#181920"
                                    border.width: 1
                                    border.color: "#272934"

                                    Row {
                                        id: foldRow
                                        anchors.centerIn: parent
                                        spacing: 3

                                        Label {
                                            anchors.verticalCenter: parent.verticalCenter
                                            leftPadding: 2
                                            rightPadding: 2
                                            text: qsTr("Fold")
                                            font.pixelSize: 11
                                            color: "#aeb2c4"
                                        }

                                        AppButton {
                                            objectName: "bookletFoldDecBtn"
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "−"
                                            variant: "ghost"
                                            compact: true
                                            iconOnly: true
                                            implicitHeight: 22
                                            tooltipText: qsTr("Nudge fold left")
                                            onClicked: dialog.nudgeFoldPct(-0.2)
                                        }

                                        Rectangle {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 46
                                            height: 22
                                            radius: Math.min(3, theme.radius)
                                            color: "#101116"
                                            border.width: 1
                                            border.color: foldInput.activeFocus ? theme.accent : "#272934"

                                            TextInput {
                                                id: foldInput
                                                objectName: "bookletFoldInput"
                                                property bool cancellingEdit: false
                                                anchors.fill: parent
                                                anchors.leftMargin: 3
                                                anchors.rightMargin: 3
                                                verticalAlignment: TextInput.AlignVCenter
                                                horizontalAlignment: TextInput.AlignHCenter
                                                font.pixelSize: 11
                                                font.family: "monospace"
                                                color: "#f0f1f6"
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                clip: true
                                                selectByMouse: true
                                                validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                                onActiveFocusChanged: if (activeFocus) cancellingEdit = false
                                                onAccepted: {
                                                    dialog.applyManualFoldInput()
                                                    focus = false
                                                }
                                                onEditingFinished: if (!cancellingEdit) dialog.applyManualFoldInput()
                                                Keys.onEscapePressed: {
                                                    cancellingEdit = true
                                                    dialog.syncNumericInputs(true)
                                                    focus = false
                                                    cancellingEdit = false
                                                }
                                            }
                                        }

                                        Label {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "%"
                                            font.pixelSize: 11
                                            font.family: "monospace"
                                            color: "#9aa0b4"
                                        }

                                        AppButton {
                                            objectName: "bookletFoldIncBtn"
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "+"
                                            variant: "ghost"
                                            compact: true
                                            iconOnly: true
                                            implicitHeight: 22
                                            tooltipText: qsTr("Nudge fold right")
                                            onClicked: dialog.nudgeFoldPct(0.2)
                                        }
                                    }
                                }

                                RowLayout {
                                    height: 28
                                    width: dialog.wideInspectorLayout ? geomCol.width : implicitWidth
                                    spacing: 6

                                    Label {
                                        Layout.alignment: Qt.AlignVCenter
                                        text: qsTr("Center Trim")
                                        font.pixelSize: 11
                                        color: "#aeb2c4"
                                    }

                                    Slider {
                                        id: gutterSlider
                                        objectName: "bookletGutterSlider"
                                        Layout.alignment: Qt.AlignVCenter
                                        Layout.fillWidth: dialog.wideInspectorLayout
                                        Layout.minimumWidth: 48
                                        Layout.preferredWidth: dialog.wideInspectorLayout ? 90 : 135
                                        from: 0.0
                                        to: 10.0
                                        stepSize: 0.5
                                        value: Math.min(10.0, dialog.gutterTrimMm)
                                        onMoved: {
                                            dialog.clearNumericFocus()
                                            dialog.gutterTrimMm = value
                                        }
                                    }

                                    Rectangle {
                                        Layout.alignment: Qt.AlignVCenter
                                        width: 42
                                        height: 22
                                        radius: Math.min(3, theme.radius)
                                        color: "#101116"
                                        border.width: 1
                                        border.color: gutterInput.activeFocus ? theme.accent : "#272934"

                                        TextInput {
                                            id: gutterInput
                                            objectName: "bookletGutterInput"
                                            property bool cancellingEdit: false
                                            anchors.fill: parent
                                            anchors.leftMargin: 3
                                            anchors.rightMargin: 3
                                            verticalAlignment: TextInput.AlignVCenter
                                            horizontalAlignment: TextInput.AlignHCenter
                                            font.pixelSize: 11
                                            font.family: "monospace"
                                            color: "#f0f1f6"
                                            selectionColor: theme.accent
                                            selectedTextColor: theme.accentForeground
                                            clip: true
                                            selectByMouse: true
                                            validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,1})?$/ }
                                            onActiveFocusChanged: if (activeFocus) cancellingEdit = false
                                            onAccepted: {
                                                dialog.applyManualGutterInput()
                                                focus = false
                                            }
                                            onEditingFinished: if (!cancellingEdit) dialog.applyManualGutterInput()
                                            Keys.onEscapePressed: {
                                                cancellingEdit = true
                                                dialog.syncNumericInputs(true)
                                                focus = false
                                                cancellingEdit = false
                                            }
                                        }
                                    }

                                    Label {
                                        Layout.alignment: Qt.AlignVCenter
                                        text: "mm"
                                        font.pixelSize: 11
                                        font.family: "monospace"
                                        color: "#9aa0b4"
                                    }
                                }
                            }

                            Label {
                                visible: dialog.wideInspectorLayout
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                wrapMode: Text.WordWrap
                                font.pixelSize: 10
                                color: "#787c92"
                                text: qsTr("Drag box to move, edges to crop, center line to adjust fold. Right-drag or Ctrl+wheel to pan and zoom.")
                            }
                        }
                    }
                }
            }

            // =================================================================
            // STEP 2: VERIFY ORDER & SPLIT (Large 2x2 Corner Output Previews)
            // =================================================================
            Flickable {
                id: step2Flick
                objectName: "bookletStep2Flick"
                visible: dialog.currentStep === 1 && !!dialog.previewState.valid
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: step2Pane.implicitHeight
                flickableDirection: Flickable.VerticalFlick
                interactive: contentHeight > height + 2
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ScrollBar { policy: step2Flick.contentHeight > step2Flick.height + 2 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

                ColumnLayout {
                    id: step2Pane
                    objectName: "bookletStep2Pane"
                    width: step2Flick.width
                    spacing: 10

                    GridLayout {
                        id: step2Grid
                        objectName: "bookletStep2Grid"
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 12

                        Repeater {
                            model: dialog.previewState.cornerPages || []

                            delegate: Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.minimumHeight: 110
                                Layout.preferredHeight: Math.max(150, (step2Flick.height - 130) * 0.48)
                                radius: Math.min(6, theme.radius)
                                color: "#111218"
                                border.width: 1
                                border.color: "#242634"
                                clip: true

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    spacing: 5

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Label {
                                            text: qsTr("Page %1").arg(modelData.pageNumber || 1)
                                            font.pixelSize: 12
                                            font.weight: Font.DemiBold
                                            color: "#9db4ff"
                                        }

                                        Item { Layout.fillWidth: true }

                                        Label {
                                            font.pixelSize: 10
                                            color: "#8b90a6"
                                            text: {
                                                var _l = translator.language
                                                var pNum = modelData.pageNumber || 0
                                                var total = dialog.previewState.outputPageCount || 0
                                                if (pNum === 1)
                                                    return qsTr("Front Cover")
                                                if (pNum === total && total > 0)
                                                    return qsTr("Back Cover")
                                                return modelData.isBack
                                                       ? qsTr("Side %1 · Back").arg(modelData.sourceSideNumber || 1)
                                                       : qsTr("Side %1 · Front").arg(modelData.sourceSideNumber || 1)
                                            }
                                        }
                                    }

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        radius: 4
                                        color: "#0b0c10"
                                        clip: true

                                        Image {
                                            anchors.fill: parent
                                            anchors.margins: 6
                                            fillMode: Image.PreserveAspectFit
                                            asynchronous: false
                                            cache: true
                                            sourceSize: Qt.size(560, 560)
                                            source: modelData.url || ""
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Order Calibration Bar
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8

                        AppButton {
                            objectName: "bookletOuterOrderBtn"
                            compact: true
                            variant: "secondary"
                            text: dialog.outerFirst
                                  ? qsTr("Order: Outer → Center")
                                  : qsTr("Order: Center → Outer")
                            onClicked: {
                                dialog.outerFirst = !dialog.outerFirst
                                dialog.refreshPreview()
                            }
                        }

                        AppButton {
                            objectName: "bookletSwapSidesBtn"
                            compact: true
                            variant: "secondary"
                            active: dialog.swapFrontBack
                            text: qsTr("Swap Front / Back")
                            onClicked: {
                                dialog.swapFrontBack = !dialog.swapFrontBack
                                dialog.refreshPreview()
                            }
                        }

                        AppButton {
                            objectName: "bookletAdvancedBtn"
                            compact: true
                            variant: "ghost"
                            text: (dialog.advancedExpanded
                                   ? "▾ "
                                   : (Qt.application.layoutDirection === Qt.RightToLeft ? "◂ " : "▸ ")) +
                                  qsTr("Advanced Options")
                            onClicked: dialog.advancedExpanded = !dialog.advancedExpanded
                        }
                    }

                    // Collapsible Advanced Imposition Options
                    Rectangle {
                        visible: dialog.advancedExpanded
                        Layout.fillWidth: true
                        implicitHeight: advCol.implicitHeight + 16
                        radius: Math.min(5, theme.radius)
                        color: "#111218"
                        border.width: 1
                        border.color: "#242634"

                        ColumnLayout {
                            id: advCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 8

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4

                                GridLayout {
                                    Layout.fillWidth: true
                                    columns: dialog.width >= 740 ? 2 : 1
                                    columnSpacing: 8
                                    rowSpacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Input Page Pairing")
                                        font.pixelSize: 11
                                        color: "#b4b6c6"
                                        elide: Text.ElideRight
                                    }

                                    Rectangle {
                                        height: 26
                                        implicitWidth: passModeRow.implicitWidth + 6
                                        radius: Math.min(5, theme.radius)
                                        color: "#181920"
                                        border.width: 1
                                        border.color: "#272934"

                                        Row {
                                            id: passModeRow
                                            anchors.centerIn: parent
                                            spacing: 2

                                            AppButton {
                                                text: qsTr("Paired (F1, B1, F2, B2)")
                                                variant: "segment"
                                                compact: true
                                                implicitHeight: 20
                                                active: dialog.duplex
                                                onClicked: {
                                                    dialog.duplex = true
                                                    dialog.refreshPreview()
                                                }
                                            }
                                            AppButton {
                                                text: qsTr("Unpaired (Fronts, then Backs)")
                                                variant: "segment"
                                                compact: true
                                                implicitHeight: 20
                                                active: !dialog.duplex
                                                onClicked: {
                                                    dialog.duplex = false
                                                    dialog.refreshPreview()
                                                }
                                            }
                                        }
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Keep Paired for duplex scanners and Papertray's guided Scan Backs. Use Unpaired only for uncombined imported scans.")
                                    font.pixelSize: 10
                                    color: "#7f8398"
                                    wrapMode: Text.WordWrap
                                }
                            }

                            RowLayout {
                                visible: !dialog.duplex
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Reverse back pass order")
                                    font.pixelSize: 11
                                    color: "#b4b6c6"
                                }

                                AppSwitch {
                                    id: reverseBackSwitch
                                    checked: dialog.reverseBackPass
                                    onToggled: {
                                        dialog.reverseBackPass = checked
                                        dialog.refreshPreview()
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Reading Direction")
                                    font.pixelSize: 11
                                    color: "#b4b6c6"
                                }

                                Rectangle {
                                    height: 26
                                    implicitWidth: dirRow.implicitWidth + 6
                                    radius: Math.min(5, theme.radius)
                                    color: "#181920"
                                    border.width: 1
                                    border.color: "#272934"

                                    Row {
                                        id: dirRow
                                        anchors.centerIn: parent
                                        spacing: 2

                                        AppButton {
                                            text: qsTr("Left → Right")
                                            variant: "segment"
                                            compact: true
                                            implicitHeight: 20
                                            active: !dialog.rtl
                                            onClicked: {
                                                dialog.rtl = false
                                                dialog.refreshPreview()
                                            }
                                        }
                                        AppButton {
                                            text: qsTr("Right → Left")
                                            variant: "segment"
                                            compact: true
                                            implicitHeight: 20
                                            active: dialog.rtl
                                            onClicked: {
                                                dialog.rtl = true
                                                dialog.refreshPreview()
                                            }
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Remove trailing blank pages")
                                    font.pixelSize: 11
                                    color: "#b4b6c6"
                                }

                                AppSwitch {
                                    id: removeBlanksSwitch
                                    checked: dialog.removeTrailingBlanks
                                    onToggled: {
                                        dialog.removeTrailingBlanks = checked
                                        dialog.refreshPreview()
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    footer: Rectangle {
        implicitHeight: 54
        color: "#15161d"
        radius: Math.min(8, theme.radius)

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: "#242632"
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Applies to current document · Undo with Ctrl+Z")
                font.pixelSize: 11
                color: "#7c7f92"
                elide: Text.ElideRight
            }

            AppButton {
                objectName: "bookletBackStepBtn"
                visible: dialog.currentStep === 1 && !!dialog.previewState.valid
                text: qsTr("← Back")
                variant: "secondary"
                onClicked: dialog.currentStep = 0
            }

            AppButton {
                text: qsTr("Cancel")
                variant: "secondary"
                onClicked: dialog.reject()
            }

            AppButton {
                objectName: "bookletNextStepBtn"
                visible: dialog.currentStep === 0 && !!dialog.previewState.valid
                enabled: !dialog.detecting && !dialog.autoCropping
                text: qsTr("Next: Verify Order →")
                variant: "primary"
                onClicked: {
                    dialog.clearNumericFocus()
                    dialog.currentStep = 1
                    dialog.refreshPreview()
                }
            }

            AppButton {
                objectName: "bookletApplyBtn"
                visible: dialog.currentStep === 1 || !dialog.previewState.valid
                text: qsTr("Split & Reorder")
                variant: "primary"
                enabled: !backend.busy && !dialog.detecting && !dialog.autoCropping && !!dialog.previewState.valid
                onClicked: {
                    dialog.saveCalibrationToSession()
                    var opts = dialog.currentOptionsMap()
                    dialog.accept()
                    backend.unfoldBooklet(opts)
                }
            }
        }
    }
}
