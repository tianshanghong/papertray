import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "bookletScanGuideDialog"
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 28 : 640, 640)
    height: Math.min(parent ? parent.height - 28 : 700,
                     guideHeader.implicitHeight + guideFooter.implicitHeight + guideCol.implicitHeight + 36)
    Material.theme: Material.Dark
    Material.background: "#15161d"
    Material.roundedScale: theme.radius
    padding: 0
    topPadding: 0
    bottomPadding: 0

    property bool outerFirst: true
    property string feedOrientation: "auto" // "auto", "upright", "sideways"

    signal startScanRequested(bool outerFirst, string feedOrientation)
    signal importRequested()

    background: Rectangle {
        color: "#15161d"
        border.width: 1
        border.color: "#2b2d3b"
        radius: Math.min(8, theme.radius)
    }

    header: Item {
        id: guideHeader
        implicitHeight: headerCol.implicitHeight + 22

        ColumnLayout {
            id: headerCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 3

            Label {
                Layout.fillWidth: true
                text: qsTr("Scan Saddle-Stitch Booklet")
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: "#f2f2f6"
                elide: Text.ElideRight
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Remove center staples and feed unfolded sheets together. Your active scan preset is never altered.")
                font.pixelSize: 11
                color: "#8e91a3"
                wrapMode: Text.WordWrap
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: "#242632"
        }
    }

    contentItem: Flickable {
        id: guideFlick
        clip: true
        contentWidth: width
        contentHeight: guideCol.implicitHeight + 28
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: guideCol
            x: 16
            y: 14
            width: Math.max(200, guideFlick.width - 32)
            spacing: 12

            // 3-step state-reactive vector diagram cards
            GridLayout {
                Layout.fillWidth: true
                columns: dialog.width < 500 ? 1 : 3
                columnSpacing: 10
                rowSpacing: 10

                // STEP 1 CARD: Remove Staples
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    implicitHeight: step1Col.implicitHeight + 18
                    radius: Math.min(6, theme.radius)
                    color: "#111218"
                    border.width: 1
                    border.color: "#242634"
                    clip: true

                    ColumnLayout {
                        id: step1Col
                        anchors.fill: parent
                        anchors.margins: 9
                        spacing: 7

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 84
                            radius: Math.min(4, theme.radius)
                            color: "#0b0c11"
                            border.width: 1
                            border.color: "#20222f"
                            clip: true

                            Item {
                                anchors.centerIn: parent
                                width: 120
                                height: 74

                                // Open booklet spread
                                Rectangle {
                                    id: diag1Sheet
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: 23
                                    width: 96
                                    height: 44
                                    radius: 2
                                    color: "#e6eaf2"
                                    border.width: 1
                                    border.color: "#98a0b6"

                                    // Dashed center fold
                                    Column {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        y: 4
                                        spacing: 3
                                        Repeater {
                                            model: 7
                                            Rectangle {
                                                width: 1.5
                                                height: 3
                                                color: theme.accent
                                                opacity: 0.85
                                            }
                                        }
                                    }

                                    // Subtle page text lines (left)
                                    Column {
                                        x: 9
                                        y: 10
                                        spacing: 4
                                        Repeater {
                                            model: 4
                                            Rectangle {
                                                width: index === 3 ? 20 : 28
                                                height: 2
                                                radius: 1
                                                color: "#9aa2b8"
                                            }
                                        }
                                    }

                                    // Subtle page text lines (right)
                                    Column {
                                        x: 56
                                        y: 10
                                        spacing: 4
                                        Repeater {
                                            model: 4
                                            Rectangle {
                                                width: index === 3 ? 22 : 28
                                                height: 2
                                                radius: 1
                                                color: "#9aa2b8"
                                            }
                                        }
                                    }
                                }

                                // Two extracted U-shaped staples lifted above fold
                                Item {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: 4
                                    width: 28
                                    height: 16

                                    Rectangle {
                                        x: 0
                                        y: 4
                                        width: 8
                                        height: 5
                                        radius: 1
                                        color: "transparent"
                                        border.width: 1.5
                                        border.color: "#b8c2da"
                                    }
                                    Rectangle {
                                        x: 20
                                        y: 4
                                        width: 8
                                        height: 5
                                        radius: 1
                                        color: "transparent"
                                        border.width: 1.5
                                        border.color: "#b8c2da"
                                    }
                                    Label {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        y: -1
                                        text: "↑"
                                        font.pixelSize: 12
                                        font.weight: Font.Bold
                                        color: theme.accent
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("1. Remove Staples")
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            color: "#eef0f6"
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Pull out center staples and flatten the folded spine.")
                            font.pixelSize: 10
                            color: "#8e92a6"
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                // STEP 2 CARD: Keep Stack Order (state-reactive Cover vs Center first)
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    implicitHeight: step2Col.implicitHeight + 18
                    radius: Math.min(6, theme.radius)
                    color: "#111218"
                    border.width: 1
                    border.color: "#242634"
                    clip: true

                    ColumnLayout {
                        id: step2Col
                        anchors.fill: parent
                        anchors.margins: 9
                        spacing: 7

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 84
                            radius: Math.min(4, theme.radius)
                            color: "#0b0c11"
                            border.width: 1
                            border.color: "#20222f"
                            clip: true

                            Item {
                                anchors.centerIn: parent
                                width: 124
                                height: 74

                                // Bottom sheet
                                Rectangle {
                                    x: 11
                                    y: 12
                                    width: 92
                                    height: 44
                                    radius: 2
                                    color: "#4d5366"
                                    border.width: 1
                                    border.color: "#676e85"
                                }

                                // Middle sheet
                                Rectangle {
                                    x: 15
                                    y: 17
                                    width: 92
                                    height: 44
                                    radius: 2
                                    color: "#8b93aa"
                                    border.width: 1
                                    border.color: "#aeb5ca"
                                }

                                // Top sheet with reactive state badges
                                Rectangle {
                                    x: 19
                                    y: 22
                                    width: 92
                                    height: 44
                                    radius: 2
                                    color: "#eef1f7"
                                    border.width: 1.5
                                    border.color: theme.accent

                                    Behavior on border.color {
                                        ColorAnimation { duration: 180 }
                                    }

                                    // Dashed center fold
                                    Column {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        y: 4
                                        spacing: 3
                                        Repeater {
                                            model: 7
                                            Rectangle {
                                                width: 1.5
                                                height: 3
                                                color: theme.accent
                                                opacity: 0.85
                                            }
                                        }
                                    }

                                    // Left half badge
                                    Rectangle {
                                        x: 4
                                        y: 14
                                        width: 38
                                        height: 16
                                        radius: 3
                                        color: dialog.outerFirst ? "#1c2233" : "#252033"

                                        Behavior on color { ColorAnimation { duration: 180 } }

                                        Label {
                                            anchors.fill: parent
                                            anchors.leftMargin: 2
                                            anchors.rightMargin: 2
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            elide: Text.ElideRight
                                            text: {
                                                var _l = translator.language
                                                return dialog.outerFirst ? qsTr("Back") : qsTr("Mid")
                                            }
                                            font.pixelSize: 9
                                            font.weight: Font.DemiBold
                                            color: "#dce3f8"
                                        }
                                    }

                                    // Right half badge
                                    Rectangle {
                                        x: 50
                                        y: 14
                                        width: 38
                                        height: 16
                                        radius: 3
                                        color: theme.accent

                                        Label {
                                            anchors.fill: parent
                                            anchors.leftMargin: 2
                                            anchors.rightMargin: 2
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            elide: Text.ElideRight
                                            text: {
                                                var _l = translator.language
                                                return dialog.outerFirst ? "P1" : qsTr("Mid")
                                            }
                                            font.pixelSize: 9
                                            font.weight: Font.Bold
                                            color: theme.accentForeground
                                        }
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("2. Stack Flat in Order")
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            color: "#eef0f6"
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Keep sheets in their original stack order without shuffling.")
                            font.pixelSize: 10
                            color: "#8e92a6"
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                // STEP 3 CARD: Load Into Scanner (state-reactive sheet orientation + subtle feed arrow micro-animation)
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    implicitHeight: step3Col.implicitHeight + 18
                    radius: Math.min(6, theme.radius)
                    color: "#111218"
                    border.width: 1
                    border.color: "#242634"
                    clip: true

                    ColumnLayout {
                        id: step3Col
                        anchors.fill: parent
                        anchors.margins: 9
                        spacing: 7

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 84
                            radius: Math.min(4, theme.radius)
                            color: "#0b0c11"
                            border.width: 1
                            border.color: "#20222f"
                            clip: true

                            Item {
                                anchors.fill: parent

                                // AUTO badge when auto-detect is selected
                                Rectangle {
                                    visible: dialog.feedOrientation === "auto"
                                    anchors.top: parent.top
                                    anchors.right: parent.right
                                    anchors.margins: 5
                                    implicitWidth: autoPillLbl.implicitWidth + 8
                                    implicitHeight: 15
                                    radius: 3
                                    color: "#1b2133"
                                    border.width: 1
                                    border.color: theme.accent

                                    Label {
                                        id: autoPillLbl
                                        anchors.centerIn: parent
                                        text: qsTr("AUTO")
                                        font.pixelSize: 8
                                        font.weight: Font.Bold
                                        color: theme.accent
                                    }
                                }

                                // Sheet graphic reacting smoothly between upright (0°) and sideways (90°)
                                Rectangle {
                                    id: feedSheetRect
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: dialog.feedOrientation === "sideways" ? 13 : 8
                                    width: dialog.feedOrientation === "sideways" ? 68 : 48
                                    height: dialog.feedOrientation === "sideways" ? 38 : 46
                                    radius: 2
                                    color: "#edf0f7"
                                    border.width: 1.5
                                    border.color: "#9aa2b8"

                                    Behavior on y { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                                    Behavior on width { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                                    Behavior on height { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

                                    // Vertical crease when upright / auto
                                    Column {
                                        visible: dialog.feedOrientation !== "sideways"
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        y: 4
                                        spacing: 3
                                        Repeater {
                                            model: 7
                                            Rectangle { width: 1.5; height: 3; color: theme.accent }
                                        }
                                    }

                                    // Horizontal crease when sideways short-edge
                                    Row {
                                        visible: dialog.feedOrientation === "sideways"
                                        anchors.verticalCenter: parent.verticalCenter
                                        x: 5
                                        spacing: 4
                                        Repeater {
                                            model: 8
                                            Rectangle { width: 3.5; height: 1.5; color: theme.accent }
                                        }
                                    }

                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.verticalCenterOffset: dialog.feedOrientation === "sideways" ? -9 : 0
                                        x: dialog.feedOrientation === "sideways" ? 3 : Math.round(parent.width * 0.5)
                                        width: dialog.feedOrientation === "sideways" ? (parent.width - 6) : Math.round(parent.width * 0.5 - 3)
                                        horizontalAlignment: Text.AlignHCenter
                                        elide: Text.ElideRight
                                        text: {
                                            var _l = translator.language
                                            return dialog.outerFirst ? "P1" : qsTr("Mid")
                                        }
                                        font.pixelSize: 8
                                        font.weight: Font.Bold
                                        color: "#22283a"
                                    }
                                }

                                // Subtle sliding feed arrow micro-animation (pauses cleanly when dialog closed)
                                Item {
                                    id: feedArrowItem
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: 54
                                    width: 24
                                    height: 16

                                    Label {
                                        id: feedArrowGlyph
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        y: 0
                                        text: "▼"
                                        font.pixelSize: 11
                                        color: theme.accent
                                        opacity: 0.9

                                        SequentialAnimation {
                                            running: dialog.opened && dialog.visible
                                            loops: Animation.Infinite
                                            ParallelAnimation {
                                                NumberAnimation {
                                                    target: feedArrowGlyph
                                                    property: "y"
                                                    from: 0
                                                    to: 6
                                                    duration: 550
                                                    easing.type: Easing.OutQuad
                                                }
                                                NumberAnimation {
                                                    target: feedArrowGlyph
                                                    property: "opacity"
                                                    from: 0.55
                                                    to: 1.0
                                                    duration: 550
                                                }
                                            }
                                            PauseAnimation { duration: 220 }
                                            NumberAnimation {
                                                target: feedArrowGlyph
                                                property: "opacity"
                                                to: 0.2
                                                duration: 240
                                            }
                                            PropertyAction {
                                                target: feedArrowGlyph
                                                property: "y"
                                                value: 0
                                            }
                                            PauseAnimation { duration: 160 }
                                        }
                                    }
                                }

                                // ADF Feeder slot bar at bottom
                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 6
                                    width: 96
                                    height: 8
                                    radius: 2
                                    color: "#242838"
                                    border.width: 1
                                    border.color: "#3d435c"

                                    Rectangle {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        anchors.top: parent.top
                                        anchors.topMargin: 1
                                        width: 68
                                        height: 2
                                        radius: 1
                                        color: theme.accent
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("3. Load Into Scanner")
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            color: "#eef0f6"
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            text: (backend.hasAdf && backend.hasHardwareDuplex)
                                  ? qsTr("Automatically scans 2-sided at 300 DPI and opens Booklet Studio.")
                                  : (backend.hasAdf
                                         ? qsTr("Scans fronts via feeder first, then guides you to flip for back sides.")
                                         : qsTr("Scan each spread's front and back on the flatbed, then unfold."))
                            font.pixelSize: 10
                            color: "#8e92a6"
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }

            // Interactive Stack & Feed Selector Card
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: optionsCol.implicitHeight + 22
                radius: Math.min(6, theme.radius)
                color: "#111218"
                border.width: 1
                border.color: "#242634"

                ColumnLayout {
                    id: optionsCol
                    anchors.fill: parent
                    anchors.margins: 11
                    spacing: 10

                    // Row 1: Which sheet is on top?
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 5

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("1. Which sheet is facing the scanner first?")
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: "#e6e8f2"
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 28
                            radius: Math.min(5, theme.radius)
                            color: "#181920"
                            border.width: 1
                            border.color: "#272934"

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 2
                                spacing: 2

                                AppButton {
                                    objectName: "guideOuterFirstBtn"
                                    Layout.fillWidth: true
                                    implicitHeight: 22
                                    text: qsTr("Cover First (Outer → Center)")
                                    variant: "segment"
                                    compact: true
                                    active: dialog.outerFirst
                                    onClicked: dialog.outerFirst = true
                                }

                                AppButton {
                                    objectName: "guideCenterFirstBtn"
                                    Layout.fillWidth: true
                                    implicitHeight: 22
                                    text: qsTr("Center First (Center → Outer)")
                                    variant: "segment"
                                    compact: true
                                    active: !dialog.outerFirst
                                    onClicked: dialog.outerFirst = false
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            text: dialog.outerFirst
                                  ? qsTr("Front/back cover sheet goes in first (standard stack orientation).")
                                  : qsTr("Opened to the center to pull staples? Load straight in without flipping back to the cover.")
                            font.pixelSize: 10
                            color: "#808498"
                            wrapMode: Text.WordWrap
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: "#20222f"
                    }

                    // Row 2: How are sheets fed?
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 5

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("2. How do the sheets enter the feeder?")
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: "#e6e8f2"
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 28
                            radius: Math.min(5, theme.radius)
                            color: "#181920"
                            border.width: 1
                            border.color: "#272934"

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 2
                                spacing: 2

                                AppButton {
                                    objectName: "guideFeedAutoBtn"
                                    Layout.fillWidth: true
                                    implicitHeight: 22
                                    text: qsTr("Auto-Detect")
                                    variant: "segment"
                                    compact: true
                                    active: dialog.feedOrientation === "auto"
                                    onClicked: dialog.feedOrientation = "auto"
                                }

                                AppButton {
                                    objectName: "guideFeedUprightBtn"
                                    Layout.fillWidth: true
                                    implicitHeight: 22
                                    text: qsTr("Upright (0°)")
                                    variant: "segment"
                                    compact: true
                                    active: dialog.feedOrientation === "upright"
                                    onClicked: dialog.feedOrientation = "upright"
                                }

                                AppButton {
                                    objectName: "guideFeedSidewaysBtn"
                                    Layout.fillWidth: true
                                    implicitHeight: 22
                                    text: qsTr("Sideways (90°)")
                                    variant: "segment"
                                    compact: true
                                    active: dialog.feedOrientation === "sideways"
                                    onClicked: dialog.feedOrientation = "sideways"
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            text: dialog.feedOrientation === "upright"
                                  ? qsTr("For narrow booklets loaded upright so the center fold runs top-to-bottom.")
                                  : (dialog.feedOrientation === "sideways"
                                         ? qsTr("For wider Letter/A4 spreads rotated 90° to fit through the feeder short-edge first.")
                                         : qsTr("Recommended: paper orientation and outer scanner borders are detected automatically after scan."))
                            font.pixelSize: 10
                            color: "#808498"
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }

            // Helpful notice if workspace currently has an odd number of pages
            Rectangle {
                visible: backend.pageCount > 0 && !backend.canUnfoldBooklet
                Layout.fillWidth: true
                implicitHeight: oddNoteLbl.implicitHeight + 14
                radius: Math.min(5, theme.radius)
                color: "#1e1a14"
                border.width: 1
                border.color: "#524026"

                Label {
                    id: oddNoteLbl
                    anchors.fill: parent
                    anchors.margins: 7
                    text: qsTr("Current document has %1 side(s). Booklet unfolding requires an even number of sides.")
                              .arg(backend.activeDocPageCount)
                    font.pixelSize: 11
                    color: "#e6c893"
                    wrapMode: Text.WordWrap
                }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Scan preset note: runs at 300 DPI with Auto-Deskew on, Auto-Crop off, Skip Blanks off, and Original tone.")
                font.pixelSize: 10
                color: "#73778a"
                wrapMode: Text.WordWrap
            }
        }
    }

    footer: Rectangle {
        id: guideFooter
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

            AppButton {
                objectName: "guideImportBtn"
                text: qsTr("Import Files...")
                variant: "ghost"
                enabled: !backend.busy
                onClicked: {
                    dialog.close()
                    dialog.importRequested()
                }
            }

            Item { Layout.fillWidth: true }

            AppButton {
                text: qsTr("Cancel")
                variant: "secondary"
                onClicked: dialog.reject()
            }

            AppButton {
                objectName: "startBookletScanBtn"
                text: qsTr("Start Booklet Scan")
                variant: "primary"
                enabled: !backend.busy && backend.scanners.length > 0
                onClicked: {
                    var outer = dialog.outerFirst
                    var feed = dialog.feedOrientation
                    dialog.close()
                    dialog.startScanRequested(outer, feed)
                }
            }
        }
    }
}
