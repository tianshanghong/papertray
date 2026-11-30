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
    Material.roundedScale: theme.radius

    readonly property var aiProviderKeys: ["auto", "agy", "claude", "codex", "openai"]
    property string selectedAiProvider: "auto"

    function openWithCurrent() {
        destField.text = backend.archiveDestination
        defaultSubfolderField.text = backend.defaultSubfolder
        templateField.text = backend.namingTemplate
        ocrSwitch.checked = backend.ocrEnabled
        ocrLangField.text = backend.ocrLanguage
        ocrCleanSwitch.checked = backend.ocrClean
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
        clip: true
        contentWidth: width
        contentHeight: formLayout.implicitHeight
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: formLayout
            width: parent.width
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

            RowLayout {
                Layout.fillWidth: true
                spacing: 16

                FolioSwitch {
                    id: ocrSwitch
                    text: qsTr("Enable OCR (PDF/A)")
                }

                FolioSwitch {
                    id: ocrCleanSwitch
                    text: qsTr("Clean scan background")
                    enabled: ocrSwitch.checked
                }
            }

            FolioField {
                id: ocrLangField
                Layout.fillWidth: true
                inputEnabled: ocrSwitch.checked
                label: qsTr("OCR Languages (e.g. chi_sim+eng)")
                placeholderText: "chi_sim+eng"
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
                                qsTr("Auto (Omarchy / Local)"),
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
                text: qsTr("Follows Omarchy's Agents order, default agent, and active accounts, with local Ollama fallback.")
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

    footer: Item {
        implicitHeight: 54
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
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
        backend.saveSettings(
            destField.text,
            defaultSubfolderField.text,
            templateField.text,
            ocrSwitch.checked,
            ocrLangField.text,
            ocrCleanSwitch.checked,
            dialog.selectedAiProvider,
            aiEndpointField.text,
            aiModelField.text,
            aiApiKeyField.text,
            aiAutoFillSwitch.checked
        )
    }
}
