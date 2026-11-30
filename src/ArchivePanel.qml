import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: panel
    color: "#151519"

    signal openSettingsRequested()

    property bool showNewFolderRow: false

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        Label {
            text: qsTr("Archive Details")
            font.pixelSize: 15
            font.weight: Font.DemiBold
            color: "#f2f2f6"
        }

        // Date field + Today quick reset
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: dateField
                Layout.fillWidth: true
                placeholderText: qsTr("Date")
                text: backend.dateText
                onTextEdited: backend.dateText = text
            }

            Button {
                text: qsTr("Today")
                flat: true
                onClicked: backend.resetDateToToday()
            }
        }

        TextField {
            id: subjectField
            Layout.fillWidth: true
            placeholderText: qsTr("Subject")
            text: backend.subject
            onTextEdited: backend.subject = text
        }

        TextField {
            id: senderField
            Layout.fillWidth: true
            placeholderText: qsTr("Sender")
            text: backend.sender
            onTextEdited: backend.sender = text
        }

        // Recent sender quick-fill chips
        Flow {
            Layout.fillWidth: true
            spacing: 6
            visible: backend.recentSenders.length > 0

            Repeater {
                model: backend.recentSenders.slice(0, 6)
                delegate: Button {
                    id: chipBtn
                    text: modelData
                    flat: true
                    font.pixelSize: 11
                    implicitHeight: 28
                    topPadding: 4
                    bottomPadding: 4
                    leftPadding: 10
                    rightPadding: 10
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: "#1e1e26"
                        border.color: backend.sender === modelData ? theme.accent : "#2d2d38"
                    }
                    onClicked: backend.sender = modelData
                }
            }
        }

        // Live output filename preview
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: previewCol.implicitHeight + 18
            radius: Math.min(6, theme.radius)
            color: "#101014"
            border.color: "#262630"

            ColumnLayout {
                id: previewCol
                anchors.fill: parent
                anchors.margins: 9
                spacing: 4

                Label {
                    text: qsTr("Output Filename")
                    font.pixelSize: 11
                    color: "#7f808c"
                }

                Label {
                    Layout.fillWidth: true
                    text: backend.previewFilename
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    color: "#f0f0f5"
                    wrapMode: Text.WrapAnywhere
                }
            }
        }

        // Destination card
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: destCol.implicitHeight + 18
            radius: Math.min(6, theme.radius)
            color: "#101014"
            border.color: "#262630"

            ColumnLayout {
                id: destCol
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    Label {
                        text: qsTr("Destination")
                        font.pixelSize: 11
                        color: "#7f808c"
                        Layout.fillWidth: true
                    }

                    Button {
                        text: qsTr("Change")
                        flat: true
                        font.pixelSize: 11
                        implicitHeight: 24
                        topPadding: 0
                        bottomPadding: 0
                        onClicked: panel.openSettingsRequested()
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: backend.archiveDestinationDisplay
                    font.pixelSize: 12
                    color: "#c8c9d4"
                    elide: Text.ElideMiddle
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    ComboBox {
                        id: subfolderCombo
                        Layout.fillWidth: true
                        enabled: !backend.busy
                        property var entryValues: {
                            var vals = [""]
                            for (var i = 0; i < backend.subfolders.length; ++i)
                                vals.push(backend.subfolders[i])
                            return vals
                        }
                        model: {
                            var _l = translator.language
                            var labels = [qsTr("Archive Root")]
                            for (var i = 0; i < backend.subfolders.length; ++i)
                                labels.push(backend.subfolders[i])
                            return labels
                        }
                        function syncSubfolderIndex() {
                            var idx = entryValues.indexOf(backend.selectedSubfolder)
                            currentIndex = idx >= 0 ? idx : 0
                        }
                        onModelChanged: syncSubfolderIndex()
                        Component.onCompleted: syncSubfolderIndex()
                        Connections {
                            target: backend
                            function onSubfolderChanged() { subfolderCombo.syncSubfolderIndex() }
                        }
                        onActivated: function(idx) {
                            if (idx >= 0 && idx < entryValues.length)
                                backend.selectedSubfolder = entryValues[idx]
                        }
                    }

                    ToolButton {
                        text: "↻"
                        enabled: !backend.busy
                        onClicked: backend.refreshSubfolders()
                    }

                    ToolButton {
                        text: "+"
                        enabled: !backend.busy
                        onClicked: panel.showNewFolderRow = !panel.showNewFolderRow
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    visible: panel.showNewFolderRow

                    TextField {
                        id: newFolderField
                        Layout.fillWidth: true
                        placeholderText: qsTr("New subfolder")
                        onAccepted: createFolderBtn.clicked()
                    }

                    Button {
                        id: createFolderBtn
                        text: qsTr("Create")
                        enabled: !backend.busy && newFolderField.text.trim().length > 0
                        onClicked: {
                            backend.createSubfolder(newFolderField.text)
                            newFolderField.text = ""
                            panel.showNewFolderRow = false
                        }
                    }
                }
            }
        }

        // OCR toggle row
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    text: qsTr("Searchable OCR (PDF/A)")
                    font.pixelSize: 13
                    color: "#e6e6ec"
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                Label {
                    text: backend.ocrLanguage
                    font.pixelSize: 11
                    color: "#7f808c"
                }
            }

            Switch {
                checked: backend.ocrEnabled
                enabled: !backend.busy
                onToggled: backend.ocrEnabled = checked
            }
        }

        // Progress indicator
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: backend.busy

            ProgressBar {
                Layout.fillWidth: true
                indeterminate: true
            }

            Label {
                Layout.fillWidth: true
                text: backend.busyMessage
                font.pixelSize: 12
                color: "#c8c9d4"
                elide: Text.ElideRight
            }
        }

        // Error banner
        Rectangle {
            Layout.fillWidth: true
            visible: backend.errorMessage.length > 0
            implicitHeight: errCol.implicitHeight + 16
            radius: Math.min(6, theme.radius)
            color: "#2a171c"
            border.color: "#7a3040"

            ColumnLayout {
                id: errCol
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                Label {
                    Layout.fillWidth: true
                    text: backend.errorMessage
                    font.pixelSize: 12
                    color: "#f7a1b0"
                    wrapMode: Text.WordWrap
                }

                Button {
                    text: qsTr("Open in Files to Sign In")
                    visible: backend.smbAuthNeeded
                    flat: true
                    Material.foreground: theme.accent
                    onClicked: backend.openSmbSignIn()
                }
            }
        }

        // Success status banner
        Rectangle {
            Layout.fillWidth: true
            visible: backend.statusMessage.length > 0 && backend.errorMessage.length === 0
            implicitHeight: statusCol.implicitHeight + 16
            radius: Math.min(6, theme.radius)
            color: "#17241c"
            border.color: "#2e5c3f"

            ColumnLayout {
                id: statusCol
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                Label {
                    Layout.fillWidth: true
                    text: backend.statusMessage
                    font.pixelSize: 12
                    color: "#a7df92"
                    wrapMode: Text.WrapAnywhere
                }

                Button {
                    text: qsTr("Open Archive Folder")
                    visible: backend.lastArchivedLocation.length > 0
                    flat: true
                    Material.foreground: theme.accent
                    onClicked: backend.openLastArchived()
                }
            }
        }

        Item { Layout.fillHeight: true }

        // Primary archive CTA
        Button {
            id: archiveBtn
            Layout.fillWidth: true
            height: 46
            text: qsTr("Archive PDF")
            enabled: !backend.busy && backend.pageCount > 0
            contentItem: Label {
                text: archiveBtn.text
                color: archiveBtn.enabled ? theme.accentForeground : "#787985"
                font.pixelSize: 14
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: Math.min(6, theme.radius)
                color: archiveBtn.enabled ? theme.accent : "#24242d"
                opacity: archiveBtn.down ? 0.85 : (archiveBtn.hovered ? 0.92 : 1.0)
            }
            onClicked: backend.archiveDocument()
        }
    }
}
