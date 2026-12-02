import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: field
    spacing: 4

    property string label: ""
    property string placeholderText: ""
    property alias text: input.text
    property alias inputEnabled: input.enabled
    property alias readOnly: input.readOnly
    property alias echoMode: input.echoMode
    property bool compact: false
    property string trailingText: ""
    property bool trailingEnabled: true

    signal textEdited(string newText)
    signal accepted()
    signal trailingClicked()

    function focusInput() { input.forceActiveFocus() }

    Label {
        visible: field.label.length > 0
        text: field.label
        font.pixelSize: 11
        font.weight: Font.Medium
        color: "#8c8e9b"
        elide: Text.ElideRight
        Layout.fillWidth: true
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6

        Rectangle {
            Layout.fillWidth: true
            height: field.compact ? 28 : 34
            radius: Math.min(5, theme.radius)
            color: input.enabled ? "#101116" : "#14151b"
            border.width: 1
            border.color: input.activeFocus ? theme.accent : (hoverArea.containsMouse ? "#383b4a" : "#272934")

            MouseArea {
                id: hoverArea
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.NoButton
            }

            TextInput {
                id: input
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                verticalAlignment: TextInput.AlignVCenter
                font.pixelSize: field.compact ? 12 : 13
                color: enabled ? "#f0f1f6" : "#6c6e7b"
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                clip: true
                selectByMouse: true
                onTextEdited: field.textEdited(text)
                onAccepted: field.accepted()

                Label {
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    text: field.placeholderText
                    font.pixelSize: field.compact ? 12 : 13
                    color: "#5d5f6c"
                    elide: Text.ElideRight
                    visible: input.text.length === 0
                }
            }
        }

        AppButton {
            visible: field.trailingText.length > 0
            text: field.trailingText
            variant: "secondary"
            compact: field.compact
            enabled: field.trailingEnabled
            onClicked: field.trailingClicked()
        }
    }
}
