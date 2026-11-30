import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: stage
    color: "#0b0b0e"

    property bool compact: false
    property bool dropHighlighted: false
    property bool enhanceBarOpen: false

    function toggleEnhanceBar() {
        if (backend.pageCount > 0)
            enhanceBarOpen = !enhanceBarOpen
    }

    // Center preview when pages exist
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: backend.pageCount > 0

        // Preview toolbar
        Rectangle {
            Layout.fillWidth: true
            height: 40
            color: "#121216"

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                Label {
                    text: {
                        var _l = translator.language
                        return qsTr("Page %1 of %2")
                            .arg((backend.selectedPageIndex + 1).toLocaleString(Qt.locale(), 'f', 0))
                            .arg(backend.pageCount.toLocaleString(Qt.locale(), 'f', 0))
                    }
                    color: "#c8c9d4"
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                AppButton {
                    text: {
                        var _l = translator.language
                        return backend.selectedStartsNewDoc
                               ? (stage.compact ? "✂" : qsTr("Merge"))
                               : (stage.compact ? "✂" : qsTr("Split"))
                    }
                    variant: backend.selectedStartsNewDoc ? "primary" : "secondary"
                    compact: true
                    iconOnly: stage.compact
                    visible: backend.canSplitAtSelected
                    tooltipText: backend.selectedStartsNewDoc
                                 ? qsTr("Merge with previous document (S)")
                                 : qsTr("Start new document at this page (S)")
                    enabled: !backend.busy
                    onClicked: backend.toggleSplitAtPage(backend.selectedPageIndex)
                }

                AppButton {
                    text: {
                        var _l = translator.language
                        return stage.compact ? "✦" : qsTr("Enhance")
                    }
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    active: stage.enhanceBarOpen || backend.selectedPageHasEnhancement
                    tooltipText: qsTr("Straighten, whiten, and clean scans (E)")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: stage.toggleEnhanceBar()
                }

                AppButton {
                    text: stage.compact ? "↺" : qsTr("Rotate Left")
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Rotate Left")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, -90)
                }

                AppButton {
                    text: stage.compact ? "↻" : qsTr("Rotate Right")
                    variant: "secondary"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Rotate Right")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, 90)
                }

                AppButton {
                    text: stage.compact ? "✕" : qsTr("Delete")
                    variant: "danger"
                    compact: true
                    iconOnly: stage.compact
                    tooltipText: qsTr("Delete")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.deletePage(backend.selectedPageIndex)
                }
            }
        }

        // Collapsible scan enhancement strip (deskew, tone enhance, blank removal)
        Rectangle {
            Layout.fillWidth: true
            visible: stage.enhanceBarOpen && backend.pageCount > 0
            implicitHeight: enhanceFlow.implicitHeight + 12
            color: "#111115"

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#20212a"
            }

            Flow {
                id: enhanceFlow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                // Fine tilt & auto-deskew pill
                Rectangle {
                    height: 28
                    width: tiltRow.implicitWidth + 8
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: Math.abs(backend.selectedPageFineAngle) >= 0.05 ? theme.accent : "#272934"

                    Row {
                        id: tiltRow
                        anchors.centerIn: parent
                        spacing: 3

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Deskew")
                            variant: "secondary"
                            compact: true
                            implicitHeight: 22
                            tooltipText: qsTr("Auto-deskew selected page (D)")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.autoDeskewPage(backend.selectedPageIndex)
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "−"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt -0.5°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, -0.5)
                        }

                        Slider {
                            id: tiltSlider
                            anchors.verticalCenter: parent.verticalCenter
                            from: -8.0
                            to: 8.0
                            stepSize: 0.2
                            implicitWidth: 88
                            implicitHeight: 22
                            enabled: !backend.busy && backend.selectedPageIndex >= 0

                            function syncFromBackend() {
                                if (!pressed)
                                    value = backend.selectedPageFineAngle
                            }

                            Component.onCompleted: syncFromBackend()
                            onPressedChanged: {
                                if (!pressed)
                                    backend.setPageFineAngle(backend.selectedPageIndex, Math.round(value * 10) / 10)
                            }

                            Connections {
                                target: backend
                                function onSelectedPageChanged() { tiltSlider.syncFromBackend() }
                            }
                            Connections {
                                target: stage
                                function onEnhanceBarOpenChanged() {
                                    if (stage.enhanceBarOpen)
                                        tiltSlider.syncFromBackend()
                                }
                            }

                            background: Item {
                                x: tiltSlider.leftPadding
                                y: tiltSlider.topPadding + tiltSlider.availableHeight / 2 - 4
                                width: tiltSlider.availableWidth
                                height: 8

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width
                                    height: 3
                                    radius: 1
                                    color: "#2a2c38"
                                }

                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 1
                                    height: 8
                                    color: "#4d5064"
                                }

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Math.min(0.5, tiltSlider.visualPosition) * parent.width
                                    width: Math.abs(tiltSlider.visualPosition - 0.5) * parent.width
                                    height: 3
                                    radius: 1
                                    color: theme.accent
                                }
                            }

                            handle: Rectangle {
                                x: tiltSlider.leftPadding + tiltSlider.visualPosition * (tiltSlider.availableWidth - width)
                                y: tiltSlider.topPadding + (tiltSlider.availableHeight - height) / 2
                                implicitWidth: 11
                                implicitHeight: 11
                                radius: Math.min(6, theme.radius)
                                color: tiltSlider.pressed ? theme.accent : "#e6e7ef"
                                border.width: 1
                                border.color: theme.accent
                            }
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "+"
                            variant: "ghost"
                            compact: true
                            iconOnly: true
                            implicitHeight: 22
                            tooltipText: qsTr("Tilt +0.5°")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.nudgePageFineAngle(backend.selectedPageIndex, 0.5)
                        }

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 44
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 11
                            font.family: "monospace"
                            text: {
                                var a = tiltSlider.pressed ? tiltSlider.value : backend.selectedPageFineAngle
                                return (a > 0.05 ? "+" : "") + a.toFixed(1) + "°"
                            }
                            color: Math.abs(tiltSlider.pressed ? tiltSlider.value : backend.selectedPageFineAngle) >= 0.05
                                   ? theme.accent
                                   : "#8c8e9b"
                        }

                        AppButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Math.abs(backend.selectedPageFineAngle) >= 0.05
                            text: "0°"
                            variant: "ghost"
                            compact: true
                            implicitHeight: 22
                            leftPadding: 4
                            rightPadding: 4
                            tooltipText: qsTr("Reset tilt")
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageFineAngle(backend.selectedPageIndex, 0.0)
                        }
                    }
                }

                // Tone / Appearance segmented pill
                Rectangle {
                    height: 28
                    width: toneRow.implicitWidth + 6
                    radius: Math.min(5, theme.radius)
                    color: "#181920"
                    border.color: "#272934"

                    Row {
                        id: toneRow
                        anchors.centerIn: parent
                        spacing: 2

                        AppButton {
                            text: qsTr("Original")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "none"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "none")
                        }
                        AppButton {
                            text: qsTr("Whiten")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "document"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "document")
                        }
                        AppButton {
                            text: qsTr("Crisp B&W")
                            variant: "segment"
                            compact: true
                            implicitHeight: 22
                            active: backend.selectedPageEnhanceMode === "bw"
                            enabled: !backend.busy && backend.selectedPageIndex >= 0
                            onClicked: backend.setPageEnhanceMode(backend.selectedPageIndex, "bw")
                        }
                    }
                }

                // Batch actions
                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Apply All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Apply tone mode to all pages")
                    enabled: !backend.busy
                    onClicked: backend.applyEnhanceModeToAll(backend.selectedPageEnhanceMode)
                }

                AppButton {
                    visible: backend.pageCount > 1
                    text: qsTr("Deskew All")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Auto-deskew all pages")
                    enabled: !backend.busy
                    onClicked: backend.autoDeskewAllPages()
                }

                AppButton {
                    visible: backend.pageCount > 0
                    text: qsTr("Remove Blanks")
                    variant: "secondary"
                    compact: true
                    tooltipText: qsTr("Detect and remove blank pages")
                    enabled: !backend.busy
                    onClicked: backend.removeBlankPages()
                }
            }
        }

        // Guided Step 2 Manual Duplex banner
        Rectangle {
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.bottomMargin: 0
            visible: backend.awaitingBackSides
            implicitHeight: duplexCol.implicitHeight + 18
            radius: Math.min(6, theme.radius)
            color: "#181a24"
            border.width: 1
            border.color: theme.accent

            ColumnLayout {
                id: duplexCol
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Step 2 of 2: Flip stack and reload into ADF")
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#f2f3f8"
                    wrapMode: Text.WordWrap
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6

                    AppButton {
                        text: backend.reverseBackOrder
                              ? qsTr("Back order: Reversed")
                              : qsTr("Back order: Forward")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.reverseBackOrder = !backend.reverseBackOrder
                    }

                    AppButton {
                        text: qsTr("Scan Back Sides")
                        variant: "primary"
                        compact: true
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scanBackSidesAndInterleave()
                    }

                    AppButton {
                        text: qsTr("Keep 1-Sided")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.skipBackSides()
                    }
                }
            }
        }

        // Document page canvas
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            Image {
                id: pageImage
                anchors.fill: parent
                anchors.margins: stage.compact ? 14 : 22
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                smooth: true
                transformOrigin: Item.Center
                rotation: tiltSlider.pressed ? (tiltSlider.value - backend.selectedPageFineAngle) : 0
                source: backend.selectedPreviewUrl
            }

            BusyIndicator {
                anchors.centerIn: parent
                running: pageImage.status === Image.Loading
                visible: running
            }
        }
    }

    // Empty state
    Item {
        anchors.fill: parent
        visible: backend.pageCount === 0

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 420)
            height: emptyCol.implicitHeight + 52
            radius: Math.min(8, theme.radius)
            color: stage.dropHighlighted ? "#1a1b24" : "#131419"
            border.width: stage.dropHighlighted ? 2 : 1
            border.color: stage.dropHighlighted ? theme.accent : "#252632"

            ColumnLayout {
                id: emptyCol
                anchors.centerIn: parent
                width: parent.width - 44
                spacing: 14

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    width: 48
                    height: 48
                    radius: Math.min(6, theme.radius)
                    color: "#1b1c24"
                    border.color: "#2b2d3b"

                    Label {
                        anchors.centerIn: parent
                        text: "▤"
                        font.pixelSize: 22
                        color: theme.accent
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Ready to scan or archive")
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: "#f2f2f6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Load pages in your scanner and press Space, or drop a PDF or image onto this window.")
                    font.pixelSize: 13
                    color: "#989aa6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 10

                    AppButton {
                        text: qsTr("Scan")
                        variant: "primary"
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scan()
                    }

                    AppButton {
                        text: qsTr("Import")
                        variant: "secondary"
                        enabled: !backend.busy
                        onClicked: backend.openImportDialog()
                    }
                }
            }
        }
    }

    // Drop target overlay when pages already exist
    Rectangle {
        anchors.fill: parent
        anchors.margins: 12
        visible: backend.pageCount > 0 && stage.dropHighlighted
        radius: Math.min(8, theme.radius)
        color: "#aa13141a"
        border.width: 2
        border.color: theme.accent

        Label {
            anchors.centerIn: parent
            text: qsTr("Drop PDF or images to append")
            font.pixelSize: 17
            font.weight: Font.DemiBold
            color: theme.accent
        }
    }
}
