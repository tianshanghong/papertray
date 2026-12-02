import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 32 : 580, 580)
    height: Math.min(parent ? parent.height - 32 : 700, formLayout.implicitHeight + 130)
    title: qsTr("Settings")
    Material.theme: Material.Dark
    Material.background: "#15161d"
    Material.roundedScale: theme.radius
    padding: 0
    topPadding: 0
    bottomPadding: 0

    background: Rectangle {
        color: "#15161d"
        border.width: 1
        border.color: "#2b2d3b"
        radius: Math.min(8, theme.radius)
    }

    header: Item {
        implicitHeight: 50

        Label {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            text: dialog.title
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: "#f2f2f6"
            elide: Text.ElideRight
        }

        Rectangle {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: "#242632"
        }
    }

    readonly property var enhanceModeKeys: ["none", "document", "bw"]
    readonly property var cleanModeKeys: ["off", "ocr", "final"]
    readonly property var optimizeKeys: [0, 1, 2, 3]
    readonly property var aiProviderKeys: ["auto", "agy", "claude", "codex", "openai"]
    property string selectedEnhanceMode: "none"
    property string selectedCleanMode: "ocr"
    property int selectedOptimizeLevel: 1
    property string selectedAiProvider: "auto"
    property string selectedOcrLangString: "eng"
    property bool showLangBrowser: false
    property string langFilterText: ""

    function filteredCatalogLangs(filter, catalog) {
        var f = (filter || "").trim().toLowerCase()
        var items = catalog || []
        if (f.length === 0)
            return items
        var matched = []
        for (var i = 0; i < items.length; ++i) {
            var it = items[i]
            if (it.code.toLowerCase().indexOf(f) >= 0 ||
                it.nativeName.toLowerCase().indexOf(f) >= 0 ||
                it.englishName.toLowerCase().indexOf(f) >= 0) {
                matched.push(it)
            }
        }
        return matched
    }

    function parseOcrLangCodes(str) {
        var parts = (str || "").split("+")
        var result = []
        for (var i = 0; i < parts.length; ++i) {
            var code = parts[i].trim()
            if (code.length > 0 && result.indexOf(code) < 0)
                result.push(code)
        }
        return result
    }

    function buildChipLangList() {
        var installed = backend.availableOcrLangs || []
        var saved = parseOcrLangCodes(selectedOcrLangString)
        var list = []
        for (var i = 0; i < installed.length; ++i) {
            if (list.indexOf(installed[i]) < 0)
                list.push(installed[i])
        }
        for (var j = 0; j < saved.length; ++j) {
            if (list.indexOf(saved[j]) < 0)
                list.push(saved[j])
        }
        return list
    }

    function hasOcrLang(code) {
        return parseOcrLangCodes(selectedOcrLangString).indexOf(code) >= 0
    }

    function toggleOcrLang(code) {
        var list = parseOcrLangCodes(selectedOcrLangString)
        var idx = list.indexOf(code)
        if (idx >= 0) {
            if (list.length <= 1)
                return
            list.splice(idx, 1)
        } else if (code !== "eng" && list.indexOf("eng") >= 0) {
            list.splice(list.indexOf("eng"), 0, code)
        } else {
            list.push(code)
        }
        selectedOcrLangString = list.join("+")
        ocrLangFallbackField.text = selectedOcrLangString
    }

    function ocrLangLabel(code) {
        switch (code) {
        case "eng": return "English"
        case "chi_sim": return "简体中文"
        case "chi_tra": return "繁體中文"
        case "jpn": return "日本語"
        case "kor": return "한국어"
        case "deu": return "Deutsch"
        case "fra": return "Français"
        case "spa": return "Español"
        case "por": return "Português"
        case "dan": return "Dansk"
        case "ara": return "العربية"
        case "ita": return "Italiano"
        case "nld": return "Nederlands"
        case "rus": return "Русский"
        case "pol": return "Polski"
        case "swe": return "Svenska"
        case "nor": return "Norsk"
        case "fin": return "Suomi"
        case "ukr": return "Українська"
        case "heb": return "עברית"
        case "tur": return "Türkçe"
        case "vie": return "Tiếng Việt"
        case "tha": return "ไทย"
        case "hin": return "हिन्दी"
        default: return code
        }
    }

    function selectedOcrLabelsSummary() {
        var list = parseOcrLangCodes(selectedOcrLangString)
        if (list.length === 0)
            return "English"
        var names = []
        for (var i = 0; i < list.length; ++i)
            names.push(ocrLangLabel(list[i]))
        return names.join(" + ")
    }

    function formatFilenamePreview(tmpl) {
        var s = (tmpl || "").trim()
        if (s.length === 0)
            s = "{date}_{title}_{party}"
        s = s.replace(/\{date\}/g, "2026-11-30")
             .replace(/\{title\}/g, "Lease Agreement")
             .replace(/\{subject\}/g, "Lease Agreement")
             .replace(/\{party\}/g, "Northwind Properties")
             .replace(/\{sender\}/g, "Northwind Properties")
        return s + ".pdf"
    }

    function enhanceModeHelp(mode, _lang) {
        if (mode === "document")
            return qsTr("Removes gray or yellowed paper tint while keeping colored stamps and signatures.")
        if (mode === "bw")
            return qsTr("Converts pages into high-contrast black and white for crisp text documents.")
        return qsTr("Keeps original scanned colors and tones without altering brightness.")
    }

    function cleanModeHelp(mode, _lang) {
        if (mode === "off")
            return qsTr("Leaves scanned pages as-is during OCR.")
        if (mode === "final")
            return qsTr("Visibly erases scanner dust, gray spots, and dark borders in the saved PDF itself (may fade stamps or photos).")
        return qsTr("Cleans speckles on a hidden copy to improve text recognition. Your saved PDF looks unchanged.")
    }

    function optimizeLevelHelp(level, _lang) {
        if (level === 0)
            return qsTr("Saves fastest without recompressing images; produces the largest PDFs.")
        if (level === 2)
            return qsTr("Mild compression that cuts file size while keeping text and scans sharp.")
        if (level === 3)
            return qsTr("Strongest compression for smallest storage footprint; photos may soften slightly.")
        return qsTr("Shrinks file size with zero loss in image quality. Best for contracts and records.")
    }

    function openWithCurrent() {
        destField.text = backend.archiveDestination
        defaultSubfolderField.text = backend.defaultSubfolder
        templateField.text = backend.namingTemplate

        autoDeskewSwitch.checked = backend.autoDeskew
        autoCropSwitch.checked = backend.autoCrop
        skipBlankSwitch.checked = backend.skipBlankPages
        selectedEnhanceMode = backend.defaultEnhanceMode.length > 0 ? backend.defaultEnhanceMode : "none"
        var eIdx = enhanceModeKeys.indexOf(selectedEnhanceMode)
        defaultEnhanceCombo.currentIndex = eIdx >= 0 ? eIdx : 0

        ocrSwitch.checked = backend.ocrEnabled
        selectedOcrLangString = backend.ocrLanguage.length > 0 ? backend.ocrLanguage : "eng"
        ocrLangFallbackField.text = selectedOcrLangString
        ocrAutoRotateSwitch.checked = backend.ocrAutoRotate
        ocrDeskewSwitch.checked = backend.ocrDeskew
        selectedCleanMode = backend.ocrCleanMode.length > 0 ? backend.ocrCleanMode : "ocr"
        var cIdx = cleanModeKeys.indexOf(selectedCleanMode)
        ocrCleanModeCombo.currentIndex = cIdx >= 0 ? cIdx : 1
        selectedOptimizeLevel = backend.ocrOptimize
        var oIdx = optimizeKeys.indexOf(selectedOptimizeLevel)
        ocrOptimizeCombo.currentIndex = oIdx >= 0 ? oIdx : 1

        selectedAiProvider = backend.aiProvider.length > 0 ? backend.aiProvider : "auto"
        var pIdx = aiProviderKeys.indexOf(selectedAiProvider)
        aiProviderCombo.currentIndex = pIdx >= 0 ? pIdx : 0
        aiModelField.text = backend.aiModel
        aiEndpointField.text = backend.aiEndpoint
        aiApiKeyField.text = backend.aiApiKey
        aiAutoFillSwitch.checked = backend.aiAutoFillOnScan
        showLangBrowser = false
        langFilterText = ""
        langFilterField.text = ""
        open()
    }

    Connections {
        target: backend
        function onPickedFolderInSettings(path) {
            if (dialog.opened && path.length > 0)
                destField.text = path
        }
        function onOcrLangInstalled(code) {
            if (!dialog.hasOcrLang(code))
                dialog.toggleOcrLang(code)
        }
        function onOcrLangRemoved(code) {
            var list = dialog.parseOcrLangCodes(dialog.selectedOcrLangString)
            var idx = list.indexOf(code)
            if (idx >= 0) {
                list.splice(idx, 1)
                if (list.length === 0) {
                    var avail = backend.availableOcrLangs || []
                    list.push(avail.length > 0 ? avail[0] : "eng")
                }
                dialog.selectedOcrLangString = list.join("+")
                ocrLangFallbackField.text = dialog.selectedOcrLangString
            }
        }
    }

    contentItem: Flickable {
        id: settingsFlick
        clip: true
        leftMargin: 18
        rightMargin: 8
        topMargin: 14
        bottomMargin: 14
        contentWidth: width - 26
        contentHeight: formLayout.implicitHeight
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: formLayout
            width: settingsFlick.width - 26
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                AppField {
                    id: destField
                    Layout.fillWidth: true
                    label: qsTr("Destination")
                    placeholderText: qsTr("Archive Destination (local path or smb://server/share/folder)")
                }

                AppButton {
                    Layout.alignment: Qt.AlignBottom
                    text: qsTr("Browse")
                    variant: "secondary"
                    onClicked: backend.pickArchiveFolder()
                }

                AppButton {
                    Layout.alignment: Qt.AlignBottom
                    text: qsTr("Test")
                    variant: "secondary"
                    enabled: !backend.busy && destField.text.trim().length > 0
                    onClicked: backend.testConnection(destField.text)
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("SMB shares mount automatically on startup and before saving using your keyring credentials.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
            }

            AppField {
                id: defaultSubfolderField
                Layout.fillWidth: true
                label: qsTr("Default Subfolder (optional)")
                placeholderText: qsTr("e.g. Contracts")
            }

            AppField {
                id: templateField
                Layout.fillWidth: true
                label: qsTr("Filename Template")
                placeholderText: "{date}_{title}_{party}"
            }

            Flow {
                Layout.fillWidth: true
                spacing: 6

                Label {
                    text: qsTr("Presets:")
                    font.pixelSize: 11
                    color: "#8b8c98"
                    height: 28
                    verticalAlignment: Text.AlignVCenter
                }

                AppButton {
                    text: "{date}_{title}_{party}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date}_{title}_{party}"
                }

                AppButton {
                    text: "{date} - {party} - {title}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date} - {party} - {title}"
                }

                AppButton {
                    text: "{party}_{date}_{title}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{party}_{date}_{title}"
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Preview: %1").arg(dialog.formatFilenamePreview(templateField.text))
                font.pixelSize: 11
                color: "#8b8c98"
                elide: Text.ElideMiddle
            }

            // Scan Enhancements section
            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#262834"
            }

            Label {
                text: qsTr("Scan Enhancements")
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: "#d8dae4"
            }

            Flow {
                Layout.fillWidth: true
                spacing: 16

                AppSwitch {
                    id: autoDeskewSwitch
                    text: qsTr("Auto-deskew scanned pages")
                }

                AppSwitch {
                    id: autoCropSwitch
                    text: qsTr("Auto-crop scanned pages")
                }

                AppSwitch {
                    id: skipBlankSwitch
                    text: qsTr("Skip blank pages on scan")
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Automatically straightens tilted pages, trims non-standard items (envelopes, receipts), and removes blank backs.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Label {
                    text: qsTr("Default Scan Enhancement")
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    color: "#8c8e9b"
                }

                AppCombo {
                    id: defaultEnhanceCombo
                    Layout.fillWidth: true
                    model: {
                        var _l = translator.language
                        return [
                            qsTr("Original"),
                            qsTr("Whiten Paper"),
                            qsTr("Crisp B&W")
                        ]
                    }
                    onModelChanged: {
                        var idx = dialog.enhanceModeKeys.indexOf(dialog.selectedEnhanceMode)
                        currentIndex = idx >= 0 ? idx : 0
                    }
                    onActivated: function(idx) {
                        if (idx >= 0 && idx < dialog.enhanceModeKeys.length)
                            dialog.selectedEnhanceMode = dialog.enhanceModeKeys[idx]
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: dialog.enhanceModeHelp(dialog.selectedEnhanceMode, translator.language)
                    font.pixelSize: 11
                    color: "#8b8c98"
                    wrapMode: Text.WordWrap
                }
            }

            // OCR & PDF Output section
            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#262834"
            }

            Label {
                text: qsTr("OCR & PDF Output")
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: "#d8dae4"
            }

            AppSwitch {
                id: ocrSwitch
                text: qsTr("Enable OCR (PDF/A)")
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Embeds searchable, selectable text into saved PDFs.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Document Languages")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    AppButton {
                        text: dialog.showLangBrowser ? qsTr("Done") : qsTr("+ Add Language")
                        variant: "secondary"
                        compact: true
                        enabled: ocrSwitch.checked
                        onClicked: {
                            dialog.showLangBrowser = !dialog.showLangBrowser
                            if (!dialog.showLangBrowser) {
                                dialog.langFilterText = ""
                                langFilterField.text = ""
                            }
                        }
                    }
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    visible: (backend.availableOcrLangs || []).length > 0

                    Repeater {
                        model: {
                            var _avail = backend.availableOcrLangs
                            var _sel = dialog.selectedOcrLangString
                            return dialog.opened ? dialog.buildChipLangList() : (_avail || [])
                        }

                        delegate: AppButton {
                            required property string modelData
                            text: dialog.ocrLangLabel(modelData)
                            variant: "secondary"
                            compact: true
                            enabled: ocrSwitch.checked
                            active: dialog.hasOcrLang(modelData)
                            tooltipText: modelData
                            onClicked: dialog.toggleOcrLang(modelData)
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    visible: (backend.availableOcrLangs || []).length > 0
                    text: qsTr("Selected: %1").arg(dialog.selectedOcrLabelsSummary())
                    font.pixelSize: 11
                    color: "#8b8c98"
                    wrapMode: Text.WordWrap
                }

                AppField {
                    id: ocrLangFallbackField
                    Layout.fillWidth: true
                    visible: (backend.availableOcrLangs || []).length === 0
                    inputEnabled: ocrSwitch.checked
                    label: qsTr("OCR Languages (e.g. eng, deu+eng)")
                    placeholderText: "eng"
                    onTextEdited: function(newText) { dialog.selectedOcrLangString = newText.trim() }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: dialog.showLangBrowser && ocrSwitch.checked
                    implicitHeight: browserCol.implicitHeight + 16
                    radius: Math.min(6, theme.radius)
                    color: "#1b1d26"
                    border.width: 1
                    border.color: "#2b2d3b"

                    ColumnLayout {
                        id: browserCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        spacing: 6

                        AppField {
                            id: langFilterField
                            Layout.fillWidth: true
                            compact: true
                            placeholderText: qsTr("Filter languages...")
                            onTextEdited: function(newText) { dialog.langFilterText = newText }
                        }

                        ListView {
                            id: langCatalogView
                            Layout.fillWidth: true
                            implicitHeight: Math.min(210, Math.max(36, contentHeight))
                            clip: true
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            model: dialog.filteredCatalogLangs(dialog.langFilterText, backend.ocrLanguageCatalog)

                            delegate: Item {
                                required property var modelData
                                width: langCatalogView.width
                                height: 36

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 4
                                    anchors.rightMargin: 4
                                    spacing: 8

                                    Label {
                                        text: modelData.nativeName
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        color: "#e6e7ef"
                                    }

                                    Label {
                                        text: modelData.nativeName === modelData.englishName
                                                  ? modelData.code
                                                  : (modelData.englishName + " · " + modelData.code)
                                        font.pixelSize: 11
                                        color: "#8b8c98"
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }

                                    AppButton {
                                        text: qsTr("Downloading...")
                                        compact: true
                                        variant: "secondary"
                                        enabled: false
                                        visible: backend.downloadingOcrLang === modelData.code
                                    }

                                    AppButton {
                                        text: qsTr("Remove")
                                        compact: true
                                        variant: "ghost-danger"
                                        visible: backend.downloadingOcrLang !== modelData.code && modelData.userInstalled
                                        onClicked: backend.removeOcrLanguage(modelData.code)
                                    }

                                    Label {
                                        text: qsTr("System")
                                        font.pixelSize: 11
                                        color: "#727482"
                                        rightPadding: 6
                                        visible: backend.downloadingOcrLang !== modelData.code &&
                                                 !modelData.userInstalled && modelData.installed
                                    }

                                    AppButton {
                                        text: qsTr("Download")
                                        compact: true
                                        variant: "secondary"
                                        visible: backend.downloadingOcrLang !== modelData.code && !modelData.installed
                                        enabled: backend.downloadingOcrLang.length === 0
                                        onClicked: backend.downloadOcrLanguage(modelData.code)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 16

                AppSwitch {
                    id: ocrAutoRotateSwitch
                    text: qsTr("Auto-rotate sideways pages")
                    enabled: ocrSwitch.checked
                }

                AppSwitch {
                    id: ocrDeskewSwitch
                    text: qsTr("Extra tilt fix during OCR")
                    enabled: ocrSwitch.checked
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Applied only during PDF OCR export (not shown in preview). Leave off to keep exported PDFs identical to preview.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
                opacity: ocrSwitch.checked ? 1.0 : 0.6
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Layout.alignment: Qt.AlignTop

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    spacing: 4

                    Label {
                        text: qsTr("Dust & Shadow Cleanup")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    AppCombo {
                        id: ocrCleanModeCombo
                        Layout.fillWidth: true
                        enabled: ocrSwitch.checked
                        model: {
                            var _l = translator.language
                            return [
                                qsTr("Off"),
                                qsTr("Hidden OCR copy only (Recommended)"),
                                qsTr("Apply to saved PDF pages too")
                            ]
                        }
                        onModelChanged: {
                            var idx = dialog.cleanModeKeys.indexOf(dialog.selectedCleanMode)
                            currentIndex = idx >= 0 ? idx : 1
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.cleanModeKeys.length)
                                dialog.selectedCleanMode = dialog.cleanModeKeys[idx]
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: dialog.cleanModeHelp(dialog.selectedCleanMode, translator.language)
                        font.pixelSize: 11
                        color: "#8b8c98"
                        wrapMode: Text.WordWrap
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    spacing: 4

                    Label {
                        text: qsTr("PDF Compression")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    AppCombo {
                        id: ocrOptimizeCombo
                        Layout.fillWidth: true
                        enabled: ocrSwitch.checked
                        model: {
                            var _l = translator.language
                            return [
                                qsTr("No compression"),
                                qsTr("Lossless (Recommended)"),
                                qsTr("Smaller file (Balanced)"),
                                qsTr("Smallest file (Compact)")
                            ]
                        }
                        onModelChanged: {
                            var idx = dialog.optimizeKeys.indexOf(dialog.selectedOptimizeLevel)
                            currentIndex = idx >= 0 ? idx : 1
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.optimizeKeys.length)
                                dialog.selectedOptimizeLevel = dialog.optimizeKeys[idx]
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: dialog.optimizeLevelHelp(dialog.selectedOptimizeLevel, translator.language)
                        font.pixelSize: 11
                        color: "#8b8c98"
                        wrapMode: Text.WordWrap
                    }
                }
            }

            // AI Auto-Naming section
            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#262834"
            }

            Label {
                text: qsTr("AI Auto-Naming")
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: "#d8dae4"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                ColumnLayout {
                    Layout.preferredWidth: 220
                    spacing: 4

                    Label {
                        text: qsTr("AI Provider")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    AppCombo {
                        id: aiProviderCombo
                        Layout.fillWidth: true
                        model: {
                            var _l = translator.language
                            return [
                                qsTr("Auto (System / Local)"),
                                "Antigravity CLI (agy)",
                                "Claude CLI",
                                "Codex CLI",
                                qsTr("OpenAI / Ollama API")
                            ]
                        }
                        onModelChanged: {
                            var idx = dialog.aiProviderKeys.indexOf(dialog.selectedAiProvider)
                            currentIndex = idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.aiProviderKeys.length)
                                dialog.selectedAiProvider = dialog.aiProviderKeys[idx]
                        }
                    }
                }

                AppField {
                    id: aiModelField
                    Layout.fillWidth: true
                    label: qsTr("AI Model (optional)")
                    placeholderText: qsTr("Auto (fast model)")
                }
            }

            Label {
                Layout.fillWidth: true
                visible: dialog.selectedAiProvider === "auto"
                text: qsTr("Automatically uses installed AI CLIs (and Omarchy Agents config if present), with local Ollama fallback.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
            }

            AppSwitch {
                id: aiAutoFillSwitch
                text: qsTr("Auto-fill with AI after scanning")
            }

            AppField {
                id: aiEndpointField
                Layout.fillWidth: true
                visible: dialog.selectedAiProvider === "openai" || aiEndpointField.text.trim().length > 0
                label: qsTr("API Base URL")
                placeholderText: "http://127.0.0.1:11434/v1"
            }

            AppField {
                id: aiApiKeyField
                Layout.fillWidth: true
                visible: dialog.selectedAiProvider === "openai"
                label: qsTr("API Key (optional for Ollama)")
                placeholderText: "sk-..."
            }

            Label {
                Layout.fillWidth: true
                visible: backend.errorMessage.length > 0 || backend.statusMessage.length > 0
                text: backend.errorMessage.length > 0 ? backend.errorMessage : backend.statusMessage
                color: backend.errorMessage.length > 0 ? "#f7768e" : "#9ece6a"
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            AppButton {
                text: qsTr("Open in Files to Sign In")
                variant: "secondary"
                compact: true
                visible: backend.smbAuthNeeded
                onClicked: backend.openSmbSignIn()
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

            Item { Layout.fillWidth: true }

            AppButton {
                text: qsTr("Cancel")
                variant: "secondary"
                onClicked: dialog.reject()
            }
            AppButton {
                text: qsTr("Save")
                variant: "primary"
                onClicked: dialog.accept()
            }
        }
    }

    onAccepted: {
        var effectiveLang = (backend.availableOcrLangs || []).length > 0
                            ? dialog.selectedOcrLangString
                            : ocrLangFallbackField.text
        backend.saveAllSettings({
            archiveDestination: destField.text,
            defaultSubfolder: defaultSubfolderField.text,
            namingTemplate: templateField.text,
            autoDeskew: autoDeskewSwitch.checked,
            autoCrop: autoCropSwitch.checked,
            defaultEnhanceMode: dialog.selectedEnhanceMode,
            skipBlankPages: skipBlankSwitch.checked,
            ocrEnabled: ocrSwitch.checked,
            ocrLanguage: effectiveLang,
            ocrAutoRotate: ocrAutoRotateSwitch.checked,
            ocrDeskew: ocrDeskewSwitch.checked,
            ocrCleanMode: dialog.selectedCleanMode,
            ocrOptimize: dialog.selectedOptimizeLevel,
            aiProvider: dialog.selectedAiProvider,
            aiEndpoint: aiEndpointField.text,
            aiModel: aiModelField.text,
            aiApiKey: aiApiKeyField.text,
            aiAutoFillOnScan: aiAutoFillSwitch.checked
        })
    }
}
