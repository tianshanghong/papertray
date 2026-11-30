import QtQuick
import QtQuick.Controls

Switch {
    id: control

    hoverEnabled: true
    implicitWidth: Math.max(indicator.width, text.length > 0 ? indicator.width + contentItem.implicitWidth + 10 : indicator.width)
    implicitHeight: Math.max(24, contentItem.implicitHeight)

    indicator: Rectangle {
        implicitWidth: 38
        implicitHeight: 20
        x: control.leftPadding
        y: parent.height / 2 - height / 2
        radius: theme.radius === 0 ? 2 : 10
        color: control.checked ? theme.accent : "#252732"
        border.width: 1
        border.color: control.checked ? theme.accent : "#383b4a"
        opacity: control.enabled ? 1.0 : 0.45

        Rectangle {
            x: control.checked ? parent.width - width - 3 : 3
            y: (parent.height - height) / 2
            width: 14
            height: 14
            radius: theme.radius === 0 ? 1 : 7
            color: control.checked ? theme.accentForeground : "#c8cad4"

            Behavior on x {
                NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
            }
        }
    }

    contentItem: Label {
        visible: control.text.length > 0
        text: control.text
        font.pixelSize: 13
        color: control.enabled ? "#e4e5ed" : "#6c6e7b"
        verticalAlignment: Text.AlignVCenter
        leftPadding: control.indicator.width + 10
    }
}
