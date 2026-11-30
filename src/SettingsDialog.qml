import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 32 : 560, 560)
    height: Math.min(parent ? parent.height - 32 : 660, formLayout.implicitHeight + 130)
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

    function openWithCurrent() {
        destField.text = backend.archiveDestination
        defaultSubfolderField.text = backend.defaultSubfolder
        templateField.text = backend.namingTemplate

        autoDeskewSwitch.checked = backend.autoDeskew
        skipBlankSwitch.checked = backend.skipBlankPages
        selectedEnhanceMode = backend.defaultEnhanceMode.length > 0 ? backend.defaultEnhanceMode : "none"
        var eIdx = enhanceModeKeys.indexOf(selectedEnhanceMode)
        defaultEnhanceCombo.currentIndex = eIdx >= 0 ? eIdx : 0

        ocrSwitch.checked = backend.ocrEnabled
        ocrLangField.text = backend.ocrLanguage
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
        open()
    }

    Connections {
        target: backend
        function onPickedFolderInSettings(path) {
            if (dialog.opened && path.length > 0)
                destField.text = path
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

                FolioField {
                    id: destField
                    Layout.fillWidth: true
                    label: qsTr("Destination")
                    placeholderText: qsTr("Archive Destination (local path or smb://server/share/folder)")
                }

                FolioButton {
                    Layout.alignment: Qt.AlignBottom
                    text: qsTr("Browse")
                    variant: "secondary"
                    onClicked: backend.pickArchiveFolder()
                }

                FolioButton {
                    Layout.alignment: Qt.AlignBottom
                    text: qsTr("Test")
                    variant: "secondary"
                    enabled: !backend.busy && destField.text.trim().length > 0
                    onClicked: backend.testConnection(destField.text)
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("SMB shares reuse your desktop keyring credentials automatically when mounted via gio.")
                font.pixelSize: 11
                color: "#8b8c98"
                wrapMode: Text.WordWrap
            }

            FolioField {
                id: defaultSubfolderField
                Layout.fillWidth: true
                label: qsTr("Default Subfolder (optional)")
                placeholderText: "e.g. Contracts"
            }

            FolioField {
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

                FolioButton {
                    text: "{date}_{title}_{party}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date}_{title}_{party}"
                }

                FolioButton {
                    text: "{date}_{subject}_{sender}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date}_{subject}_{sender}"
                }

                FolioButton {
                    text: "{date} - {party} - {title}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date} - {party} - {title}"
                }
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

                FolioSwitch {
                    id: autoDeskewSwitch
                    text: qsTr("Auto-deskew scanned pages")
                }

                FolioSwitch {
                    id: skipBlankSwitch
                    text: qsTr("Skip blank pages on scan")
                }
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

                FolioCombo {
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
                    onActivated: function(idx) {
                        if (idx >= 0 && idx < dialog.enhanceModeKeys.length)
                            dialog.selectedEnhanceMode = dialog.enhanceModeKeys[idx]
                    }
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

            FolioSwitch {
                id: ocrSwitch
                text: qsTr("Enable OCR (PDF/A)")
            }

            FolioField {
                id: ocrLangField
                Layout.fillWidth: true
                inputEnabled: ocrSwitch.checked
                label: qsTr("OCR Languages (e.g. eng, deu+eng)")
                placeholderText: "eng"
            }

            Flow {
                Layout.fillWidth: true
                spacing: 16

                FolioSwitch {
                    id: ocrAutoRotateSwitch
                    text: qsTr("Auto-rotate orientation (90°/180°)")
                    enabled: ocrSwitch.checked
                }

                FolioSwitch {
                    id: ocrDeskewSwitch
                    text: qsTr("OCR deskew")
                    enabled: ocrSwitch.checked
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    spacing: 4

                    Label {
                        text: qsTr("Background Cleanup")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    FolioCombo {
                        id: ocrCleanModeCombo
                        Layout.fillWidth: true
                        enabled: ocrSwitch.checked
                        model: {
                            var _l = translator.language
                            return [
                                qsTr("Off"),
                                qsTr("OCR pass only"),
                                qsTr("Clean final PDF")
                            ]
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.cleanModeKeys.length)
                                dialog.selectedCleanMode = dialog.cleanModeKeys[idx]
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    spacing: 4

                    Label {
                        text: qsTr("PDF Compression")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                    }

                    FolioCombo {
                        id: ocrOptimizeCombo
                        Layout.fillWidth: true
                        enabled: ocrSwitch.checked
                        model: {
                            var _l = translator.language
                            return [
                                qsTr("None (0)"),
                                qsTr("Lossless (1)"),
                                qsTr("Balanced (2)"),
                                qsTr("Compact (3)")
                            ]
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.optimizeKeys.length)
                                dialog.selectedOptimizeLevel = dialog.optimizeKeys[idx]
                        }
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

                    FolioCombo {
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
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < dialog.aiProviderKeys.length)
                                dialog.selectedAiProvider = dialog.aiProviderKeys[idx]
                        }
                    }
                }

                FolioField {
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

            FolioSwitch {
                id: aiAutoFillSwitch
                text: qsTr("Auto-fill with AI after scanning")
            }

            FolioField {
                id: aiEndpointField
                Layout.fillWidth: true
                visible: dialog.selectedAiProvider === "openai" || aiEndpointField.text.trim().length > 0
                label: qsTr("API Base URL")
                placeholderText: "http://127.0.0.1:11434/v1"
            }

            FolioField {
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

            FolioButton {
                text: qsTr("Cancel")
                variant: "secondary"
                onClicked: dialog.reject()
            }
            FolioButton {
                text: qsTr("Save")
                variant: "primary"
                onClicked: dialog.accept()
            }
        }
    }

    onAccepted: {
        backend.saveAllSettings({
            archiveDestination: destField.text,
            defaultSubfolder: defaultSubfolderField.text,
            namingTemplate: templateField.text,
            autoDeskew: autoDeskewSwitch.checked,
            defaultEnhanceMode: dialog.selectedEnhanceMode,
            skipBlankPages: skipBlankSwitch.checked,
            ocrEnabled: ocrSwitch.checked,
            ocrLanguage: ocrLangField.text,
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
