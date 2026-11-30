import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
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
        width: Math.min(parent.width - 48, 500)
        height: contentCol.implicitHeight + 44
        radius: theme.radius
        color: "#17171c"
        border.color: "#2f2f3c"

        MouseArea {
            anchors.fill: parent
        }

        ColumnLayout {
            id: contentCol
            anchors.fill: parent
            anchors.margins: 22
            spacing: 14

            RowLayout {
                Layout.fillWidth: true

                Label {
                    text: qsTr("Keyboard Shortcuts")
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: "#f2f2f6"
                    Layout.fillWidth: true
                }

                Button {
                    text: qsTr("Close")
                    flat: true
                    onClicked: overlay.closeRequested()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8

                Repeater {
                    model: {
                        var _l = translator.language
                        return [
                            { key: "Space", desc: qsTr("Scan pages") },
                            { key: "Shift + Space", desc: qsTr("Scan back sides and interleave") },
                            { key: "Ctrl + O", desc: qsTr("Import PDF or images") },
                            { key: "Ctrl + Return", desc: qsTr("Archive PDF") },
                            { key: "[ / ]", desc: qsTr("Rotate selected page left / right") },
                            { key: "Up / Down", desc: qsTr("Select previous / next page") },
                            { key: "I", desc: qsTr("Combine front & back sides") },
                            { key: "Del / Backspace", desc: qsTr("Delete selected page") },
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
                            radius: Math.min(4, theme.radius)
                            color: "#22222b"
                            border.color: "#323240"

                            Label {
                                anchors.centerIn: parent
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
