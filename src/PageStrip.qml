import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: strip
    color: "#121216"

    signal requestClear()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header
        Item {
            Layout.fillWidth: true
            height: 44

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 10
                spacing: 6

                Label {
                    text: {
                        var _l = translator.language
                        return backend.pageCount === 0
                               ? qsTr("Pages")
                               : qsTr("%n pages", "", backend.pageCount)
                    }
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    color: "#c8c9d4"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                Button {
                    text: qsTr("Clear")
                    flat: true
                    visible: backend.pageCount > 0
                    enabled: !backend.busy
                    font.pixelSize: 12
                    Material.foreground: "#9b9ca6"
                    onClicked: strip.requestClear()
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: "#22222b"
            }
        }

        // Duplex interleave helper banner
        Rectangle {
            Layout.fillWidth: true
            Layout.margins: 8
            visible: backend.canCombineSides
            height: combineBtn.implicitHeight + 12
            radius: Math.min(4, theme.radius)
            color: "#1d1d24"
            border.color: "#2d2d38"

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 6
                spacing: 4

                Button {
                    id: combineBtn
                    Layout.fillWidth: true
                    text: qsTr("Combine Sides")
                    enabled: !backend.busy
                    flat: true
                    font.pixelSize: 12
                    Material.foreground: theme.accent
                    onClicked: backend.combineSides()
                }
            }
        }

        // Thumbnails list
        ListView {
            id: listView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 10
            topMargin: 10
            bottomMargin: 10
            model: backend.pagesModel
            currentIndex: backend.selectedPageIndex

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                id: delegateRoot
                width: ListView.view.width
                height: 210

                readonly property bool isSelected: index === backend.selectedPageIndex

                Rectangle {
                    id: card
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: delegateRoot.width - 24
                    height: delegateRoot.height - 6
                    radius: Math.min(6, theme.radius)
                    color: isSelected ? "#1d1e26" : "#17171d"
                    border.width: isSelected ? 2 : 1
                    border.color: isSelected ? theme.accent : "#272732"

                    MouseArea {
                        anchors.fill: parent
                        onClicked: backend.selectPage(index)
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 6

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: Math.min(4, theme.radius)
                            color: "#0e0e11"
                            clip: true

                            Image {
                                anchors.fill: parent
                                anchors.margins: 4
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                cache: false
                                source: modelData.thumbUrl
                            }

                            Rectangle {
                                anchors.top: parent.top
                                anchors.left: parent.left
                                anchors.margins: 6
                                width: numLabel.implicitWidth + 12
                                height: 22
                                radius: Math.min(4, theme.radius)
                                color: isSelected ? theme.accent : "#cc141418"

                                Label {
                                    id: numLabel
                                    anchors.centerIn: parent
                                    text: modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                    font.pixelSize: 11
                                    font.weight: Font.Bold
                                    color: isSelected ? theme.accentForeground : "#e8e8ee"
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            ToolButton {
                                text: "↑"
                                implicitWidth: 28
                                implicitHeight: 28
                                enabled: !backend.busy && index > 0
                                onClicked: backend.movePage(index, index - 1)
                            }
                            ToolButton {
                                text: "↓"
                                implicitWidth: 28
                                implicitHeight: 28
                                enabled: !backend.busy && index + 1 < backend.pageCount
                                onClicked: backend.movePage(index, index + 1)
                            }
                            ToolButton {
                                text: "↻"
                                implicitWidth: 28
                                implicitHeight: 28
                                enabled: !backend.busy
                                onClicked: backend.rotatePage(index, 90)
                            }
                            Item { Layout.fillWidth: true }
                            ToolButton {
                                text: "✕"
                                implicitWidth: 28
                                implicitHeight: 28
                                enabled: !backend.busy
                                Material.foreground: "#e06c75"
                                onClicked: backend.deletePage(index)
                            }
                        }
                    }
                }
            }
        }

        // Empty state helper
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: backend.pageCount === 0

            Label {
                anchors.centerIn: parent
                width: parent.width - 32
                text: qsTr("Scanned and imported pages appear here.")
                color: "#6d6e79"
                font.pixelSize: 12
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
        }
    }
}
