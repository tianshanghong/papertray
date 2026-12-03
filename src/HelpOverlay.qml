import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: overlay
    anchors.fill: parent
    color: "#cc09090b"
    z: 100

    signal closeRequested()

    MouseArea {
        anchors.fill: parent
        onClicked: overlay.closeRequested()
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 500)
        height: Math.min(parent.height - 32, headerRow.implicitHeight + shortcutsCol.implicitHeight + 58)
        radius: Math.min(8, theme.radius)
        color: "#16171d"
        border.color: "#2d2f3c"

        MouseArea {
            anchors.fill: parent
        }

        ColumnLayout {
            id: contentCol
            anchors.fill: parent
            anchors.margins: 22
            spacing: 14

            RowLayout {
                id: headerRow
                Layout.fillWidth: true

                Label {
                    text: qsTr("Keyboard Shortcuts")
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                    color: "#f2f2f6"
                    Layout.fillWidth: true
                }

                AppButton {
                    text: qsTr("Close")
                    variant: "secondary"
                    compact: true
                    onClicked: overlay.closeRequested()
                }
            }

            Flickable {
                id: shortcutsFlick
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: shortcutsCol.implicitHeight
                flickableDirection: Flickable.VerticalFlick
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: shortcutsCol
                    width: shortcutsFlick.width
                    spacing: 8

                    Repeater {
                        model: {
                            var _l = translator.language
                            return [
                                { key: "Space", desc: qsTr("Scan pages") },
                                { key: "Shift + Space", desc: qsTr("Scan back sides and interleave") },
                                { key: "Ctrl + O", desc: qsTr("Import PDF or images") },
                                { key: "Ctrl + G", desc: qsTr("Auto-fill metadata with AI") },
                                { key: "Ctrl + Shift + G", desc: qsTr("Auto-split stack into documents with AI") },
                                { key: "Ctrl + Return", desc: qsTr("Archive PDF") },
                                { key: "Ctrl + Shift + C", desc: qsTr("Copy PDF file to clipboard") },
                                { key: "Ctrl + Shift + S", desc: qsTr("Save PDF copy as...") },
                                { key: "Ctrl + N", desc: qsTr("Start new document (clear workspace)") },
                                { key: "S", desc: qsTr("Split / merge document at page") },
                                { key: "D", desc: qsTr("Auto-deskew selected page") },
                                { key: "E", desc: qsTr("Toggle scan enhance toolbar") },
                                { key: "C", desc: qsTr("Toggle crop mode") },
                                { key: "R", desc: qsTr("Toggle redact mode") },
                                { key: "M", desc: qsTr("Combine 2 pages side-by-side (2-up)") },
                                { key: "Ctrl + / - / 0", desc: qsTr("Zoom in / out / fit preview") },
                                { key: "[ / ]", desc: qsTr("Rotate selected page left / right") },
                                { key: "Up / Down", desc: qsTr("Select previous / next page") },
                                { key: "I", desc: qsTr("Interleave front & back sides") },
                                { key: "Del / Backspace", desc: qsTr("Delete selected page") },
                                { key: qsTr("Drag thumbnail"), desc: qsTr("Reorder pages") },
                                { key: qsTr("Right-click page"), desc: qsTr("Insert, rescan, or reorder page") },
                                { key: "Ctrl + Z / Ctrl + Shift + Z", desc: qsTr("Undo / Redo") },
                                { key: "Ctrl + ,", desc: qsTr("Open settings") },
                                { key: "?", desc: qsTr("Toggle shortcuts") },
                                { key: "Q", desc: qsTr("Quit") }
                            ]
                        }

                        delegate: RowLayout {
                            Layout.fillWidth: true
                            spacing: 12

                            Rectangle {
                                Layout.preferredWidth: 165
                                height: 26
                                radius: Math.min(5, theme.radius)
                                color: "#21222c"
                                border.color: "#323444"

                                Label {
                                    anchors.fill: parent
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 6
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                    text: modelData.key
                                    font.pixelSize: 12
                                    font.family: "monospace"
                                    color: theme.accent
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: modelData.desc
                                font.pixelSize: 13
                                color: "#d8d8e0"
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
    }
}
