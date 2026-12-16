import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "presetEditorDialog"
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 32 : 520, 520)
    height: Math.min(parent ? parent.height - 32 : 700,
                     editorHeader.implicitHeight + editorFooter.implicitHeight + editorLayout.implicitHeight + 28)
    Material.theme: Material.Dark
    Material.background: "#15161d"
    Material.roundedScale: theme.radius
    padding: 0
    topPadding: 0
    bottomPadding: 0

    property string editingProfileId: ""

    property bool useSource: true
    property bool useDuplex: false
    property bool useMode: true
    property bool useDpi: true
    property bool usePageSize: false
    property bool useEnhance: true
    property bool useAutoCrop: true
    property bool useAutoDeskew: true
    property bool useSkipBlanks: true

    property string valSource: "ADF"
    property int valDuplex: 0
    property string valMode: "Color"
    property int valDpi: 300
    property string valPageSize: "Auto"
    property string valEnhance: "none"
    property bool valAutoCrop: false
    property bool valAutoDeskew: true
    property bool valSkipBlanks: false

    readonly property int selectedParamCount:
        (useSource ? 1 : 0) + (useDuplex ? 1 : 0) + (useMode ? 1 : 0) +
        (useDpi ? 1 : 0) + (usePageSize ? 1 : 0) + (useEnhance ? 1 : 0) +
        (useAutoCrop ? 1 : 0) + (useAutoDeskew ? 1 : 0) + (useSkipBlanks ? 1 : 0)

    readonly property var resolutionOptions: {
        var seen = {}
        var out = []
        function pushUnique(v) {
            var n = Number(v)
            if (n > 0 && !seen[n]) {
                seen[n] = true
                out.push(n)
            }
        }
        var defaults = [150, 200, 300, 600]
        for (var i = 0; i < defaults.length; ++i)
            pushUnique(defaults[i])
        var hw = backend.availableResolutions || []
        for (var j = 0; j < hw.length; ++j)
            pushUnique(hw[j])
        pushUnique(valDpi)
        out.sort(function(a, b) { return a - b })
        return out
    }

    readonly property var pageSizeOptions: {
        var list = ["Auto", "Letter", "Legal", "A4", "A5", "A6", "B5", "A3", "Env10", "Env9", "Env6_75", "Env6x9", "DL", "C5", "C6"]
        if (valPageSize.length > 0 && list.indexOf(valPageSize) < 0)
            list.push(valPageSize)
        return list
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

    function enhanceDisplayLabel(mode) {
        if (mode === "document")
            return qsTr("Whiten")
        if (mode === "bw")
            return qsTr("Crisp B&W")
        return qsTr("Original")
    }

    function buildVerboseSummary() {
        var _l = translator.language
        var parts = []
        if (useSource)
            parts.push(valSource === "Flatbed" ? qsTr("Flatbed") : qsTr("ADF"))
        if (useDuplex)
            parts.push(valDuplex > 0 ? qsTr("2-Sided") : qsTr("1-Sided"))
        if (useMode)
            parts.push(valMode === "Gray" ? qsTr("Gray") : qsTr("Color"))
        if (useDpi)
            parts.push(valDpi + " DPI")
        if (usePageSize)
            parts.push(dialog.pageSizeDisplayLabel(valPageSize))
        if (useEnhance)
            parts.push(enhanceDisplayLabel(valEnhance))
        if (useAutoCrop)
            parts.push(valAutoCrop ? qsTr("Auto-Crop") : qsTr("Auto-Crop: Off"))
        if (useAutoDeskew)
            parts.push(valAutoDeskew ? qsTr("Deskew") : qsTr("Deskew: Off"))
        if (useSkipBlanks)
            parts.push(valSkipBlanks ? qsTr("Skip Blanks") : qsTr("Skip Blanks: Off"))
        return parts.join(" · ")
    }

    function seedDefaultsFromLive() {
        valSource = backend.scanSource === "Flatbed" ? "Flatbed" : "ADF"
        valDuplex = backend.manualDuplexMode ? 1 : 0
        valMode = backend.scanMode === "Gray" ? "Gray" : "Color"
        valDpi = backend.scanDpi > 0 ? backend.scanDpi : 300
        valPageSize = backend.pageSize.length > 0 ? backend.pageSize : "Auto"
        valEnhance = backend.defaultEnhanceMode.length > 0 ? backend.defaultEnhanceMode : "none"
        valAutoCrop = backend.autoCrop
        valAutoDeskew = backend.autoDeskew
        valSkipBlanks = backend.skipBlankPages
    }

    function loadProfileValues(p) {
        seedDefaultsFromLive()
        var src = (p && p.scanSource) ? p.scanSource : ""
        useSource = src.length > 0
        if (useSource)
            valSource = src

        var dm = (p && p.duplexMode !== undefined) ? Number(p.duplexMode) : -1
        useDuplex = dm >= 0
        if (useDuplex)
            valDuplex = dm > 0 ? 1 : 0

        var md = (p && p.scanMode) ? p.scanMode : ""
        useMode = md.length > 0
        if (useMode)
            valMode = md

        var dp = (p && p.scanDpi) ? Number(p.scanDpi) : 0
        useDpi = dp > 0
        if (useDpi)
            valDpi = dp

        var ps = (p && p.pageSize) ? p.pageSize : ""
        usePageSize = ps.length > 0
        if (usePageSize)
            valPageSize = ps

        var enh = (p && p.enhanceMode) ? p.enhanceMode : ""
        useEnhance = enh.length > 0
        if (useEnhance)
            valEnhance = enh

        var ac = (p && p.autoCrop !== undefined) ? Number(p.autoCrop) : -1
        useAutoCrop = ac >= 0
        if (useAutoCrop)
            valAutoCrop = ac !== 0

        var ad = (p && p.autoDeskew !== undefined) ? Number(p.autoDeskew) : -1
        useAutoDeskew = ad >= 0
        if (useAutoDeskew)
            valAutoDeskew = ad !== 0

        var sb = (p && p.skipBlankPages !== undefined) ? Number(p.skipBlankPages) : -1
        useSkipBlanks = sb >= 0
        if (useSkipBlanks)
            valSkipBlanks = sb !== 0
    }

    function openNew(processingOnly) {
        editingProfileId = ""
        presetNameField.text = ""
        seedDefaultsFromLive()
        if (processingOnly === true) {
            useSource = false
            useDuplex = false
            useMode = false
            useDpi = false
            usePageSize = false
            useEnhance = true
            useAutoCrop = true
            useAutoDeskew = true
            useSkipBlanks = true
        } else {
            useSource = true
            useDuplex = backend.scanSource === "ADF"
            useMode = true
            useDpi = true
            usePageSize = backend.pageSize !== "Auto"
            useEnhance = true
            useAutoCrop = true
            useAutoDeskew = true
            useSkipBlanks = true
        }
        dpiCombo.syncIndex()
        pageSizeCombo.syncIndex()
        open()
        presetNameField.focusInput()
    }

    function openEdit(profile) {
        editingProfileId = (profile && profile.id) ? profile.id : ""
        presetNameField.text = (profile && profile.name) ? profile.name : ""
        loadProfileValues(profile)
        dpiCombo.syncIndex()
        pageSizeCombo.syncIndex()
        open()
        presetNameField.focusInput()
    }

    function openDuplicate(profile) {
        var _l = translator.language
        editingProfileId = ""
        var baseName = ""
        if (profile && profile.name)
            baseName = profile.builtIn ? qsTr(profile.name) : profile.name
        presetNameField.text = baseName.length > 0 ? (baseName + " (" + qsTr("Custom") + ")") : ""
        loadProfileValues(profile)
        dpiCombo.syncIndex()
        pageSizeCombo.syncIndex()
        open()
        presetNameField.focusInput()
    }

    function setAllCapture(on) {
        useSource = on
        useDuplex = on
        useMode = on
        useDpi = on
        usePageSize = on
    }

    function setAllProcessing(on) {
        useEnhance = on
        useAutoCrop = on
        useAutoDeskew = on
        useSkipBlanks = on
    }

    function saveIfValid() {
        var cleanName = presetNameField.text.trim()
        if (cleanName.length === 0 || selectedParamCount === 0)
            return
        var spec = {
            id: editingProfileId,
            name: cleanName,
            scanSource: useSource ? valSource : "",
            duplexMode: useDuplex ? valDuplex : -1,
            scanMode: useMode ? valMode : "",
            scanDpi: useDpi ? valDpi : 0,
            pageSize: usePageSize ? valPageSize : "",
            enhanceMode: useEnhance ? valEnhance : "",
            autoCrop: useAutoCrop ? (valAutoCrop ? 1 : 0) : -1,
            autoDeskew: useAutoDeskew ? (valAutoDeskew ? 1 : 0) : -1,
            skipBlankPages: useSkipBlanks ? (valSkipBlanks ? 1 : 0) : -1
        }
        if (backend.saveScanProfile(spec))
            dialog.accept()
    }

    component SegmentedPill: Rectangle {
        id: segPill
        property var options: [] // [{ label: string, value: var }]
        property var currentValue: ""
        signal picked(var val)

        height: 28
        implicitWidth: segRow.implicitWidth + 6
        radius: Math.min(5, theme.radius)
        color: "#181920"
        border.width: 1
        border.color: "#272934"

        Row {
            id: segRow
            anchors.centerIn: parent
            spacing: 2

            Repeater {
                model: segPill.options
                delegate: AppButton {
                    text: modelData.label
                    variant: "segment"
                    compact: true
                    implicitHeight: 22
                    active: segPill.currentValue === modelData.value
                    onClicked: segPill.picked(modelData.value)
                }
            }
        }
    }

    component ParamRow: RowLayout {
        id: pRow
        property bool checked: false
        property string title: ""
        signal toggled(bool nowChecked)
        default property alias controlData: controlHost.data

        Layout.fillWidth: true
        Layout.preferredHeight: 32
        spacing: 10

        MouseArea {
            id: labelClickArea
            Layout.preferredWidth: 148
            Layout.fillHeight: true
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: pRow.toggled(!pRow.checked)

            RowLayout {
                anchors.fill: parent
                spacing: 8

                Rectangle {
                    width: 16
                    height: 16
                    radius: Math.min(3, theme.radius)
                    color: pRow.checked ? theme.accent : "#121319"
                    border.width: 1
                    border.color: pRow.checked
                                  ? theme.accent
                                  : (labelClickArea.containsMouse ? "#52566b" : "#343747")

                    Label {
                        visible: pRow.checked
                        anchors.centerIn: parent
                        text: "✓"
                        font.pixelSize: 11
                        font.weight: Font.Bold
                        color: theme.accentForeground
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: pRow.title
                    font.pixelSize: 12
                    font.weight: pRow.checked ? Font.Medium : Font.Normal
                    color: pRow.checked ? "#e8e9f0" : (labelClickArea.containsMouse ? "#b8bac8" : "#868999")
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 28

            Rectangle {
                visible: !pRow.checked
                anchors.fill: parent
                radius: Math.min(4, theme.radius)
                color: keepMouse.containsMouse ? "#1a1b24" : "#111218"
                border.width: 1
                border.color: keepMouse.containsMouse ? "#323444" : "#222430"

                Label {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    text: qsTr("Keep current")
                    font.pixelSize: 11
                    color: keepMouse.containsMouse ? "#a8aab8" : "#6b6d7e"
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: keepMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: pRow.toggled(true)
                }
            }

            RowLayout {
                id: controlHost
                visible: pRow.checked
                anchors.fill: parent
                spacing: 6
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
        id: editorHeader
        implicitHeight: headerCol.implicitHeight + 22

        ColumnLayout {
            id: headerCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 3

            Label {
                Layout.fillWidth: true
                text: dialog.editingProfileId.length > 0 ? qsTr("Edit Scan Preset") : qsTr("New Scan Preset")
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: "#f2f2f6"
                elide: Text.ElideRight
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Only checked parameters change when switching to this preset. Unchecked ones stay as-is.")
                font.pixelSize: 11
                color: "#8b8d9c"
                wrapMode: Text.WordWrap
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

    contentItem: Flickable {
        id: editorFlick
        clip: true
        leftMargin: 18
        rightMargin: 8
        topMargin: 14
        bottomMargin: 14
        contentWidth: width - 26
        contentHeight: editorLayout.implicitHeight
        flickableDirection: Flickable.VerticalFlick
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: editorLayout
            width: editorFlick.width - 26
            spacing: 10

            AppField {
                id: presetNameField
                Layout.fillWidth: true
                label: qsTr("Preset Name")
                placeholderText: qsTr("e.g. Receipts — Auto-Crop Color")
                onAccepted: dialog.saveIfValid()
            }

            // Group 1: Capture Parameters
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 6

                Label {
                    text: qsTr("Capture Parameters")
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    color: "#b4b6c4"
                }

                Item { Layout.fillWidth: true }

                AppButton {
                    text: qsTr("All")
                    variant: "ghost"
                    compact: true
                    implicitHeight: 22
                    onClicked: dialog.setAllCapture(true)
                }

                AppButton {
                    text: qsTr("None")
                    variant: "ghost"
                    compact: true
                    implicitHeight: 22
                    onClicked: dialog.setAllCapture(false)
                }
            }

            ParamRow {
                title: qsTr("Source")
                checked: dialog.useSource
                onToggled: function(v) { dialog.useSource = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Flatbed"), value: "Flatbed" },
                        { label: qsTr("ADF"), value: "ADF" }
                    ]
                    currentValue: dialog.valSource
                    onPicked: function(v) { dialog.valSource = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Sides")
                checked: dialog.useDuplex
                onToggled: function(v) { dialog.useDuplex = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("1-Sided"), value: 0 },
                        { label: qsTr("2-Sided"), value: 1 }
                    ]
                    currentValue: dialog.valDuplex
                    onPicked: function(v) { dialog.valDuplex = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Color Mode")
                checked: dialog.useMode
                onToggled: function(v) { dialog.useMode = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Color"), value: "Color" },
                        { label: qsTr("Gray"), value: "Gray" }
                    ]
                    currentValue: dialog.valMode
                    onPicked: function(v) { dialog.valMode = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Resolution")
                checked: dialog.useDpi
                onToggled: function(v) { dialog.useDpi = v }

                AppCombo {
                    id: dpiCombo
                    compact: true
                    implicitWidth: 118
                    model: {
                        var list = dialog.resolutionOptions
                        var labels = []
                        for (var i = 0; i < list.length; ++i)
                            labels.push(list[i] + " DPI")
                        return labels
                    }
                    function syncIndex() {
                        var list = dialog.resolutionOptions
                        var idx = list.indexOf(dialog.valDpi)
                        currentIndex = idx >= 0 ? idx : 0
                    }
                    onModelChanged: syncIndex()
                    onActivated: function(idx) {
                        var list = dialog.resolutionOptions
                        if (idx >= 0 && idx < list.length)
                            dialog.valDpi = list[idx]
                    }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Page Size")
                checked: dialog.usePageSize
                onToggled: function(v) { dialog.usePageSize = v }

                AppCombo {
                    id: pageSizeCombo
                    compact: true
                    implicitWidth: 148
                    popupMinWidth: 190
                    model: {
                        var _l = translator.language
                        var keys = dialog.pageSizeOptions
                        var out = []
                        for (var i = 0; i < keys.length; ++i)
                            out.push(dialog.pageSizeDisplayLabel(keys[i]))
                        return out
                    }
                    function syncIndex() {
                        var idx = dialog.pageSizeOptions.indexOf(dialog.valPageSize)
                        currentIndex = idx >= 0 ? idx : 0
                    }
                    onModelChanged: syncIndex()
                    onActivated: function(idx) {
                        var keys = dialog.pageSizeOptions
                        if (idx >= 0 && idx < keys.length)
                            dialog.valPageSize = keys[idx]
                    }
                }
                Item { Layout.fillWidth: true }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                height: 1
                color: "#242634"
            }

            // Group 2: Auto-Processing
            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Auto-Processing")
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    color: "#b4b6c4"
                }

                Item { Layout.fillWidth: true }

                AppButton {
                    text: qsTr("All")
                    variant: "ghost"
                    compact: true
                    implicitHeight: 22
                    onClicked: dialog.setAllProcessing(true)
                }

                AppButton {
                    text: qsTr("None")
                    variant: "ghost"
                    compact: true
                    implicitHeight: 22
                    onClicked: dialog.setAllProcessing(false)
                }
            }

            ParamRow {
                title: qsTr("Tone Enhancement")
                checked: dialog.useEnhance
                onToggled: function(v) { dialog.useEnhance = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Original"), value: "none" },
                        { label: qsTr("Whiten"), value: "document" },
                        { label: qsTr("Crisp B&W"), value: "bw" }
                    ]
                    currentValue: dialog.valEnhance
                    onPicked: function(v) { dialog.valEnhance = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Auto-Crop")
                checked: dialog.useAutoCrop
                onToggled: function(v) { dialog.useAutoCrop = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Off"), value: false },
                        { label: qsTr("On"), value: true }
                    ]
                    currentValue: dialog.valAutoCrop
                    onPicked: function(v) { dialog.valAutoCrop = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Auto-Deskew")
                checked: dialog.useAutoDeskew
                onToggled: function(v) { dialog.useAutoDeskew = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Off"), value: false },
                        { label: qsTr("On"), value: true }
                    ]
                    currentValue: dialog.valAutoDeskew
                    onPicked: function(v) { dialog.valAutoDeskew = v }
                }
                Item { Layout.fillWidth: true }
            }

            ParamRow {
                title: qsTr("Skip Blank Pages")
                checked: dialog.useSkipBlanks
                onToggled: function(v) { dialog.useSkipBlanks = v }

                SegmentedPill {
                    options: [
                        { label: qsTr("Off"), value: false },
                        { label: qsTr("On"), value: true }
                    ]
                    currentValue: dialog.valSkipBlanks
                    onPicked: function(v) { dialog.valSkipBlanks = v }
                }
                Item { Layout.fillWidth: true }
            }

            // Live Summary Preview Box
            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 4
                implicitHeight: summaryLabel.implicitHeight + 16
                radius: Math.min(5, theme.radius)
                color: "#111219"
                border.width: 1
                border.color: dialog.selectedParamCount > 0 ? "#252734" : "#554222"

                Label {
                    id: summaryLabel
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    text: dialog.selectedParamCount > 0
                          ? qsTr("Applies %1 of 9 settings: %2")
                                .arg(dialog.selectedParamCount)
                                .arg(dialog.buildVerboseSummary())
                          : qsTr("Check at least one parameter to include in this preset.")
                    font.pixelSize: 11
                    color: dialog.selectedParamCount > 0 ? "#a4a7b8" : "#d4a656"
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    footer: Rectangle {
        id: editorFooter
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

            Item { Layout.fillWidth: true }

            AppButton {
                text: qsTr("Cancel")
                variant: "secondary"
                onClicked: dialog.reject()
            }

            AppButton {
                text: qsTr("Save")
                variant: "primary"
                enabled: presetNameField.text.trim().length > 0 && dialog.selectedParamCount > 0
                onClicked: dialog.saveIfValid()
            }
        }
    }
}
