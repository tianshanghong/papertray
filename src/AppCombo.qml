import QtQuick
import QtQuick.Controls

ComboBox {
    id: control

    property bool compact: false
    property real popupMinWidth: 160

    hoverEnabled: true
    implicitHeight: compact ? 28 : 34
    font.pixelSize: compact ? 12 : 13

    contentItem: Label {
        leftPadding: 10
        rightPadding: 24
        text: control.displayText
        font: control.font
        color: control.enabled ? "#ececf2" : "#6d6f7b"
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Label {
        x: control.width - width - 9
        y: (control.height - height) / 2
        text: "▾"
        font.pixelSize: 11
        color: control.enabled ? "#9a9ca8" : "#555763"
    }

    background: Rectangle {
        implicitWidth: 120
        implicitHeight: control.implicitHeight
        radius: Math.min(5, theme.radius)
        color: control.enabled ? (control.hovered ? "#20222d" : "#191a22") : "#14151b"
        border.width: 1
        border.color: control.activeFocus || control.pressed
                      ? theme.accent
                      : (control.hovered ? "#3a3d4e" : "#2b2d39")
    }

    delegate: ItemDelegate {
        width: ListView.view ? ListView.view.width : control.width
        height: 32
        highlighted: control.highlightedIndex === index
        contentItem: Label {
            text: modelData
            font: control.font
            color: highlighted ? theme.accentForeground : "#e2e3eb"
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            color: highlighted ? theme.accent : (hovered ? "#252734" : "transparent")
        }
    }

    popup: Popup {
        y: control.height + 2
        width: Math.max(control.width, control.popupMinWidth)
        implicitHeight: Math.min(contentItem.implicitHeight + 2, 260)
        padding: 1

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }

        background: Rectangle {
            color: "#181922"
            border.color: "#323444"
            radius: Math.min(5, theme.radius)
        }
    }
}
