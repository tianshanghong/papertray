import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 48 : 560, 560)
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

    contentItem: ColumnLayout {
        spacing: 14

        // Archive destination (local folder or smb://server/share/path)
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: destField
                Layout.fillWidth: true
                placeholderText: qsTr("Archive Destination (local path or smb://server/share/folder)")
            }

            Button {
                text: qsTr("Browse")
                onClicked: backend.pickArchiveFolder()
            }

            Button {
                text: qsTr("Test")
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

        TextField {
            id: defaultSubfolderField
            Layout.fillWidth: true
            placeholderText: qsTr("Default Subfolder (optional)")
        }

        TextField {
            id: templateField
            Layout.fillWidth: true
            placeholderText: qsTr("Filename Template")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Label {
                text: qsTr("Presets:")
                font.pixelSize: 11
                color: "#8b8c98"
            }

            Button {
                text: "{date}_{subject}_{sender}"
                flat: true
                font.pixelSize: 11
                onClicked: templateField.text = "{date}_{subject}_{sender}"
            }

            Button {
                text: "{date} - {sender} - {subject}"
                flat: true
                font.pixelSize: 11
                onClicked: templateField.text = "{date} - {sender} - {subject}"
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Switch {
                id: ocrSwitch
                text: qsTr("Enable OCR (PDF/A)")
            }

            Switch {
                id: ocrCleanSwitch
                text: qsTr("Clean scan background")
                enabled: ocrSwitch.checked
            }
        }

        TextField {
            id: ocrLangField
            Layout.fillWidth: true
            enabled: ocrSwitch.checked
            placeholderText: qsTr("OCR Languages (e.g. chi_sim+eng)")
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

    footer: DialogButtonBox {
        Button {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            id: saveSettingsBtn
            text: qsTr("Save")
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            leftPadding: 16
            rightPadding: 16
            contentItem: Label {
                text: saveSettingsBtn.text
                color: theme.accentForeground
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                implicitHeight: 36
                radius: Math.min(6, theme.radius)
                color: theme.accent
                opacity: saveSettingsBtn.down ? 0.85 : (saveSettingsBtn.hovered ? 0.92 : 1.0)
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
