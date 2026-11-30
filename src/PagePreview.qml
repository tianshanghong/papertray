import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: stage
    color: "#0e0e10"

    property bool dropHighlighted: false

    // Center preview when pages exist
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: backend.pageCount > 0

        // Preview toolbar
        Rectangle {
            Layout.fillWidth: true
            height: 44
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
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 8

                Label {
                    text: {
                        var _l = translator.language
                        return qsTr("Page %1 of %2")
                            .arg((backend.selectedPageIndex + 1).toLocaleString(Qt.locale(), 'f', 0))
                            .arg(backend.pageCount.toLocaleString(Qt.locale(), 'f', 0))
                    }
                    color: "#c8c9d4"
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }

                Item { Layout.fillWidth: true }

                Button {
                    text: qsTr("Rotate Left")
                    flat: true
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, -90)
                }

                Button {
                    text: qsTr("Rotate Right")
                    flat: true
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    onClicked: backend.rotatePage(backend.selectedPageIndex, 90)
                }

                Button {
                    text: qsTr("Delete")
                    flat: true
                    enabled: !backend.busy && backend.selectedPageIndex >= 0
                    Material.foreground: "#f7768e"
                    onClicked: backend.deletePage(backend.selectedPageIndex)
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
                anchors.margins: 24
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
            width: Math.min(parent.width - 64, 470)
            height: emptyCol.implicitHeight + 64
            radius: theme.radius
            color: stage.dropHighlighted ? "#1b1c24" : "#141418"
            border.width: stage.dropHighlighted ? 2 : 1
            border.color: stage.dropHighlighted ? theme.accent : "#272732"

            ColumnLayout {
                id: emptyCol
                anchors.centerIn: parent
                width: parent.width - 56
                spacing: 16

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    width: 56
                    height: 56
                    radius: theme.radius
                    color: "#1e1e26"
                    border.color: "#2e2e3a"

                    Label {
                        anchors.centerIn: parent
                        text: "▤"
                        font.pixelSize: 24
                        color: theme.accent
                    }
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Ready to scan or archive")
                    font.pixelSize: 20
                    font.weight: Font.Medium
                    color: "#f2f2f6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Load pages in your scanner and press Space, or drop a PDF or image onto this window.")
                    font.pixelSize: 13
                    color: "#9b9ca6"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 10

                    Button {
                        id: emptyScanBtn
                        text: qsTr("Scan")
                        enabled: !backend.busy && backend.scanners.length > 0
                        leftPadding: 16
                        rightPadding: 16
                        contentItem: Label {
                            text: emptyScanBtn.text
                            color: emptyScanBtn.enabled ? theme.accentForeground : "#787985"
                            font.weight: Font.DemiBold
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            implicitHeight: 36
                            radius: Math.min(6, theme.radius)
                            color: emptyScanBtn.enabled ? theme.accent : "#24242d"
                            opacity: emptyScanBtn.down ? 0.85 : (emptyScanBtn.hovered ? 0.92 : 1.0)
                        }
                        onClicked: backend.scan()
                    }

                    Button {
                        text: qsTr("Import")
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
        radius: theme.radius
        color: "#aa13141a"
        border.width: 2
        border.color: theme.accent

        Label {
            anchors.centerIn: parent
            text: qsTr("Drop PDF or images to append")
            font.pixelSize: 18
            font.weight: Font.Medium
            color: theme.accent
        }
    }
}
