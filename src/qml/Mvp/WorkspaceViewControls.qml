pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml
import "."

// Shared right-side workspace view mode, sort, inspector, and contextual gallery
// compare controls reused identically by both TopToolbar (Windows / multi-pane)
// and PaneHeader (macOS single-pane unified header).
Row {
    id: root
    property string iconPrefix: Theme.iconPrefix
    property int displayMode: 0
    property int sortMode: 0
    property bool activePaneAvailable: true
    property bool activeDirectoryAvailable: true
    property bool gridEnabled: true
    property bool galleryEnabled: true
    property bool inspectorVisible: false
    property bool rawInspectorHint: false
    property bool compareEnabled: false
    property int compareSelectionCount: 0
    property bool showLeadingDivider: false
    property bool showTrailingDivider: false
    property string compareObjectName: "compareButton"

    signal gridRequested()
    signal listRequested()
    signal galleryRequested()
    signal sortRequested()
    signal inspectorRequested()
    signal compareRequested()

    property alias gridControl: gridModeButton
    property alias listControl: listModeButton
    property alias galleryControl: galleryModeButton
    property alias sortControl: sortButton
    property alias inspectorControl: inspectorToggleButton
    property alias compareControl: galleryCompareButton

    spacing: 6
    height: 30

    Rectangle {
        visible: root.showLeadingDivider
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 18
        color: Theme.borderSubtle
    }

    Rectangle {
        id: viewModeSegmented
        anchors.verticalCenter: parent.verticalCenter
        width: viewModeRow.implicitWidth + 4
        height: 30
        radius: 8
        color: Theme.softHover
        border.width: 1
        border.color: Theme.borderSubtle

        Rectangle {
            id: viewModePill
            readonly property Item targetButton:
                root.displayMode === 0 ? gridModeButton
                : root.displayMode === 1 ? listModeButton : galleryModeButton
            x: targetButton.x + 2
            y: 2
            width: targetButton.width
            height: parent.height - 4
            radius: 6
            color: Theme.raisedSurface
            border.width: 1
            border.color: Theme.borderSubtle
            visible: root.activePaneAvailable && root.activeDirectoryAvailable
            Behavior on x { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
            Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        }

        Row {
            id: viewModeRow
            anchors.centerIn: parent
            spacing: 2

            AppIconButton {
                id: gridModeButton
                objectName: "gridModeButton"
                controlSize: 26
                renderedIconSize: 16
                suppressCheckedBackground: true
                toggleSemantic: true
                activeState: root.displayMode === 0
                enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.gridEnabled
                iconSource: root.iconPrefix + "grid.svg"
                toolTipText: root.gridEnabled
                             ? qsTranslate("TopToolbar.ui", "Grid view")
                             : qsTranslate("TopToolbar.ui", "Grid view is available with up to 2 browser panes")
                onClicked: root.gridRequested()
            }
            AppIconButton {
                id: listModeButton
                objectName: "listModeButton"
                controlSize: 26
                renderedIconSize: 16
                suppressCheckedBackground: true
                toggleSemantic: true
                activeState: root.displayMode === 1
                enabled: root.activePaneAvailable && root.activeDirectoryAvailable
                iconSource: root.iconPrefix + "list.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "List view")
                onClicked: root.listRequested()
            }
            AppIconButton {
                id: galleryModeButton
                objectName: "galleryModeButton"
                visible: root.galleryEnabled
                controlSize: 26
                renderedIconSize: 16
                suppressCheckedBackground: true
                toggleSemantic: true
                activeState: root.displayMode === 2
                enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.galleryEnabled
                iconSource: root.iconPrefix + "gallery.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "Gallery view")
                onClicked: root.galleryRequested()
            }
        }
    }

    AppIconButton {
        id: sortButton
        objectName: "sortButton"
        anchors.verticalCenter: parent.verticalCenter
        controlSize: 30
        renderedIconSize: 16
        enabled: root.activePaneAvailable && root.activeDirectoryAvailable
        iconSource: root.iconPrefix + "sort.svg"
        toolTipText: [qsTranslate("TopToolbar.ui", "Sort by name"),
                      qsTranslate("TopToolbar.ui", "Sort by modified time"),
                      qsTranslate("TopToolbar.ui", "Sort by file size"),
                      qsTranslate("TopToolbar.ui", "Sort by file type")][root.sortMode]
        onClicked: root.sortRequested()
    }

    Item {
        anchors.verticalCenter: parent.verticalCenter
        width: 30
        height: 30

        AppIconButton {
            id: inspectorToggleButton
            objectName: "inspectorToggleButton"
            anchors.fill: parent
            controlSize: 30
            renderedIconSize: 16
            toggleSemantic: true
            activeState: root.inspectorVisible
            enabled: root.activePaneAvailable && root.activeDirectoryAvailable
            iconSource: root.iconPrefix + "info.svg"
            toolTipText: root.inspectorVisible
                         ? qsTranslate("TopToolbar.ui", "Hide inspector")
                         : qsTranslate("TopToolbar.ui", "Show inspector (Properties, Histogram & RAW/YUV)")
            shortcutText: PlatformInfo.shortcut("⌘I", "Alt+Enter")
            onClicked: root.inspectorRequested()
        }

        Rectangle {
            visible: root.rawInspectorHint && !root.inspectorVisible
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 4
            width: 6
            height: 6
            radius: 3
            color: Theme.exposureAmber
        }
    }

    Button {
        id: galleryCompareButton
        objectName: root.compareObjectName
        visible: root.displayMode === 2 && root.compareEnabled
        anchors.verticalCenter: parent.verticalCenter
        height: 30
        width: galleryCompareBtnRow.implicitWidth + 18
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.name: qsTranslate("TopToolbar.ui", "Compare (%1)").arg(root.compareSelectionCount)
        onClicked: root.compareRequested()
        background: Rectangle {
            radius: 7
            color: galleryCompareButton.down ? Theme.primaryButtonPressed
                 : galleryCompareButton.hovered ? Theme.primaryButtonHover : Theme.primaryButton
            Rectangle {
                visible: galleryCompareButton.visualFocus
                anchors.fill: parent
                anchors.margins: -2
                radius: parent.radius + 2
                color: "transparent"
                border.width: 2
                border.color: Theme.focusRing
            }
        }
        contentItem: Item {
            Row {
                id: galleryCompareBtnRow
                anchors.centerIn: parent
                spacing: 4
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    source: "image://icons/dark/compare.svg"
                    sourceSize: Theme.iconSourceSize(14, 14, Screen.devicePixelRatio)
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTranslate("TopToolbar.ui", "Compare (%1)").arg(root.compareSelectionCount)
                    color: Theme.primaryButtonText
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Theme.emphasisFontWeight
                }
            }
        }
    }

    // Subtle visual boundary separating app tools from Windows system caption buttons.
    Item {
        visible: root.showTrailingDivider
        anchors.verticalCenter: parent.verticalCenter
        width: 8
        height: 18
        Rectangle {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: 18
            color: Theme.borderSubtle
        }
    }
}
