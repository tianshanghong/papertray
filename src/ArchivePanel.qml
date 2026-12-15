import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: panel
    color: "#151519"

    signal openSettingsRequested()
    signal requestOverwriteOriginal()

    property bool showNewFolderRow: false
    property bool showPdfPassword: false
    property string subfolderSearchText: ""

    function closeOpenPopups() {
        var closed = false
        if (subfolderPopup.visible) {
            subfolderPopup.close()
            closed = true
        }
        if (senderPopup.visible) {
            senderPopup.close()
            closed = true
        }
        return closed
    }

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
                    tooltipText: qsTr("Auto-fill Date, Title, Party, and Subfolder with AI (Ctrl+G)")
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
            boundsBehavior: Flickable.StopAtBounds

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
                                    tooltipText: {
                                        var _l = translator.language
                                        var folderLabel = (modelData.subfolder && modelData.subfolder.length > 0)
                                                          ? modelData.subfolder
                                                          : qsTr("None (save directly here)")
                                        return modelData.filename + "\n" + qsTr("Folder: %1").arg(folderLabel)
                                    }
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

                ColumnLayout {
                    id: senderFieldCol
                    Layout.fillWidth: true
                    spacing: 4

                    Label {
                        text: qsTr("From / Party")
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#8c8e9b"
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    RowLayout {
                        id: senderFieldRow
                        Layout.fillWidth: true
                        spacing: 6

                        Rectangle {
                            Layout.fillWidth: true
                            height: 34
                            radius: Math.min(5, theme.radius)
                            color: senderInput.enabled ? "#101116" : "#14151b"
                            border.width: 1
                            border.color: (senderInput.activeFocus || senderPopup.visible)
                                          ? theme.accent
                                          : (senderHoverArea.containsMouse ? "#383b4a" : "#272934")

                            MouseArea {
                                id: senderHoverArea
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.NoButton
                            }

                            TextInput {
                                id: senderInput
                                objectName: "senderInput"
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                verticalAlignment: TextInput.AlignVCenter
                                font.pixelSize: 13
                                color: enabled ? "#f0f1f6" : "#6c6e7b"
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                clip: true
                                selectByMouse: true
                                Component.onCompleted: text = backend.sender

                                Connections {
                                    target: backend
                                    function onNamingChanged() {
                                        if (senderInput.text !== backend.sender)
                                            senderInput.text = backend.sender
                                    }
                                }

                                onTextEdited: {
                                    backend.sender = text
                                    senderPopup.showAllHistory = false
                                    var trimmed = text.trim()
                                    if (trimmed.length === 0) {
                                        if (senderPopup.visible)
                                            senderPopup.close()
                                        return
                                    }
                                    var matches = senderPopup.matchingSendersForQuery(trimmed)
                                    var exactSingle = (matches.length === 1 && matches[0].toLowerCase() === trimmed.toLowerCase())
                                    if (matches.length > 0 && !exactSingle) {
                                        if (!senderPopup.visible)
                                            senderPopup.open()
                                        senderPopup.highlightedIndex = 0
                                        senderListView.positionViewAtIndex(0, ListView.Contain)
                                    } else if (senderPopup.visible) {
                                        senderPopup.close()
                                    }
                                }

                                Keys.onDownPressed: function(event) {
                                    if ((backend.recentSenders || []).length === 0)
                                        return
                                    if (!senderPopup.visible) {
                                        var trimmed = senderInput.text.trim()
                                        senderPopup.showAllHistory = (trimmed.length === 0 ||
                                                                      senderPopup.matchingSendersForQuery(trimmed).length === 0)
                                        senderPopup.open()
                                        senderPopup.highlightedIndex = senderPopup.filteredSenders.length > 0 ? 0 : -1
                                    } else if (senderPopup.filteredSenders.length > 0) {
                                        senderPopup.highlightedIndex =
                                            (senderPopup.highlightedIndex + 1 + senderPopup.filteredSenders.length) %
                                            senderPopup.filteredSenders.length
                                    }
                                    if (senderPopup.highlightedIndex >= 0)
                                        senderListView.positionViewAtIndex(senderPopup.highlightedIndex, ListView.Contain)
                                    event.accepted = true
                                }

                                Keys.onUpPressed: function(event) {
                                    if (!senderPopup.visible || senderPopup.filteredSenders.length === 0)
                                        return
                                    if (senderPopup.highlightedIndex < 0) {
                                        senderPopup.highlightedIndex = senderPopup.filteredSenders.length - 1
                                    } else {
                                        senderPopup.highlightedIndex =
                                            (senderPopup.highlightedIndex - 1 + senderPopup.filteredSenders.length) %
                                            senderPopup.filteredSenders.length
                                    }
                                    senderListView.positionViewAtIndex(senderPopup.highlightedIndex, ListView.Contain)
                                    event.accepted = true
                                }

                                Keys.onReturnPressed: function(event) {
                                    if (senderPopup.commitHighlighted())
                                        event.accepted = true
                                }

                                Keys.onEnterPressed: function(event) {
                                    if (senderPopup.commitHighlighted())
                                        event.accepted = true
                                }

                                Keys.onEscapePressed: function(event) {
                                    if (senderPopup.visible) {
                                        senderPopup.close()
                                        event.accepted = true
                                    }
                                }

                                Label {
                                    anchors.fill: parent
                                    verticalAlignment: Text.AlignVCenter
                                    text: qsTr("Organization, sender, or counterparty")
                                    font.pixelSize: 13
                                    color: "#5d5f6c"
                                    elide: Text.ElideRight
                                    visible: senderInput.text.length === 0
                                }
                            }
                        }

                        AppButton {
                            id: senderHistoryBtn
                            objectName: "senderHistoryBtn"
                            visible: (backend.recentSenders || []).length > 0
                            text: "▾"
                            variant: "secondary"
                            iconOnly: true
                            implicitWidth: 34
                            implicitHeight: 34
                            active: senderPopup.visible
                            tooltipText: qsTr("Recent parties")
                            onClicked: {
                                if (senderPopup.visible) {
                                    senderPopup.close()
                                    return
                                }
                                senderPopup.showAllHistory = true
                                senderPopup.open()
                                var items = senderPopup.filteredSenders
                                var curIdx = items.indexOf(backend.sender)
                                senderPopup.highlightedIndex = curIdx >= 0 ? curIdx : (items.length > 0 ? 0 : -1)
                                if (senderPopup.highlightedIndex >= 0)
                                    senderListView.positionViewAtIndex(senderPopup.highlightedIndex, ListView.Contain)
                            }
                        }

                        Popup {
                            id: senderPopup
                            objectName: "senderPopup"
                            x: 0
                            width: senderFieldRow.width
                            property bool showAllHistory: true
                            property int highlightedIndex: -1
                            property real maxAvailHeight: 248
                            readonly property real desiredPopupHeight: Math.min(248, Math.max(1, filteredSenders.length) * 30 + 42)
                            height: Math.min(desiredPopupHeight, maxAvailHeight)
                            y: senderFieldRow.height + 4
                            padding: 6
                            focus: false
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                            function matchingSendersForQuery(qStr) {
                                var list = backend.recentSenders || []
                                var q = (qStr || "").trim().toLowerCase()
                                if (q.length === 0)
                                    return list
                                var tokens = q.split(/\s+/)
                                var out = []
                                for (var i = 0; i < list.length; ++i) {
                                    var item = String(list[i])
                                    var lower = item.toLowerCase()
                                    var ok = true
                                    for (var t = 0; t < tokens.length; ++t) {
                                        if (lower.indexOf(tokens[t]) < 0) {
                                            ok = false
                                            break
                                        }
                                    }
                                    if (ok)
                                        out.push(item)
                                }
                                return out
                            }

                            readonly property var filteredSenders: {
                                var _vis = senderPopup.visible
                                var _all = senderPopup.showAllHistory
                                var list = backend.recentSenders || []
                                if (_all || senderInput.text.trim().length === 0)
                                    return list
                                return matchingSendersForQuery(senderInput.text)
                            }

                            function commitHighlighted() {
                                if (!visible || highlightedIndex < 0 || highlightedIndex >= filteredSenders.length)
                                    return false
                                backend.sender = filteredSenders[highlightedIndex]
                                close()
                                return true
                            }

                            onAboutToShow: {
                                var pos = senderFieldRow.mapToItem(panel, 0, 0)
                                var spaceBelow = panel.height - (pos.y + senderFieldRow.height + 12)
                                maxAvailHeight = Math.max(120, spaceBelow)
                            }

                            Connections {
                                target: backend
                                function onSettingsChanged() {
                                    if (!senderPopup.visible)
                                        return
                                    var list = senderPopup.filteredSenders
                                    if (list.length === 0) {
                                        senderPopup.close()
                                    } else if (senderPopup.highlightedIndex >= list.length) {
                                        senderPopup.highlightedIndex = list.length - 1
                                    }
                                }
                            }

                            background: Rectangle {
                                color: "#191a22"
                                border.width: 1
                                border.color: "#353849"
                                radius: Math.min(7, theme.radius)
                            }

                            contentItem: ColumnLayout {
                                spacing: 4

                                ListView {
                                    id: senderListView
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 1
                                    model: senderPopup.visible ? senderPopup.filteredSenders : []
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                                    delegate: Rectangle {
                                        id: senderRow
                                        width: ListView.view ? ListView.view.width : 240
                                        height: 30
                                        radius: Math.min(4, theme.radius)
                                        readonly property bool isCur: backend.sender === modelData
                                        readonly property bool isHl: index === senderPopup.highlightedIndex
                                        readonly property bool rowHovered: senderRowMouse.containsMouse || senderRemoveMouse.containsMouse
                                        color: isCur
                                               ? "#1e2436"
                                               : ((rowHovered || isHl) ? "#252736" : "transparent")

                                        Rectangle {
                                            visible: senderRow.isCur
                                            anchors.left: parent.left
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            anchors.topMargin: 5
                                            anchors.bottomMargin: 5
                                            width: 2
                                            radius: 1
                                            color: theme.accent
                                        }

                                        MouseArea {
                                            id: senderRowMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onEntered: senderPopup.highlightedIndex = index
                                            onClicked: {
                                                backend.sender = modelData
                                                senderPopup.close()
                                            }
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 4
                                            spacing: 4

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData
                                                font.pixelSize: 12
                                                font.weight: senderRow.isCur ? Font.DemiBold : Font.Normal
                                                color: senderRow.isCur ? theme.accent : "#e6e7ef"
                                                elide: Text.ElideRight
                                                verticalAlignment: Text.AlignVCenter
                                            }

                                            Rectangle {
                                                id: senderRemoveBtn
                                                objectName: "senderRemoveBtn_" + index
                                                visible: senderRow.rowHovered || senderRow.isHl
                                                width: 22
                                                height: 22
                                                radius: Math.min(4, theme.radius)
                                                color: senderRemoveMouse.containsMouse ? "#2a2026" : "transparent"

                                                ToolTip.visible: senderRemoveMouse.containsMouse
                                                ToolTip.delay: 450
                                                ToolTip.text: qsTr("Remove from history")

                                                Label {
                                                    anchors.centerIn: parent
                                                    text: "✕"
                                                    font.pixelSize: 11
                                                    color: senderRemoveMouse.containsMouse ? "#f7768e" : "#7d8090"
                                                }

                                                MouseArea {
                                                    id: senderRemoveMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.removeRecentSender(modelData)
                                                }
                                            }
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 1
                                    color: "#242632"
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 6
                                    Layout.rightMargin: 4
                                    height: 24
                                    spacing: 6

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Recent parties")
                                        font.pixelSize: 10
                                        color: "#6d707e"
                                        elide: Text.ElideRight
                                    }

                                    AbstractButton {
                                        id: clearRecentSendersBtn
                                        objectName: "clearRecentSendersBtn"
                                        hoverEnabled: true
                                        padding: 4
                                        leftPadding: 6
                                        rightPadding: 6
                                        onClicked: {
                                            backend.clearRecentSenders()
                                            senderPopup.close()
                                        }

                                        background: Rectangle {
                                            radius: Math.min(4, theme.radius)
                                            color: clearRecentSendersBtn.hovered ? "#2a2026" : "transparent"
                                        }

                                        contentItem: Label {
                                            text: qsTr("Clear all")
                                            font.pixelSize: 11
                                            color: clearRecentSendersBtn.hovered ? "#f7768e" : "#8c8e9b"
                                        }
                                    }
                                }
                            }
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

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Subfolder (optional)")
                                font.pixelSize: 11
                                color: "#7f818d"
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }

                            AppButton {
                                objectName: "applySubfolderAllBtn"
                                visible: backend.documentCount > 1
                                text: qsTr("Apply to All")
                                variant: "secondary"
                                compact: true
                                implicitHeight: 22
                                enabled: !backend.busy
                                tooltipText: {
                                    var _l = translator.language
                                    return qsTr("Use this subfolder for all %n documents", "", backend.documentCount)
                                }
                                onClicked: backend.applySubfolderToAllDocuments()
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            AbstractButton {
                                id: subfolderTrigger
                                objectName: "subfolderTrigger"
                                Layout.fillWidth: true
                                height: 28
                                hoverEnabled: true
                                leftPadding: 10
                                rightPadding: 8
                                topPadding: 0
                                bottomPadding: 0
                                enabled: !backend.busy

                                ToolTip.visible: hovered && !subfolderPopup.visible && backend.selectedSubfolder.length > 0
                                ToolTip.delay: 450
                                ToolTip.text: backend.selectedSubfolder

                                onClicked: subfolderPopup.visible ? subfolderPopup.close() : subfolderPopup.open()

                                background: Rectangle {
                                    radius: Math.min(5, theme.radius)
                                    color: subfolderTrigger.enabled
                                           ? (subfolderTrigger.hovered ? "#20222d" : "#191a22")
                                           : "#14151b"
                                    border.width: 1
                                    border.color: (subfolderTrigger.activeFocus || subfolderTrigger.pressed || subfolderPopup.visible)
                                                  ? theme.accent
                                                  : (subfolderTrigger.hovered ? "#3a3d4e" : "#2b2d39")
                                }

                                contentItem: RowLayout {
                                    spacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        text: {
                                            var _l = translator.language
                                            return backend.selectedSubfolder.length > 0
                                                   ? backend.selectedSubfolder
                                                   : qsTr("None (save directly here)")
                                        }
                                        font.pixelSize: 12
                                        color: subfolderTrigger.enabled ? "#ececf2" : "#6d6f7b"
                                        elide: Text.ElideMiddle
                                        verticalAlignment: Text.AlignVCenter
                                    }

                                    Label {
                                        text: "▾"
                                        font.pixelSize: 11
                                        color: subfolderTrigger.enabled ? "#9a9ca8" : "#555763"
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }

                                Popup {
                                    id: subfolderPopup
                                    objectName: "subfolderPopup"
                                    width: Math.min(Math.max(subfolderTrigger.width, 286), panel.width - 16)
                                    property bool flippedAbove: false
                                    property real maxAvailHeight: 310
                                    readonly property real desiredPopupHeight: Math.min(310, Math.max(150, Math.max(2, filteredItems.length) * 30 + 58))
                                    height: Math.min(desiredPopupHeight, maxAvailHeight)
                                    y: flippedAbove ? (-height - 4) : (subfolderTrigger.height + 4)
                                    padding: 8
                                    focus: true
                                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                                    property int highlightedIndex: -1

                                    readonly property var filteredItems: {
                                        var _l = translator.language
                                        var _vis = subfolderPopup.visible
                                        var rawQ = (panel.subfolderSearchText || "").trim().toLowerCase().replace(/\\/g, "/")
                                        var tokens = rawQ.length > 0 ? rawQ.split(/\s+/) : []
                                        var items = []

                                        var noneLabel = qsTr("None (save directly here)")
                                        var includeNone = true
                                        if (tokens.length > 0) {
                                            var noneHay = (noneLabel + " none root").toLowerCase()
                                            for (var t0 = 0; t0 < tokens.length; ++t0) {
                                                if (noneHay.indexOf(tokens[t0]) < 0) {
                                                    includeNone = false
                                                    break
                                                }
                                            }
                                        }
                                        if (includeNone) {
                                            items.push({
                                                value: "",
                                                isNone: true,
                                                parentPrefix: "",
                                                leafName: noneLabel,
                                                depth: 0
                                            })
                                        }

                                        var list = backend.subfolders || []
                                        for (var i = 0; i < list.length; ++i) {
                                            var path = String(list[i]).replace(/\\/g, "/")
                                            if (tokens.length > 0) {
                                                var lower = path.toLowerCase()
                                                var matched = true
                                                for (var t = 0; t < tokens.length; ++t) {
                                                    if (lower.indexOf(tokens[t]) < 0) {
                                                        matched = false
                                                        break
                                                    }
                                                }
                                                if (!matched)
                                                    continue
                                            }
                                            var segs = path.split("/").filter(function(s) { return s.length > 0 })
                                            var depth = Math.max(0, segs.length - 1)
                                            var leaf = segs.length > 0 ? segs[segs.length - 1] : path
                                            var prefix = segs.length > 1 ? (segs.slice(0, segs.length - 1).join(" / ") + " / ") : ""
                                            items.push({
                                                value: list[i],
                                                isNone: false,
                                                parentPrefix: prefix,
                                                leafName: leaf,
                                                depth: depth
                                            })
                                        }
                                        return items
                                    }

                                    function resetHighlight() {
                                        var list = filteredItems
                                        if (!list || list.length === 0) {
                                            highlightedIndex = -1
                                            return
                                        }
                                        for (var i = 0; i < list.length; ++i) {
                                            if (list[i].value === backend.selectedSubfolder) {
                                                highlightedIndex = i
                                                return
                                            }
                                        }
                                        highlightedIndex = 0
                                    }

                                    function moveHighlight(delta) {
                                        var list = filteredItems
                                        if (!list || list.length === 0) {
                                            highlightedIndex = -1
                                            return
                                        }
                                        var next = highlightedIndex < 0 ? 0 : Math.max(0, Math.min(list.length - 1, highlightedIndex + delta))
                                        highlightedIndex = next
                                        subfolderListView.positionViewAtIndex(next, ListView.Contain)
                                    }

                                    function chooseEntry(item) {
                                        if (!item)
                                            return
                                        backend.selectedSubfolder = item.value
                                        subfolderPopup.close()
                                    }

                                    function activateHighlighted() {
                                        var list = filteredItems
                                        if (!list || list.length === 0)
                                            return
                                        var idx = (highlightedIndex >= 0 && highlightedIndex < list.length) ? highlightedIndex : 0
                                        chooseEntry(list[idx])
                                    }

                                    onAboutToShow: {
                                        var pos = subfolderTrigger.mapToItem(panel, 0, 0)
                                        var desiredX = 0
                                        if (pos.x + width > panel.width - 8)
                                            desiredX = panel.width - 8 - pos.x - width
                                        if (pos.x + desiredX < 8)
                                            desiredX = 8 - pos.x
                                        x = desiredX

                                        var spaceBelow = panel.height - (pos.y + subfolderTrigger.height + 12)
                                        var spaceAbove = pos.y - 12
                                        panel.subfolderSearchText = ""
                                        subfolderSearchInput.text = ""
                                        resetHighlight()

                                        var targetH = subfolderPopup.desiredPopupHeight
                                        var openUp = (spaceBelow < targetH && spaceAbove > spaceBelow)
                                        subfolderPopup.flippedAbove = openUp
                                        subfolderPopup.maxAvailHeight = Math.max(140, openUp ? spaceAbove : spaceBelow)
                                    }

                                    onOpened: Qt.callLater(function() {
                                        subfolderSearchInput.forceActiveFocus()
                                    })

                                    background: Rectangle {
                                        color: "#181922"
                                        border.width: 1
                                        border.color: "#323444"
                                        radius: Math.min(6, theme.radius)
                                    }

                                    contentItem: ColumnLayout {
                                        spacing: 6

                                        Rectangle {
                                            Layout.fillWidth: true
                                            height: 28
                                            radius: Math.min(5, theme.radius)
                                            color: "#101116"
                                            border.width: 1
                                            border.color: subfolderSearchInput.activeFocus ? theme.accent : "#272934"

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 9
                                                anchors.rightMargin: 6
                                                spacing: 4

                                                TextInput {
                                                    id: subfolderSearchInput
                                                    objectName: "subfolderSearchInput"
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    font.pixelSize: 12
                                                    color: "#f0f1f6"
                                                    selectionColor: theme.accent
                                                    selectedTextColor: theme.accentForeground
                                                    clip: true
                                                    selectByMouse: true
                                                    onTextChanged: {
                                                        panel.subfolderSearchText = text
                                                        subfolderPopup.highlightedIndex = subfolderPopup.filteredItems.length > 0 ? 0 : -1
                                                        subfolderListView.positionViewAtBeginning()
                                                    }
                                                    Keys.onDownPressed: function(event) {
                                                        subfolderPopup.moveHighlight(1)
                                                        event.accepted = true
                                                    }
                                                    Keys.onUpPressed: function(event) {
                                                        subfolderPopup.moveHighlight(-1)
                                                        event.accepted = true
                                                    }
                                                    Keys.onReturnPressed: function(event) {
                                                        subfolderPopup.activateHighlighted()
                                                        event.accepted = true
                                                    }
                                                    Keys.onEnterPressed: function(event) {
                                                        subfolderPopup.activateHighlighted()
                                                        event.accepted = true
                                                    }
                                                    Keys.onEscapePressed: function(event) {
                                                        if (text.length > 0)
                                                            text = ""
                                                        else
                                                            subfolderPopup.close()
                                                        event.accepted = true
                                                    }

                                                    Label {
                                                        anchors.fill: parent
                                                        verticalAlignment: Text.AlignVCenter
                                                        text: qsTr("Search folders...")
                                                        font.pixelSize: 12
                                                        color: "#5d5f6c"
                                                        elide: Text.ElideRight
                                                        visible: subfolderSearchInput.text.length === 0
                                                    }
                                                }

                                                AppButton {
                                                    visible: subfolderSearchInput.text.length > 0
                                                    text: "✕"
                                                    variant: "ghost"
                                                    compact: true
                                                    iconOnly: true
                                                    implicitWidth: 20
                                                    implicitHeight: 20
                                                    onClicked: {
                                                        subfolderSearchInput.text = ""
                                                        subfolderSearchInput.forceActiveFocus()
                                                    }
                                                }
                                            }
                                        }

                                        ListView {
                                            id: subfolderListView
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            clip: true
                                            spacing: 1
                                            model: subfolderPopup.visible ? subfolderPopup.filteredItems : []
                                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                                            Label {
                                                visible: subfolderListView.count === 0
                                                anchors.centerIn: parent
                                                text: qsTr("No matching folders")
                                                font.pixelSize: 12
                                                color: "#7f8294"
                                            }

                                            delegate: Rectangle {
                                                id: subRow
                                                width: ListView.view ? ListView.view.width : 240
                                                height: 30
                                                radius: Math.min(4, theme.radius)
                                                readonly property bool isCur: Boolean(modelData && backend.selectedSubfolder === modelData.value)
                                                readonly property bool isHl: index === subfolderPopup.highlightedIndex
                                                readonly property bool isSearching: panel.subfolderSearchText.trim().length > 0
                                                color: isCur
                                                       ? "#1e2436"
                                                       : ((subRowMouse.containsMouse || isHl) ? "#232533" : "transparent")

                                                Rectangle {
                                                    visible: subRow.isCur
                                                    anchors.left: parent.left
                                                    anchors.top: parent.top
                                                    anchors.bottom: parent.bottom
                                                    anchors.topMargin: 5
                                                    anchors.bottomMargin: 5
                                                    width: 2
                                                    radius: 1
                                                    color: theme.accent
                                                }

                                                RowLayout {
                                                    id: subRowContent
                                                    anchors.fill: parent
                                                    anchors.leftMargin: subRow.isSearching
                                                                        ? 10
                                                                        : 10 + Math.min(modelData ? modelData.depth : 0, 3) * 12
                                                    anchors.rightMargin: 10
                                                    spacing: 0

                                                    Label {
                                                        visible: Boolean(modelData && modelData.parentPrefix && modelData.parentPrefix.length > 0)
                                                        text: modelData ? modelData.parentPrefix : ""
                                                        font.pixelSize: 12
                                                        color: "#7c7f90"
                                                        elide: Text.ElideMiddle
                                                        Layout.maximumWidth: subRowContent.width * 0.62
                                                        verticalAlignment: Text.AlignVCenter
                                                    }

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData ? modelData.leafName : ""
                                                        font.pixelSize: 12
                                                        font.weight: subRow.isCur ? Font.DemiBold : Font.Medium
                                                        color: subRow.isCur ? "#ffffff" : (modelData && modelData.isNone ? "#a8aab8" : "#ececf2")
                                                        elide: Text.ElideRight
                                                        verticalAlignment: Text.AlignVCenter
                                                    }
                                                }

                                                MouseArea {
                                                    id: subRowMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onEntered: subfolderPopup.highlightedIndex = index
                                                    onClicked: subfolderPopup.chooseEntry(modelData)
                                                }
                                            }
                                        }
                                    }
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

                        Rectangle {
                            objectName: "mixedSubfoldersHint"
                            Layout.fillWidth: true
                            visible: backend.documentsHaveMixedSubfolders
                            implicitHeight: mixedSubfolderLabel.implicitHeight + 8
                            radius: Math.min(5, theme.radius)
                            color: "#221c12"
                            border.width: 1
                            border.color: "#524020"

                            Label {
                                id: mixedSubfolderLabel
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                anchors.topMargin: 4
                                anchors.bottomMargin: 4
                                text: {
                                    var _l = translator.language
                                    return qsTr("Documents in this batch target different folders.")
                                }
                                font.pixelSize: 11
                                color: "#e8be72"
                                wrapMode: Text.WordWrap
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
                                placeholderText: qsTr("New subfolder (e.g. Medical/Dental)")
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
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                text: qsTr("Searchable OCR (PDF/A)")
                                font.pixelSize: 13
                                color: "#e6e6ec"
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            Rectangle {
                                objectName: "ocrPreStatusBadge"
                                readonly property bool ready: backend.preOcrReadyCount >= backend.pageCount
                                visible: backend.ocrEnabled && backend.pageCount > 0 &&
                                         (ready || backend.preOcrBusy || backend.preOcrReadyCount > 0)
                                implicitWidth: ocrStatusBadgeLbl.implicitWidth + 10
                                implicitHeight: 18
                                radius: Math.min(4, theme.radius)
                                color: ready ? "#1c2b21" : "#1e2436"
                                border.width: 1
                                border.color: ready ? "#355a3f" : "#38476b"

                                Label {
                                    id: ocrStatusBadgeLbl
                                    anchors.centerIn: parent
                                    font.pixelSize: 10
                                    font.weight: Font.Medium
                                    color: parent.ready ? "#9ece6a" : "#9db8f2"
                                    text: {
                                        var _l = translator.language
                                        return parent.ready
                                               ? qsTr("OCR ready")
                                               : qsTr("OCR %1/%2").arg(backend.preOcrReadyCount).arg(backend.pageCount)
                                    }
                                }
                            }
                        }

                        Label {
                            text: backend.ocrLanguageDisplay
                            font.pixelSize: 11
                            color: "#7f818d"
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

                // Optional AES-256 PDF encryption toggle + password field (session-only)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1

                        Label {
                            text: qsTr("Password Protect PDF")
                            font.pixelSize: 13
                            color: "#e6e6ec"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Label {
                            text: qsTr("AES-256 encryption · not saved")
                            font.pixelSize: 11
                            color: backend.pdfEncryptEnabled ? theme.accent : "#7f818d"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    AppSwitch {
                        checked: backend.pdfEncryptEnabled
                        enabled: !backend.busy
                        onToggled: {
                            backend.pdfEncryptEnabled = checked
                            if (!checked)
                                panel.showPdfPassword = false
                        }
                    }
                }

                AppField {
                    id: pdfPasswordField
                    Layout.fillWidth: true
                    compact: true
                    visible: backend.pdfEncryptEnabled
                    placeholderText: qsTr("Enter PDF password")
                    text: backend.pdfPassword
                    echoMode: panel.showPdfPassword ? TextInput.Normal : TextInput.Password
                    trailingText: panel.showPdfPassword ? qsTr("Hide") : qsTr("Show")
                    onTextEdited: function(v) { backend.pdfPassword = v }
                    onTrailingClicked: panel.showPdfPassword = !panel.showPdfPassword
                }
            }
        }

        // Pinned notification tray (always visible above footer without scrolling)
        Rectangle {
            Layout.fillWidth: true
            color: "#151519"
            visible: backend.busy || backend.errorMessage.length > 0 || backend.statusMessage.length > 0
            implicitHeight: statusTrayCol.implicitHeight + 16

            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }

            ColumnLayout {
                id: statusTrayCol
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                anchors.topMargin: 8
                anchors.bottomMargin: 8
                spacing: 6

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

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                Layout.fillWidth: true
                                text: backend.errorMessage
                                font.pixelSize: 12
                                color: "#f7a1b0"
                                wrapMode: Text.WordWrap
                            }

                            AppButton {
                                text: "✕"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitWidth: 20
                                implicitHeight: 20
                                Layout.alignment: Qt.AlignTop
                                onClicked: backend.clearMessages()
                            }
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

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                Layout.fillWidth: true
                                text: backend.statusMessage
                                font.pixelSize: 12
                                color: "#a7df92"
                                wrapMode: Text.WrapAnywhere
                            }

                            AppButton {
                                text: "✕"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitWidth: 20
                                implicitHeight: 20
                                Layout.alignment: Qt.AlignTop
                                onClicked: backend.clearMessages()
                            }
                        }

                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            visible: backend.lastArchivedLocation.length > 0 || backend.lastExportedPdfPath.length > 0

                            AppButton {
                                objectName: "openArchivedFileBtn"
                                text: qsTr("Open File")
                                variant: "secondary"
                                compact: true
                                visible: backend.lastArchivedLocation.length > 0 || backend.lastExportedPdfPath.length > 0
                                tooltipText: qsTr("Open generated PDF in your default viewer")
                                onClicked: backend.openLastArchivedFile()
                            }

                            AppButton {
                                objectName: "openArchiveFolderBtn"
                                text: qsTr("Open Archive Folder")
                                variant: "secondary"
                                compact: true
                                visible: backend.lastArchivedLocation.length > 0
                                tooltipText: qsTr("Open archive folder and select the generated PDF")
                                onClicked: backend.openLastArchived()
                            }

                            AppButton {
                                objectName: "copyLastArchivedBtn"
                                text: {
                                    var _l = translator.language
                                    return backend.lastExportedPdfCount > 1
                                           ? qsTr("Copy %n PDFs", "", backend.lastExportedPdfCount)
                                           : qsTr("Copy PDF")
                                }
                                variant: "secondary"
                                compact: true
                                visible: backend.lastExportedPdfPath.length > 0
                                enabled: !backend.busy
                                tooltipText: {
                                    var _l = translator.language
                                    return backend.lastExportedPdfCount > 1
                                           ? qsTr("Copy all %n archived PDF files to clipboard", "", backend.lastExportedPdfCount)
                                           : qsTr("Copy generated PDF file to clipboard")
                                }
                                onClicked: backend.copyLastArchivedPdf()
                            }

                            AppButton {
                                objectName: "newDocumentBtn"
                                text: qsTr("New Document")
                                variant: "secondary"
                                compact: true
                                visible: backend.pageCount > 0 && !backend.hasUnsavedWork
                                enabled: !backend.busy
                                tooltipText: qsTr("Clear archived pages and start a new document (Ctrl+N)")
                                onClicked: backend.clearDocument()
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

                Rectangle {
                    Layout.fillWidth: true
                    visible: backend.canOverwriteSourcePdf
                    implicitHeight: overwriteRow.implicitHeight + 10
                    radius: Math.min(6, theme.radius)
                    color: "#1b1d28"
                    border.color: "#2d3247"

                    RowLayout {
                        id: overwriteRow
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 6
                        anchors.topMargin: 5
                        anchors.bottomMargin: 5
                        spacing: 6

                        Label {
                            Layout.fillWidth: true
                            text: {
                                var _l = translator.language
                                return qsTr("Editing %1").arg(backend.editableSourcePdfName)
                            }
                            font.pixelSize: 11
                            color: "#cfd2e0"
                            elide: Text.ElideMiddle
                            verticalAlignment: Text.AlignVCenter
                        }

                        AppButton {
                            objectName: "overwriteSourcePdfBtn"
                            text: qsTr("Save Original")
                            variant: "secondary"
                            compact: true
                            enabled: !backend.busy
                            tooltipText: qsTr("Overwrite the opened original PDF file with your changes")
                            onClicked: panel.requestOverwriteOriginal()
                        }
                    }
                }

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
