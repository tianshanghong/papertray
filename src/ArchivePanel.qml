import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: panel
    color: "#151519"

    signal openSettingsRequested()

    property bool showNewFolderRow: false

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Panel header
        Item {
            Layout.fillWidth: true
            height: 40

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 6

                Label {
                    text: qsTr("Archive Details")
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: "#f2f2f6"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                AppButton {
                    text: qsTr("✦ AI")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Auto-fill Date, Title, and Party with AI (Ctrl+G)")
                    enabled: !backend.busy && !backend.aiBusy && backend.pageCount > 0
                    onClicked: backend.autoFillWithAi()
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }
        }

        // Non-blocking AI progress strip
        Rectangle {
            Layout.fillWidth: true
            visible: backend.aiBusy
            implicitHeight: aiBusyCol.implicitHeight + 10
            color: "#12131a"

            ColumnLayout {
                id: aiBusyCol
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                anchors.topMargin: 5
                anchors.bottomMargin: 5
                spacing: 4

                ProgressBar {
                    Layout.fillWidth: true
                    indeterminate: true
                }

                Label {
                    Layout.fillWidth: true
                    text: backend.aiBusyMessage
                    font.pixelSize: 11
                    color: theme.accent
                    elide: Text.ElideRight
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }
        }

        // Scrollable form body
        Flickable {
            id: formFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: formCol.implicitHeight + 24
            flickableDirection: Flickable.VerticalFlick

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: formCol
                width: formFlick.width - 28
                x: 14
                y: 12
                spacing: 11

                // Document Switcher strip (only visible when split into 2+ documents)
                Rectangle {
                    Layout.fillWidth: true
                    visible: backend.documentCount > 1
                    implicitHeight: docSwitchCol.implicitHeight + 14
                    radius: Math.min(6, theme.radius)
                    color: "#101116"
                    border.color: "#2a2c3a"

                    ColumnLayout {
                        id: docSwitchCol
                        anchors.fill: parent
                        anchors.margins: 7
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Documents (%1)").arg(backend.documentCount)
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                color: "#c8c9d4"
                                elide: Text.ElideRight
                            }

                            AppButton {
                                text: "‹"
                                variant: "secondary"
                                compact: true
                                iconOnly: true
                                implicitHeight: 24
                                enabled: backend.activeDocumentIndex > 0
                                onClicked: backend.selectDocument(backend.activeDocumentIndex - 1)
                            }

                            AppButton {
                                text: "›"
                                variant: "secondary"
                                compact: true
                                iconOnly: true
                                implicitHeight: 24
                                enabled: backend.activeDocumentIndex >= 0 && backend.activeDocumentIndex + 1 < backend.documentCount
                                onClicked: backend.selectDocument(backend.activeDocumentIndex + 1)
                            }

                            AppButton {
                                text: qsTr("Merge All")
                                variant: "secondary"
                                compact: true
                                implicitHeight: 24
                                enabled: !backend.busy
                                onClicked: backend.clearAllSplits()
                            }
                        }

                        Flow {
                            Layout.fillWidth: true
                            spacing: 5

                            Repeater {
                                model: backend.documentsModel
                                delegate: AppButton {
                                    text: "#" + modelData.docNumber + " · " + modelData.pageRangeLabel
                                    variant: "secondary"
                                    compact: true
                                    active: modelData.isActive
                                    tooltipText: modelData.filename
                                    onClicked: backend.selectDocument(modelData.docIndex)
                                }
                            }
                        }
                    }
                }

                AppField {
                    Layout.fillWidth: true
                    label: qsTr("Date")
                    placeholderText: "YYYY-MM-DD"
                    text: backend.dateText
                    trailingText: qsTr("Today")
                    onTextEdited: function(v) { backend.dateText = v }
                    onTrailingClicked: backend.resetDateToToday()
                }

                AppField {
                    Layout.fillWidth: true
                    label: qsTr("Title")
                    placeholderText: qsTr("Lease Agreement, Bank Statement...")
                    text: backend.subject
                    onTextEdited: function(v) { backend.subject = v }
                }

                AppField {
                    Layout.fillWidth: true
                    label: qsTr("From / Party")
                    placeholderText: qsTr("Organization, sender, or counterparty")
                    text: backend.sender
                    onTextEdited: function(v) { backend.sender = v }
                }

                // Recent party quick-fill chips
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    visible: backend.recentSenders.length > 0

                    Repeater {
                        model: backend.recentSenders.slice(0, 6)
                        delegate: AppButton {
                            text: modelData
                            variant: "secondary"
                            compact: true
                            active: backend.sender === modelData
                            onClicked: backend.sender = modelData
                        }
                    }
                }

                // Live output filename preview
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: previewCol.implicitHeight + 16
                    radius: Math.min(6, theme.radius)
                    color: "#101116"
                    border.color: "#252632"

                    ColumnLayout {
                        id: previewCol
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 3

                        Label {
                            text: qsTr("Output Filename")
                            font.pixelSize: 11
                            color: "#7f818d"
                        }

                        Label {
                            Layout.fillWidth: true
                            text: backend.previewFilename
                            font.pixelSize: 12
                            font.family: "monospace"
                            font.weight: Font.Medium
                            color: "#f0f1f6"
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                }

                // Destination card
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: destCol.implicitHeight + 16
                    radius: Math.min(6, theme.radius)
                    color: "#101116"
                    border.color: "#252632"

                    ColumnLayout {
                        id: destCol
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 7

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                text: qsTr("Destination")
                                font.pixelSize: 11
                                color: "#7f818d"
                            }

                            Rectangle {
                                height: 18
                                width: modeBadge.implicitWidth + 10
                                radius: theme.radius === 0 ? 2 : Math.min(9, theme.radius)
                                color: backend.isSmbArchive ? "#1a2336" : "#1e202b"
                                border.width: 0

                                Label {
                                    id: modeBadge
                                    anchors.centerIn: parent
                                    text: backend.isSmbArchive ? "SMB" : "LOCAL"
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                    font.weight: Font.DemiBold
                                    color: backend.isSmbArchive ? theme.accent : "#989aa6"
                                }
                            }

                            Item { Layout.fillWidth: true }

                            AppButton {
                                text: qsTr("Change")
                                variant: "secondary"
                                compact: true
                                implicitHeight: 24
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

                        Label {
                            text: qsTr("Subfolder (optional)")
                            font.pixelSize: 11
                            color: "#7f818d"
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            AppCombo {
                                id: subfolderCombo
                                Layout.fillWidth: true
                                compact: true
                                enabled: !backend.busy
                                property var entryValues: {
                                    var vals = [""]
                                    for (var i = 0; i < backend.subfolders.length; ++i)
                                        vals.push(backend.subfolders[i])
                                    return vals
                                }
                                model: {
                                    var _l = translator.language
                                    var labels = [qsTr("None (save directly here)")]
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

                            AppButton {
                                text: "↻"
                                variant: "secondary"
                                compact: true
                                iconOnly: true
                                tooltipText: qsTr("Refresh")
                                enabled: !backend.busy
                                onClicked: backend.refreshSubfolders()
                            }

                            AppButton {
                                text: "+"
                                variant: "secondary"
                                compact: true
                                iconOnly: true
                                active: panel.showNewFolderRow
                                tooltipText: qsTr("New subfolder")
                                enabled: !backend.busy
                                onClicked: panel.showNewFolderRow = !panel.showNewFolderRow
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            visible: panel.showNewFolderRow

                            AppField {
                                id: newFolderField
                                Layout.fillWidth: true
                                compact: true
                                placeholderText: qsTr("New subfolder")
                                onAccepted: createFolderBtn.clicked()
                            }

                            AppButton {
                                id: createFolderBtn
                                text: qsTr("Create")
                                variant: "secondary"
                                compact: true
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
                        spacing: 1

                        Label {
                            text: qsTr("Searchable OCR (PDF/A)")
                            font.pixelSize: 13
                            color: "#e6e6ec"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Label {
                            text: {
                                var _l = translator.language
                                if (!backend.ocrEnabled || backend.pageCount === 0)
                                    return backend.ocrLanguageDisplay
                                if (backend.preOcrReadyCount >= backend.pageCount)
                                    return backend.ocrLanguageDisplay + " · " + qsTr("OCR ready")
                                if (backend.preOcrBusy || backend.preOcrReadyCount > 0)
                                    return backend.ocrLanguageDisplay + " · " + qsTr("OCR %1/%2").arg(backend.preOcrReadyCount).arg(backend.pageCount)
                                return backend.ocrLanguageDisplay
                            }
                            font.pixelSize: 11
                            color: (backend.ocrEnabled && backend.pageCount > 0 && backend.preOcrReadyCount >= backend.pageCount)
                                   ? "#9ece6a"
                                   : "#7f818d"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    AppSwitch {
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
                    color: "#29161b"
                    border.color: "#783040"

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

                        AppButton {
                            text: qsTr("Open in Files to Sign In")
                            variant: "secondary"
                            compact: true
                            visible: backend.smbAuthNeeded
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
                    color: "#16241b"
                    border.color: "#2d5c3f"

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

                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            visible: backend.lastArchivedLocation.length > 0 || backend.lastExportedPdfPath.length > 0

                            AppButton {
                                text: qsTr("Open Archive Folder")
                                variant: "secondary"
                                compact: true
                                visible: backend.lastArchivedLocation.length > 0
                                onClicked: backend.openLastArchived()
                            }

                            AppButton {
                                text: qsTr("Copy PDF")
                                variant: "secondary"
                                compact: true
                                visible: backend.lastExportedPdfPath.length > 0
                                enabled: !backend.busy
                                tooltipText: qsTr("Copy generated PDF file to clipboard")
                                onClicked: backend.copyLastArchivedPdf()
                            }
                        }
                    }
                }
            }
        }

        // Pinned footer CTA
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: footerCol.implicitHeight + 20
            color: "#151519"

            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }

            ColumnLayout {
                id: footerCol
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    AppButton {
                        Layout.fillWidth: true
                        text: qsTr("Copy PDF")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy && backend.pageCount > 0
                        tooltipText: qsTr("Copy generated PDF file to clipboard (Ctrl+Shift+C)")
                        onClicked: backend.copyDocumentPdfToClipboard()
                    }

                    AppButton {
                        Layout.fillWidth: true
                        text: qsTr("Save As...")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy && backend.pageCount > 0
                        tooltipText: qsTr("Save a PDF copy to another folder (Ctrl+Shift+S)")
                        onClicked: backend.saveDocumentPdfAs()
                    }
                }

                Item {
                    Layout.fillWidth: true
                    implicitHeight: 38

                    AppButton {
                        anchors.fill: parent
                        visible: backend.documentCount <= 1
                        text: qsTr("Archive PDF")
                        variant: "primary"
                        shortcutHint: "Ctrl+↵"
                        enabled: !backend.busy && backend.pageCount > 0
                        onClicked: backend.archiveDocument()
                    }

                    RowLayout {
                        anchors.fill: parent
                        spacing: 8
                        visible: backend.documentCount > 1

                        AppButton {
                            Layout.fillHeight: true
                            text: qsTr("This Only")
                            variant: "secondary"
                            enabled: !backend.busy && backend.pageCount > 0
                            tooltipText: qsTr("Archive only the currently selected document")
                            onClicked: backend.archiveDocument()
                        }

                        AppButton {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            text: {
                                var _l = translator.language
                                return qsTr("Archive All %n PDFs", "", backend.documentCount)
                            }
                            variant: "primary"
                            enabled: !backend.busy && backend.pageCount > 0
                            onClicked: backend.archiveAllDocuments()
                        }
                    }
                }
            }
        }
    }
}
