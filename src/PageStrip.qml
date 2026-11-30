import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: strip
    color: "#121216"

    property bool horizontal: false
    signal requestClear()

    // Vertical layout (wide mode)
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: !strip.horizontal

        Item {
            Layout.fillWidth: true
            height: 40

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 4

                Label {
                    text: {
                        var _l = translator.language
                        return backend.pageCount === 0
                               ? qsTr("Pages")
                               : qsTr("%n pages", "", backend.pageCount)
                    }
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#c8c9d4"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                FolioButton {
                    text: qsTr("✦ Split")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount >= 2
                    enabled: !backend.busy && !backend.aiBusy
                    tooltipText: qsTr("Auto-split stack into documents with AI (Ctrl+Shift+G)")
                    onClicked: backend.autoSplitWithAi()
                }

                FolioButton {
                    text: qsTr("Clear")
                    variant: "ghost"
                    compact: true
                    visible: backend.pageCount > 0
                    enabled: !backend.busy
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

        ListView {
            id: vListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            topMargin: 8
            bottomMargin: 8
            model: !strip.horizontal ? backend.pagesModel : []
            currentIndex: backend.selectedPageIndex

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                id: vDelegateRoot
                width: ListView.view.width
                readonly property bool showDocHeader: backend.documentCount > 1 && (index === 0 || modelData.startsNewDoc)
                readonly property bool isSelected: index === backend.selectedPageIndex
                height: showDocHeader ? 200 : 174

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.bottomMargin: 4
                    spacing: 4

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 22
                        visible: vDelegateRoot.showDocHeader
                        radius: Math.min(4, theme.radius)
                        color: modelData.docIndex === backend.activeDocumentIndex ? "#1d202d" : "#16171f"
                        border.width: 1
                        border.color: modelData.docIndex === backend.activeDocumentIndex ? theme.accent : "#272936"

                        MouseArea {
                            anchors.fill: parent
                            onClicked: backend.selectPage(index)
                        }

                        Label {
                            anchors.fill: parent
                            anchors.leftMargin: 7
                            anchors.rightMargin: 7
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            text: qsTr("Doc %1").arg(modelData.docNumber)
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            color: modelData.docIndex === backend.activeDocumentIndex ? theme.accent : "#b9bbc8"
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: Math.min(6, theme.radius)
                        color: vDelegateRoot.isSelected ? "#1d1e28" : "#17171d"
                        border.width: vDelegateRoot.isSelected ? 2 : 1
                        border.color: vDelegateRoot.isSelected ? theme.accent : "#272732"

                        MouseArea {
                            anchors.fill: parent
                            onClicked: backend.selectPage(index)
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 7
                            spacing: 5

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: Math.min(4, theme.radius)
                                color: "#0c0c10"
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
                                    anchors.margins: 5
                                    width: vNumLabel.implicitWidth + 10
                                    height: 20
                                    radius: Math.min(4, theme.radius)
                                    color: vDelegateRoot.isSelected ? theme.accent : "#cc141418"

                                    Label {
                                        id: vNumLabel
                                        anchors.centerIn: parent
                                        text: backend.documentCount > 1
                                              ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                              : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                        font.pixelSize: 11
                                        font.weight: Font.Bold
                                        color: vDelegateRoot.isSelected ? theme.accentForeground : "#e8e8ee"
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                FolioButton {
                                    text: "↑"
                                    variant: "ghost"
                                    compact: true
                                    implicitWidth: 24
                                    leftPadding: 3
                                    rightPadding: 3
                                    enabled: !backend.busy && index > 0
                                    onClicked: backend.movePage(index, index - 1)
                                }
                                FolioButton {
                                    text: "↓"
                                    variant: "ghost"
                                    compact: true
                                    implicitWidth: 24
                                    leftPadding: 3
                                    rightPadding: 3
                                    enabled: !backend.busy && index + 1 < backend.pageCount
                                    onClicked: backend.movePage(index, index + 1)
                                }
                                FolioButton {
                                    text: "↻"
                                    variant: "ghost"
                                    compact: true
                                    implicitWidth: 24
                                    leftPadding: 3
                                    rightPadding: 3
                                    enabled: !backend.busy
                                    onClicked: backend.rotatePage(index, 90)
                                }
                                FolioButton {
                                    text: "✂"
                                    variant: "ghost"
                                    compact: true
                                    implicitWidth: 24
                                    leftPadding: 3
                                    rightPadding: 3
                                    visible: index > 0
                                    active: modelData.startsNewDoc
                                    tooltipText: qsTr("Split / merge document here (S)")
                                    enabled: !backend.busy
                                    onClicked: backend.toggleSplitAtPage(index)
                                }
                                Item { Layout.fillWidth: true }
                                FolioButton {
                                    text: "✕"
                                    variant: "danger"
                                    compact: true
                                    implicitWidth: 24
                                    leftPadding: 3
                                    rightPadding: 3
                                    enabled: !backend.busy
                                    onClicked: backend.deletePage(index)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Horizontal layout (compact / tiled mode)
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: strip.horizontal

        Item {
            Layout.preferredWidth: 88
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 7
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: {
                        var _l = translator.language
                        return qsTr("%n pages", "", backend.pageCount)
                    }
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#c8c9d4"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }

                Item { Layout.fillHeight: true }

                FolioButton {
                    Layout.fillWidth: true
                    text: qsTr("✦ Split")
                    variant: "secondary"
                    compact: true
                    visible: backend.pageCount >= 2
                    enabled: !backend.busy && !backend.aiBusy
                    tooltipText: qsTr("Auto-split stack into documents with AI (Ctrl+Shift+G)")
                    onClicked: backend.autoSplitWithAi()
                }

                FolioButton {
                    Layout.fillWidth: true
                    text: qsTr("Clear")
                    variant: "ghost"
                    compact: true
                    visible: backend.pageCount > 0
                    enabled: !backend.busy
                    onClicked: strip.requestClear()
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: "#22222b"
            }
        }

        ListView {
            id: hListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: ListView.Horizontal
            clip: true
            spacing: 8
            leftMargin: 8
            rightMargin: 8
            model: strip.horizontal ? backend.pagesModel : []
            currentIndex: backend.selectedPageIndex

            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                id: hDelegateRoot
                width: 112
                height: ListView.view.height

                readonly property bool isSelected: index === backend.selectedPageIndex

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    width: 2
                    visible: backend.documentCount > 1 && modelData.startsNewDoc
                    color: theme.accent
                }

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: (backend.documentCount > 1 && modelData.startsNewDoc) ? 5 : 2
                    width: hDelegateRoot.width - ((backend.documentCount > 1 && modelData.startsNewDoc) ? 7 : 4)
                    height: hDelegateRoot.height - 14
                    radius: Math.min(6, theme.radius)
                    color: isSelected ? "#1d1e28" : "#17171d"
                    border.width: isSelected ? 2 : 1
                    border.color: isSelected ? theme.accent : "#272732"

                    MouseArea {
                        anchors.fill: parent
                        onClicked: backend.selectPage(index)
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 5
                        spacing: 4

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: Math.min(4, theme.radius)
                            color: "#0c0c10"
                            clip: true

                            Image {
                                anchors.fill: parent
                                anchors.margins: 3
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                cache: false
                                source: modelData.thumbUrl
                            }

                            Rectangle {
                                anchors.top: parent.top
                                anchors.left: parent.left
                                anchors.margins: 4
                                width: hNumLabel.implicitWidth + 8
                                height: 18
                                radius: Math.min(4, theme.radius)
                                color: isSelected ? theme.accent : "#cc141418"

                                Label {
                                    id: hNumLabel
                                    anchors.centerIn: parent
                                    text: backend.documentCount > 1
                                          ? ("D" + modelData.docNumber + "·" + modelData.pageInDoc)
                                          : modelData.pageNumber.toLocaleString(Qt.locale(), 'f', 0)
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    color: isSelected ? theme.accentForeground : "#e8e8ee"
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            FolioButton {
                                text: "←"
                                variant: "ghost"
                                compact: true
                                implicitWidth: 21
                                leftPadding: 2
                                rightPadding: 2
                                enabled: !backend.busy && index > 0
                                onClicked: backend.movePage(index, index - 1)
                            }
                            FolioButton {
                                text: "→"
                                variant: "ghost"
                                compact: true
                                implicitWidth: 21
                                leftPadding: 2
                                rightPadding: 2
                                enabled: !backend.busy && index + 1 < backend.pageCount
                                onClicked: backend.movePage(index, index + 1)
                            }
                            FolioButton {
                                text: "↻"
                                variant: "ghost"
                                compact: true
                                implicitWidth: 21
                                leftPadding: 2
                                rightPadding: 2
                                enabled: !backend.busy
                                onClicked: backend.rotatePage(index, 90)
                            }
                            Item { Layout.fillWidth: true }
                            FolioButton {
                                text: "✕"
                                variant: "danger"
                                compact: true
                                implicitWidth: 21
                                leftPadding: 2
                                rightPadding: 2
                                enabled: !backend.busy
                                onClicked: backend.deletePage(index)
                            }
                        }
                    }
                }
            }
        }
    }
}
