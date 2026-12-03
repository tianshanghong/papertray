import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: strip
    color: "#121216"

    property bool horizontal: false
    signal requestClear()

    function closeOpenPopups() {
        if (pageContextMenu.visible) {
            pageContextMenu.close()
            return true
        }
        return false
    }

    function computeDropSlot(listView, pointerPos, isHorizontal) {
        var contentPos = pointerPos + (isHorizontal ? listView.contentX : listView.contentY)
        var rtlHoriz = isHorizontal && listView.effectiveLayoutDirection === Qt.RightToLeft
        var items = []
        var children = listView.contentItem.children
        for (var i = 0; i < children.length; ++i) {
            var c = children[i]
            if (c && c.pageIdx !== undefined && c.pageIdx >= 0 && c.visible)
                items.push(c)
        }
        if (items.length === 0)
            return { slot: 0, indicatorPos: 4 }
        items.sort(function(a, b) { return a.pageIdx - b.pageIdx })

        var slot = items[items.length - 1].pageIdx + 1
        for (var k = 0; k < items.length; ++k) {
            var it = items[k]
            var mid = isHorizontal ? (it.x + it.width * 0.5) : (it.y + it.height * 0.5)
            var hit = rtlHoriz ? (contentPos >= mid) : (contentPos <= mid)
            if (hit) {
                slot = it.pageIdx
                break
            }
        }

        var ind = 4
        var scrollOff = isHorizontal ? listView.contentX : listView.contentY
        var foundTarget = null
        var foundPrev = null
        for (var j = 0; j < items.length; ++j) {
            if (items[j].pageIdx === slot)
                foundTarget = items[j]
            if (items[j].pageIdx === slot - 1)
                foundPrev = items[j]
        }
        if (foundTarget && foundPrev) {
            if (rtlHoriz)
                ind = (foundTarget.x + foundTarget.width + foundPrev.x) * 0.5 - scrollOff - 1
            else if (isHorizontal)
                ind = (foundPrev.x + foundPrev.width + foundTarget.x) * 0.5 - scrollOff - 1
            else
                ind = (foundPrev.y + foundPrev.height + foundTarget.y) * 0.5 - scrollOff - 1
        } else if (foundTarget) {
            if (rtlHoriz)
                ind = foundTarget.x + foundTarget.width - scrollOff + 2
            else
                ind = isHorizontal ? (foundTarget.x - scrollOff - 4) : (foundTarget.y - scrollOff - 4)
        } else if (foundPrev) {
            if (rtlHoriz)
                ind = foundPrev.x - scrollOff - 4
            else
                ind = isHorizontal
                          ? (foundPrev.x + foundPrev.width - scrollOff + 2)
                          : (foundPrev.y + foundPrev.height - scrollOff + 2)
        }
        return { slot: slot, indicatorPos: ind }
    }

    Connections {
        target: backend
        function onPagesChanged() {
            if (pageContextMenu.visible && pageContextMenu.ctxIndex >= backend.pageCount)
                pageContextMenu.close()
            if (vListView.dragActive)
                vListView.resetDrag()
            if (hListView.dragActive)
                hListView.resetDrag()
        }
    }

    Popup {
        id: pageContextMenu
        objectName: "pageContextMenu"
        property int ctxIndex: -1
        property real pendingLocalX: 8
        property real pendingLocalY: 8
        width: 236
        padding: 4
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        function openForPage(idx, targetItem, localX, localY) {
            if (idx < 0 || idx >= backend.pageCount)
                return
            backend.selectPage(idx)
            ctxIndex = idx
            var pt = targetItem.mapToItem(strip, localX, localY)
            pendingLocalX = pt.x
            pendingLocalY = pt.y
            open()
        }

        onAboutToShow: {
            var scenePt = strip.mapToItem(null, pendingLocalX, pendingLocalY)
            var maxW = Overlay.overlay ? Overlay.overlay.width : Math.max(strip.width, 640)
            var maxH = Overlay.overlay ? Overlay.overlay.height : Math.max(strip.height, 480)
            var clampedX = Math.max(8, Math.min(scenePt.x, maxW - width - 8))
            var clampedY = Math.max(8, Math.min(scenePt.y, maxH - implicitHeight - 8))
            var rel = strip.mapFromItem(null, clampedX, clampedY)
            x = rel.x
            y = rel.y
        }

        background: Rectangle {
            color: "#16171f"
            border.width: 1
            border.color: "#323444"
            radius: Math.min(6, theme.radius)
        }

        component StripMenuItem : ItemDelegate {
            id: menuItem
            Layout.fillWidth: true
            implicitHeight: 30
            leftPadding: 10
            rightPadding: 10
            topPadding: 0
            bottomPadding: 0
            hoverEnabled: true

            contentItem: Label {
                text: menuItem.text
                font.pixelSize: 12
                color: !menuItem.enabled ? "#5d606e" : (menuItem.hovered ? "#ffffff" : "#dcdee6")
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            background: Rectangle {
                radius: Math.min(4, theme.radius)
                color: (menuItem.enabled && menuItem.hovered) ? "#232533" : "transparent"
            }
        }

        contentItem: ColumnLayout {
            spacing: 2

            StripMenuItem {
                text: qsTr("Scan Before Page %1").arg(pageContextMenu.ctxIndex + 1)
                enabled: !backend.busy && backend.scanners.length > 0 && pageContextMenu.ctxIndex >= 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.scanInsertBefore(target)
                }
            }

            StripMenuItem {
                text: qsTr("Scan After Page %1").arg(pageContextMenu.ctxIndex + 1)
                enabled: !backend.busy && backend.scanners.length > 0 && pageContextMenu.ctxIndex >= 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.scanInsertAfter(target)
                }
            }

            StripMenuItem {
                text: qsTr("Rescan & Replace Page %1").arg(pageContextMenu.ctxIndex + 1)
                enabled: !backend.busy && backend.scanners.length > 0 && pageContextMenu.ctxIndex >= 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.scanReplacePage(target)
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                height: 1
                color: "#242531"
            }

            StripMenuItem {
                text: qsTr("Import Files Before...")
                enabled: !backend.busy && pageContextMenu.ctxIndex >= 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.openImportInsertBefore(target)
                }
            }

            StripMenuItem {
                text: qsTr("Import Files After...")
                enabled: !backend.busy && pageContextMenu.ctxIndex >= 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.openImportInsertAfter(target)
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                height: 1
                color: "#242531"
            }

            StripMenuItem {
                text: qsTr("Move Up")
                enabled: !backend.busy && pageContextMenu.ctxIndex > 0
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.movePage(target, target - 1)
                }
            }

            StripMenuItem {
                text: qsTr("Move Down")
                enabled: !backend.busy && pageContextMenu.ctxIndex >= 0 && pageContextMenu.ctxIndex + 1 < backend.pageCount
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.movePage(target, target + 1)
                }
            }

            StripMenuItem {
                text: qsTr("Delete Page")
                enabled: !backend.busy && pageContextMenu.ctxIndex >= 0 && pageContextMenu.ctxIndex < backend.pageCount
                onClicked: {
                    var target = pageContextMenu.ctxIndex
                    pageContextMenu.close()
                    backend.deletePage(target)
                }
            }
        }
    }

    // Vertical layout (wide mode)
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: !strip.horizontal

        Item {
            Layout.fillWidth: true
            height: 40

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 4

                Label {
                    text: {
                        var _l = translator.language
                        return backend.pageCount === 0
                               ? qsTr("Pages")
                               : qsTr("%n pages", "", backend.pageCount)
                    }
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#c8c9d4"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                AppButton {
                    text: qsTr("✦ Split")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount >= 2
                    enabled: !backend.busy && !backend.aiBusy
                    tooltipText: qsTr("Auto-split stack into documents with AI (Ctrl+Shift+G)")
                    onClicked: backend.autoSplitWithAi()
                }

                AppButton {
                    text: qsTr("Clear")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount > 0
                    enabled: !backend.busy
                    onClicked: strip.requestClear()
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

        ListView {
            id: vListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            topMargin: 8
            bottomMargin: 8
            model: !strip.horizontal ? backend.pagesModel : []
            currentIndex: backend.selectedPageIndex

            property int dragSourceIndex: -1
            property int dropTargetIndex: -1
            property real dropIndicatorPos: 0
            property bool dragActive: false
            property real dragPointerX: 0
            property real dragPointerY: 0
            property string dragThumbUrl: ""
            property string dragBadgeText: ""

            function resetDrag() {
                dragSourceIndex = -1
                dropTargetIndex = -1
                dragActive = false
                dragThumbUrl = ""
                dragBadgeText = ""
            }

            function updateDragAt(px, py) {
                dragPointerX = px
                dragPointerY = py
                var res = strip.computeDropSlot(vListView, py, false)
                dropTargetIndex = res.slot
                dropIndicatorPos = res.indicatorPos
            }

            Timer {
                interval: 16
                repeat: true
                running: vListView.dragActive && !strip.horizontal
                onTriggered: {
                    var minY = vListView.originY
                    var maxY = Math.max(minY, vListView.originY + vListView.contentHeight - vListView.height)
                    if (vListView.dragPointerY < 28 && vListView.contentY > minY) {
                        vListView.contentY = Math.max(minY, vListView.contentY - 6)
                        vListView.updateDragAt(vListView.dragPointerX, vListView.dragPointerY)
                    } else if (vListView.dragPointerY > vListView.height - 28 && vListView.contentY < maxY) {
                        vListView.contentY = Math.min(maxY, vListView.contentY + 6)
                        vListView.updateDragAt(vListView.dragPointerX, vListView.dragPointerY)
                    }
                }
            }

            Connections {
                target: backend
                function onBusyChanged() {
                    if (backend.busy && vListView.dragActive)
                        vListView.resetDrag()
                }
            }

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            Rectangle {
                z: 25
                x: 10
                width: Math.max(0, parent.width - 20)
                height: 3
                radius: 1.5
                y: Math.max(2, Math.min(parent.height - 5, vListView.dropIndicatorPos))
                color: theme.accent
                visible: vListView.dragActive && vListView.dropTargetIndex >= 0 &&
                         vListView.dropTargetIndex !== vListView.dragSourceIndex &&
                         vListView.dropTargetIndex !== vListView.dragSourceIndex + 1
            }

            Rectangle {
                z: 30
                visible: vListView.dragActive && vListView.dragThumbUrl.length > 0
                width: 112
                height: 126
                x: Math.max(8, Math.min(vListView.width - width - 8, vListView.dragPointerX - width * 0.5))
                y: Math.max(4, Math.min(vListView.height - height - 4, vListView.dragPointerY - height * 0.5))
                radius: Math.min(6, theme.radius)
                color: "#ee1d1e28"
                border.width: 2
                border.color: theme.accent

                Image {
                    anchors.fill: parent
                    anchors.margins: 6
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    source: vListView.dragThumbUrl
                }

                Rectangle {
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 6
                    width: vGhostBadge.implicitWidth + 10
                    height: 18
                    radius: Math.min(4, theme.radius)
                    color: theme.accent

                    Label {
                        id: vGhostBadge
                        anchors.centerIn: parent
                        text: vListView.dragBadgeText
                        font.pixelSize: 10
                        font.weight: Font.Bold
                        color: theme.accentForeground
                    }
                }
            }

            delegate: Item {
                id: vDelegateRoot
                width: ListView.view.width
                readonly property int pageIdx: index
                readonly property bool showDocHeader: backend.documentCount > 1 && (index === 0 || modelData.startsNewDoc)
                readonly property bool isSelected: index === backend.selectedPageIndex
                height: showDocHeader ? 200 : 174
                ListView.delayRemove: vListView.dragActive && vListView.dragSourceIndex === index

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.bottomMargin: 4
                    spacing: 4

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 22
                        visible: vDelegateRoot.showDocHeader
                        radius: Math.min(4, theme.radius)
                        color: modelData.docIndex === backend.activeDocumentIndex ? "#1d202d" : "#16171f"
                        border.width: 1
                        border.color: modelData.docIndex === backend.activeDocumentIndex ? theme.accent : "#272936"

                        MouseArea {
                            anchors.fill: parent
                            onClicked: backend.selectPage(index)
                        }

                        Label {
                            anchors.fill: parent
                            anchors.leftMargin: 7
                            anchors.rightMargin: 7
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            text: qsTr("Doc %1").arg(modelData.docNumber)
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            color: modelData.docIndex === backend.activeDocumentIndex ? theme.accent : "#b9bbc8"
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: Math.min(6, theme.radius)
                        color: vDelegateRoot.isSelected ? "#1d1e28" : "#17171d"
                        border.width: vDelegateRoot.isSelected ? 2 : 1
                        border.color: vDelegateRoot.isSelected ? theme.accent : "#272732"
                        opacity: (vListView.dragActive && vListView.dragSourceIndex === index) ? 0.42 : 1.0

                        MouseArea {
                            id: vDragArea
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            preventStealing: !backend.busy && backend.pageCount > 1
                            property real pressStartX: 0
                            property real pressStartY: 0
                            property bool dragTriggered: false

                            onPressed: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    pageContextMenu.openForPage(index, vDragArea, mouse.x, mouse.y)
                                    mouse.accepted = true
                                    return
                                }
                                pressStartX = mouse.x
                                pressStartY = mouse.y
                                dragTriggered = false
                            }

                            onPositionChanged: function(mouse) {
                                if (!(pressedButtons & Qt.LeftButton) || backend.busy || backend.pageCount <= 1) {
                                    dragTriggered = false
                                    return
                                }
                                if (dragTriggered && !vListView.dragActive) {
                                    dragTriggered = false
                                    return
                                }
                                var dx = mouse.x - pressStartX
                                var dy = mouse.y - pressStartY
                                if (!dragTriggered && (dx * dx + dy * dy) > 64) {
                                    dragTriggered = true
                                    vListView.dragSourceIndex = index
                                    vListView.dragThumbUrl = modelData.thumbUrl
                                    vListView.dragBadgeText = backend.documentCount > 1
                                                                  ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                                                  : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                    vListView.dragActive = true
                                }
                                if (dragTriggered && vListView.dragActive) {
                                    var pt = vDragArea.mapToItem(vListView, mouse.x, mouse.y)
                                    vListView.updateDragAt(pt.x, pt.y)
                                }
                            }

                            onReleased: function(mouse) {
                                if (mouse.button !== Qt.LeftButton)
                                    return
                                if (dragTriggered) {
                                    var active = vListView.dragActive
                                    var from = vListView.dragSourceIndex
                                    var slot = vListView.dropTargetIndex
                                    vListView.resetDrag()
                                    dragTriggered = false
                                    if (active && from >= 0 && slot >= 0) {
                                        var to = (slot > from) ? (slot - 1) : slot
                                        if (to !== from && to >= 0 && to < backend.pageCount)
                                            backend.movePage(from, to)
                                    }
                                } else {
                                    backend.selectPage(index)
                                }
                            }

                            onCanceled: {
                                if (dragTriggered) {
                                    vListView.resetDrag()
                                    dragTriggered = false
                                }
                            }

                            Component.onDestruction: {
                                if (dragTriggered) {
                                    vListView.resetDrag()
                                    dragTriggered = false
                                }
                            }
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 7
                            spacing: 5

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: Math.min(4, theme.radius)
                                color: "#0c0c10"
                                clip: true

                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: true
                                    cache: false
                                    source: modelData.thumbUrl
                                }

                                Rectangle {
                                    anchors.top: parent.top
                                    anchors.left: parent.left
                                    anchors.margins: 5
                                    width: vNumLabel.implicitWidth + 10
                                    height: 20
                                    radius: Math.min(4, theme.radius)
                                    color: vDelegateRoot.isSelected ? theme.accent : "#cc141418"

                                    Label {
                                        id: vNumLabel
                                        anchors.centerIn: parent
                                        text: backend.documentCount > 1
                                              ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                              : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                        font.pixelSize: 11
                                        font.weight: Font.Bold
                                        color: vDelegateRoot.isSelected ? theme.accentForeground : "#e8e8ee"
                                    }
                                }

                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    anchors.right: parent.right
                                    anchors.margins: 5
                                    visible: modelData.isLosslessPdf === true
                                    width: vPdfLabel.implicitWidth + 8
                                    height: 16
                                    radius: Math.min(3, theme.radius)
                                    color: "#cc182436"
                                    border.width: 1
                                    border.color: "#4a6fa5"

                                    Label {
                                        id: vPdfLabel
                                        anchors.centerIn: parent
                                        text: "PDF"
                                        font.pixelSize: 9
                                        font.weight: Font.Bold
                                        color: "#b7d5ff"
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                AppButton {
                                    text: "↑"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 24
                                    enabled: !backend.busy && index > 0
                                    onClicked: backend.movePage(index, index - 1)
                                }
                                AppButton {
                                    text: "↓"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 24
                                    enabled: !backend.busy && index + 1 < backend.pageCount
                                    onClicked: backend.movePage(index, index + 1)
                                }
                                AppButton {
                                    text: "↻"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 24
                                    enabled: !backend.busy
                                    onClicked: backend.rotatePage(index, 90)
                                }
                                AppButton {
                                    text: "✂"
                                    variant: "ghost"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 24
                                    visible: index > 0
                                    active: modelData.startsNewDoc
                                    tooltipText: qsTr("Split / merge document here (S)")
                                    enabled: !backend.busy
                                    onClicked: backend.toggleSplitAtPage(index)
                                }
                                Item { Layout.fillWidth: true }
                                AppButton {
                                    text: "✕"
                                    variant: "ghost-danger"
                                    compact: true
                                    iconOnly: true
                                    implicitHeight: 24
                                    enabled: !backend.busy
                                    onClicked: backend.deletePage(index)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Horizontal layout (compact / tiled mode)
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: strip.horizontal

        Item {
            Layout.preferredWidth: 88
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 7
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: {
                        var _l = translator.language
                        return qsTr("%n pages", "", backend.pageCount)
                    }
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#c8c9d4"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }

                Item { Layout.fillHeight: true }

                AppButton {
                    Layout.fillWidth: true
                    text: qsTr("✦ Split")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount >= 2
                    enabled: !backend.busy && !backend.aiBusy
                    tooltipText: qsTr("Auto-split stack into documents with AI (Ctrl+Shift+G)")
                    onClicked: backend.autoSplitWithAi()
                }

                AppButton {
                    Layout.fillWidth: true
                    text: qsTr("Clear")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount > 0
                    enabled: !backend.busy
                    onClicked: strip.requestClear()
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: "#22222b"
            }
        }

        ListView {
            id: hListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: ListView.Horizontal
            clip: true
            spacing: 8
            leftMargin: 8
            rightMargin: 8
            model: strip.horizontal ? backend.pagesModel : []
            currentIndex: backend.selectedPageIndex

            property int dragSourceIndex: -1
            property int dropTargetIndex: -1
            property real dropIndicatorPos: 0
            property bool dragActive: false
            property real dragPointerX: 0
            property real dragPointerY: 0
            property string dragThumbUrl: ""
            property string dragBadgeText: ""

            function resetDrag() {
                dragSourceIndex = -1
                dropTargetIndex = -1
                dragActive = false
                dragThumbUrl = ""
                dragBadgeText = ""
            }

            function updateDragAt(px, py) {
                dragPointerX = px
                dragPointerY = py
                var res = strip.computeDropSlot(hListView, px, true)
                dropTargetIndex = res.slot
                dropIndicatorPos = res.indicatorPos
            }

            Timer {
                interval: 16
                repeat: true
                running: hListView.dragActive && strip.horizontal
                onTriggered: {
                    var minX = hListView.originX
                    var maxX = Math.max(minX, hListView.originX + hListView.contentWidth - hListView.width)
                    if (hListView.dragPointerX < 28 && hListView.contentX > minX) {
                        hListView.contentX = Math.max(minX, hListView.contentX - 6)
                        hListView.updateDragAt(hListView.dragPointerX, hListView.dragPointerY)
                    } else if (hListView.dragPointerX > hListView.width - 28 && hListView.contentX < maxX) {
                        hListView.contentX = Math.min(maxX, hListView.contentX + 6)
                        hListView.updateDragAt(hListView.dragPointerX, hListView.dragPointerY)
                    }
                }
            }

            Connections {
                target: backend
                function onBusyChanged() {
                    if (backend.busy && hListView.dragActive)
                        hListView.resetDrag()
                }
            }

            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

            Rectangle {
                z: 25
                y: 8
                height: Math.max(0, parent.height - 16)
                width: 3
                radius: 1.5
                x: Math.max(2, Math.min(parent.width - 5, hListView.dropIndicatorPos))
                color: theme.accent
                visible: hListView.dragActive && hListView.dropTargetIndex >= 0 &&
                         hListView.dropTargetIndex !== hListView.dragSourceIndex &&
                         hListView.dropTargetIndex !== hListView.dragSourceIndex + 1
            }

            Rectangle {
                z: 30
                visible: hListView.dragActive && hListView.dragThumbUrl.length > 0
                width: 88
                height: 102
                x: Math.max(4, Math.min(hListView.width - width - 4, hListView.dragPointerX - width * 0.5))
                y: Math.max(4, Math.min(hListView.height - height - 4, hListView.dragPointerY - height * 0.5))
                radius: Math.min(6, theme.radius)
                color: "#ee1d1e28"
                border.width: 2
                border.color: theme.accent

                Image {
                    anchors.fill: parent
                    anchors.margins: 5
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    source: hListView.dragThumbUrl
                }

                Rectangle {
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 5
                    width: hGhostBadge.implicitWidth + 8
                    height: 16
                    radius: Math.min(4, theme.radius)
                    color: theme.accent

                    Label {
                        id: hGhostBadge
                        anchors.centerIn: parent
                        text: hListView.dragBadgeText
                        font.pixelSize: 9
                        font.weight: Font.Bold
                        color: theme.accentForeground
                    }
                }
            }

            delegate: Item {
                id: hDelegateRoot
                width: 112
                height: ListView.view.height
                readonly property int pageIdx: index
                readonly property bool isSelected: index === backend.selectedPageIndex
                ListView.delayRemove: hListView.dragActive && hListView.dragSourceIndex === index

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    width: 2
                    visible: backend.documentCount > 1 && modelData.startsNewDoc
                    color: theme.accent
                }

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: (backend.documentCount > 1 && modelData.startsNewDoc) ? 5 : 2
                    width: hDelegateRoot.width - ((backend.documentCount > 1 && modelData.startsNewDoc) ? 7 : 4)
                    height: hDelegateRoot.height - 14
                    radius: Math.min(6, theme.radius)
                    color: isSelected ? "#1d1e28" : "#17171d"
                    border.width: isSelected ? 2 : 1
                    border.color: isSelected ? theme.accent : "#272732"
                    opacity: (hListView.dragActive && hListView.dragSourceIndex === index) ? 0.42 : 1.0

                    MouseArea {
                        id: hDragArea
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        preventStealing: !backend.busy && backend.pageCount > 1
                        property real pressStartX: 0
                        property real pressStartY: 0
                        property bool dragTriggered: false

                        onPressed: function(mouse) {
                            if (mouse.button === Qt.RightButton) {
                                pageContextMenu.openForPage(index, hDragArea, mouse.x, mouse.y)
                                mouse.accepted = true
                                return
                            }
                            pressStartX = mouse.x
                            pressStartY = mouse.y
                            dragTriggered = false
                        }

                        onPositionChanged: function(mouse) {
                            if (!(pressedButtons & Qt.LeftButton) || backend.busy || backend.pageCount <= 1) {
                                dragTriggered = false
                                return
                            }
                            if (dragTriggered && !hListView.dragActive) {
                                dragTriggered = false
                                return
                            }
                            var dx = mouse.x - pressStartX
                            var dy = mouse.y - pressStartY
                            if (!dragTriggered && (dx * dx + dy * dy) > 64) {
                                dragTriggered = true
                                hListView.dragSourceIndex = index
                                hListView.dragThumbUrl = modelData.thumbUrl
                                hListView.dragBadgeText = backend.documentCount > 1
                                                              ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                                              : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                hListView.dragActive = true
                            }
                            if (dragTriggered && hListView.dragActive) {
                                var pt = hDragArea.mapToItem(hListView, mouse.x, mouse.y)
                                hListView.updateDragAt(pt.x, pt.y)
                            }
                        }

                        onReleased: function(mouse) {
                            if (mouse.button !== Qt.LeftButton)
                                return
                            if (dragTriggered) {
                                var active = hListView.dragActive
                                var from = hListView.dragSourceIndex
                                var slot = hListView.dropTargetIndex
                                hListView.resetDrag()
                                dragTriggered = false
                                if (active && from >= 0 && slot >= 0) {
                                    var to = (slot > from) ? (slot - 1) : slot
                                    if (to !== from && to >= 0 && to < backend.pageCount)
                                        backend.movePage(from, to)
                                }
                            } else {
                                backend.selectPage(index)
                            }
                        }

                        onCanceled: {
                            if (dragTriggered) {
                                hListView.resetDrag()
                                dragTriggered = false
                            }
                        }

                        Component.onDestruction: {
                            if (dragTriggered) {
                                hListView.resetDrag()
                                dragTriggered = false
                            }
                        }
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 5
                        spacing: 4

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: Math.min(4, theme.radius)
                            color: "#0c0c10"
                            clip: true

                            Image {
                                anchors.fill: parent
                                anchors.margins: 3
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                cache: false
                                source: modelData.thumbUrl
                            }

                            Rectangle {
                                anchors.top: parent.top
                                anchors.left: parent.left
                                anchors.margins: 4
                                width: hNumLabel.implicitWidth + 8
                                height: 18
                                radius: Math.min(4, theme.radius)
                                color: isSelected ? theme.accent : "#cc141418"

                                Label {
                                    id: hNumLabel
                                    anchors.centerIn: parent
                                    text: backend.documentCount > 1
                                          ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                          : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    color: isSelected ? theme.accentForeground : "#e8e8ee"
                                }
                            }

                            Rectangle {
                                anchors.bottom: parent.bottom
                                anchors.right: parent.right
                                anchors.margins: 4
                                visible: modelData.isLosslessPdf === true
                                width: hPdfLabel.implicitWidth + 6
                                height: 14
                                radius: Math.min(3, theme.radius)
                                color: "#cc182436"
                                border.width: 1
                                border.color: "#4a6fa5"

                                Label {
                                    id: hPdfLabel
                                    anchors.centerIn: parent
                                    text: "PDF"
                                    font.pixelSize: 8
                                    font.weight: Font.Bold
                                    color: "#b7d5ff"
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            AppButton {
                                text: "←"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: !backend.busy && index > 0
                                onClicked: backend.movePage(index, index - 1)
                            }
                            AppButton {
                                text: "→"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: !backend.busy && index + 1 < backend.pageCount
                                onClicked: backend.movePage(index, index + 1)
                            }
                            AppButton {
                                text: "↻"
                                variant: "ghost"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: !backend.busy
                                onClicked: backend.rotatePage(index, 90)
                            }
                            Item { Layout.fillWidth: true }
                            AppButton {
                                text: "✕"
                                variant: "ghost-danger"
                                compact: true
                                iconOnly: true
                                implicitHeight: 22
                                enabled: !backend.busy
                                onClicked: backend.deletePage(index)
                            }
                        }
                    }
                }
            }
        }
    }
}
