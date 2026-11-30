import QtQuick
import QtQuick.Controls

Button {
    id: control

    property string variant: "secondary" // "primary", "secondary", "ghost", "ghost-danger", "danger", "segment"
    property bool active: false
    property bool compact: false
    property bool iconOnly: false
    property string tooltipText: ""
    property string shortcutHint: ""

    hoverEnabled: true
    implicitHeight: compact ? 28 : 34
    leftPadding: iconOnly ? 0 : (compact ? 8 : 12)
    rightPadding: iconOnly ? 0 : (compact ? 8 : 12)
    topPadding: 0
    bottomPadding: 0
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    font.pixelSize: compact ? 12 : 13
    font.weight: variant === "primary" || variant === "danger" || active ? Font.DemiBold : Font.Medium

    ToolTip.visible: hovered && tooltipText.length > 0
    ToolTip.delay: 450
    ToolTip.text: tooltipText

    contentItem: Item {
        implicitWidth: btnRow.implicitWidth
        implicitHeight: btnRow.implicitHeight

        Row {
            id: btnRow
            anchors.centerIn: parent
            spacing: 6

            Label {
                text: control.text
                font: control.font
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                anchors.verticalCenter: parent.verticalCenter
                color: {
                    if (!control.enabled)
                        return "#636572"
                    if (control.variant === "primary")
                        return theme.accentForeground
                    if (control.variant === "danger")
                        return control.hovered ? "white" : "#f7768e"
                    if (control.variant === "ghost-danger")
                        return control.hovered ? "#ff8fa3" : "#c4697b"
                    if (control.variant === "segment")
                        return control.active ? theme.accent : (control.hovered ? "#e6e7ef" : "#9799a6")
                    if (control.variant === "ghost")
                        return control.active ? theme.accent : (control.hovered ? "#f0f1f6" : "#b2b4c0")
                    if (control.active)
                        return theme.accent
                    return control.hovered ? "#f4f5f9" : "#dcdee6"
                }
            }

            Label {
                visible: control.shortcutHint.length > 0
                text: control.shortcutHint
                font.pixelSize: 10
                font.family: "monospace"
                anchors.verticalCenter: parent.verticalCenter
                color: !control.enabled
                       ? "#4e505e"
                       : (control.variant === "primary"
                          ? (theme.accentForeground === "black" ? "#80000000" : "#b3ffffff")
                          : "#727482")
            }
        }
    }

    background: Rectangle {
        implicitWidth: control.iconOnly ? control.implicitHeight : (control.compact ? 28 : 36)
        implicitHeight: control.implicitHeight
        radius: control.variant === "segment" ? Math.min(3, theme.radius) : Math.min(5, theme.radius)
        color: {
            if (!control.enabled) {
                if (control.variant === "ghost" || control.variant === "ghost-danger" || control.variant === "segment")
                    return "transparent"
                return "#1b1c23"
            }
            if (control.variant === "primary") {
                if (control.down) return Qt.darker(theme.accent, 1.15)
                if (control.hovered) return Qt.lighter(theme.accent, 1.07)
                return theme.accent
            }
            if (control.variant === "danger") {
                if (control.down) return "#992e3b"
                if (control.hovered) return "#b83b4a"
                return "#28181d"
            }
            if (control.variant === "ghost-danger") {
                if (control.down) return "#3d1e27"
                if (control.hovered) return "#2c171e"
                return "transparent"
            }
            if (control.variant === "segment") {
                if (control.active) return "#222430"
                if (control.hovered) return "#1a1b24"
                return "transparent"
            }
            if (control.variant === "ghost") {
                if (control.down) return "#252734"
                if (control.hovered) return "#1e202b"
                return "transparent"
            }
            // secondary
            if (control.down) return "#272936"
            if (control.active) return "#222430"
            if (control.hovered) return "#222430"
            return "#1b1d26"
        }
        border.width: (!control.enabled && control.variant === "primary") || control.variant === "secondary" || control.variant === "danger" ? 1 : 0
        border.color: {
            if (!control.enabled) return "#242530"
            if (control.variant === "danger") return "#6e2c39"
            if (control.active) return theme.accent
            if (control.hovered) return "#3d4052"
            return "#2d2f3c"
        }
    }
}
