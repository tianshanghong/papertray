import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 32 : 540, 540)
    height: Math.min(parent ? parent.height - 32 : 560, formLayout.implicitHeight + 130)
    title: qsTr("Settings")
    Material.roundedScale: theme.radius

    function openWithCurrent() {
        destField.text = backend.archiveDestination
        defaultSubfolderField.text = backend.defaultSubfolder
        templateField.text = backend.namingTemplate
        ocrSwitch.checked = backend.ocrEnabled
        ocrLangField.text = backend.ocrLanguage
        ocrCleanSwitch.checked = backend.ocrClean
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
                placeholderText: "{date}_{subject}_{sender}"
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
                    text: "{date}_{subject}_{sender}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date}_{subject}_{sender}"
                }

                FolioButton {
                    text: "{date} - {sender} - {subject}"
                    variant: "secondary"
                    compact: true
                    onClicked: templateField.text = "{date} - {sender} - {subject}"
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
            ocrCleanSwitch.checked
        )
    }
}
