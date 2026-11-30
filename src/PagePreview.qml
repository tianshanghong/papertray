import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: stage
    color: "#0b0b0e"

    property bool compact: false
    property bool dropHighlighted: false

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

                FolioButton {
                    text: {
                        var _l = translator.language
                        return backend.selectedStartsNewDoc
                               ? (stage.compact ? "✂" : qsTr("Merge"))
                               : (stage.compact ? "✂" : qsTr("Split"))
                    }
                    variant: backend.selectedStartsNewDoc ? "primary" : "ghost"
                    compact: true
                    visible: backend.canSplitAtSelected
                    tooltipText: backend.selectedStartsNewDoc
                                 ? qsTr("Merge with previous document (S)")
                                 : qsTr("Start new document at this page (S)")
                    enabled: !backend.busy
                    onClicked: backend.toggleSplitAtPage(backend.selectedPageIndex)
                }

                FolioButton {
                    text: stage.compact ? "↺" : qsTr("Rotate Left")
                    variant: "ghost"
                    compact: true
                    tooltipText: qsTr("Rotate Left")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, -90)
                }

                FolioButton {
                    text: stage.compact ? "↻" : qsTr("Rotate Right")
                    variant: "ghost"
                    compact: true
                    tooltipText: qsTr("Rotate Right")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, 90)
                }

                FolioButton {
                    text: stage.compact ? "✕" : qsTr("Delete")
                    variant: "danger"
                    compact: true
                    tooltipText: qsTr("Delete")
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.deletePage(backend.selectedPageIndex)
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

                    FolioButton {
                        text: backend.reverseBackOrder
                              ? qsTr("Back order: Reversed")
                              : qsTr("Back order: Forward")
                        variant: "secondary"
                        compact: true
                        enabled: !backend.busy
                        onClicked: backend.reverseBackOrder = !backend.reverseBackOrder
                    }

                    FolioButton {
                        text: qsTr("Scan Back Sides")
                        variant: "primary"
                        compact: true
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scanBackSidesAndInterleave()
                    }

                    FolioButton {
                        text: qsTr("Keep 1-Sided")
                        variant: "ghost"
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

                    FolioButton {
                        text: qsTr("Scan")
                        variant: "primary"
                        enabled: !backend.busy && backend.scanners.length > 0
                        onClicked: backend.scan()
                    }

                    FolioButton {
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
