pragma ComponentBehavior: Bound
// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

Item {
    id: root
    required property var controller
    property var workspaceController: controller
    property var settingsController: null
    property bool contentInteractionEnabled: true
    readonly property alias dragHandler: tileDragHandler
    property string path
    property string fileName
    property string technicalLabel
    property string fileType
    property var dimensions
    property bool panoramaCandidate: false
    property int bitDepth: 0
    property bool rawParametersRequired: false
    property string fileSizeText
    property date modifiedAt
    required property QtObject detailsColumns
    property bool alternateRow: false
    property bool activePane: true
    readonly property bool detailsMode: displayMode === 1
    readonly property bool macStyle: Qt.platform.os === "osx"
    readonly property int detailsRowRadius: macStyle ? Theme.radius : 2
    readonly property string modifiedText: {
        if (!detailsMode || isNaN(modifiedAt.getTime())) return ""
        const pad = function(n) { return n < 10 ? "0" + n : String(n) }
        return modifiedAt.getFullYear() + "-" + pad(modifiedAt.getMonth() + 1) + "-" + pad(modifiedAt.getDate())
            + " " + pad(modifiedAt.getHours()) + ":" + pad(modifiedAt.getMinutes())
    }
    property bool requestThumbnail: true
    property bool componentReady: false
    property bool visualStarted: false
    Component.onCompleted: {
        componentReady = true
        visualStarted = requestThumbnail
    }
    onRequestThumbnailChanged: {
        if (componentReady && requestThumbnail) visualStarted = true
    }
    readonly property bool thumbnailReady: visualLoader.item !== null && visualLoader.item.thumbnailReady
    property url thumbnailUrl
    property bool directory: false
    property bool keyboardCurrent: false
    readonly property int thumbnailFillMode: settingsController && settingsController.thumbnailPresentation === "fill"
                                             ? Image.PreserveAspectCrop : Image.PreserveAspectFit
    property bool selected: false
    property int selectionOrdinal: 0
    property int displayMode: 0
    readonly property string normalizedFileType: fileType.toUpperCase()
    readonly property bool isYuvFormat: normalizedFileType === "YUV"
    readonly property bool isRawFormat:
        normalizedFileType === "RAW" || normalizedFileType === "DNG" ||
        normalizedFileType === "CR2" || normalizedFileType === "CR3" ||
        normalizedFileType === "NEF" || normalizedFileType === "NRW" ||
        normalizedFileType === "ARW" || normalizedFileType === "SR2" ||
        normalizedFileType === "SRF" || normalizedFileType === "RAF" ||
        normalizedFileType === "ORF" || normalizedFileType === "ORW" ||
        normalizedFileType === "RW2" || normalizedFileType === "PEF" ||
        normalizedFileType === "IIQ" || normalizedFileType === "3FR" ||
        normalizedFileType === "ERF" || normalizedFileType === "MEF" ||
        normalizedFileType === "MOS" || normalizedFileType === "MRW" ||
        normalizedFileType === "X3F"
    readonly property bool isProfessionalFormat: isYuvFormat || isRawFormat ||
        normalizedFileType === "EXR" || normalizedFileType === "JXL" ||
        normalizedFileType === "HDR" || normalizedFileType === "TIFF" || normalizedFileType === "TIF"
    readonly property color formatBadgeSurface: isYuvFormat ? Theme.yuvBadgeSurface
                                                            : isRawFormat ? Theme.rawBadgeSurface
                                                                          : Theme.encodedBadgeSurface
    readonly property color formatBadgeText: isYuvFormat ? Theme.yuvBadgeText
                                                        : isRawFormat ? Theme.rawBadgeText
                                                                      : Theme.encodedBadgeText
    signal activated
    signal selectionRequested(bool extend, bool toggle)
    signal imageResizeRequested()
    signal imageExportRequested()

    component MetadataStrip: Item {
        id: metadataStrip
        required property var imageDimensions
        required property int sourceBitDepth
        required property string sizeText
        required property bool directory
        property string labelObjectName

        readonly property string dimensionText:
            imageDimensions && imageDimensions.width > 0 && imageDimensions.height > 0
                ? imageDimensions.width + "×" + imageDimensions.height
                : qsTr("Reading size…")
        readonly property string depthText: sourceBitDepth > 0
                                                ? sourceBitDepth + "b"
                                                : qsTr("Reading…")
        readonly property bool truncated: technicalText.truncated

        height: 18

        RowLayout {
            anchors.fill: parent
            spacing: 6

            Rectangle {
                id: typeBadge
                visible: !metadataStrip.directory && root.detailsMode
                Layout.preferredWidth: typeLabel.implicitWidth + 10
                Layout.preferredHeight: 17
                radius: 4
                color: root.formatBadgeSurface
                border.width: 0

                Text {
                    id: typeLabel
                    anchors.centerIn: parent
                    text: root.normalizedFileType
                    color: root.formatBadgeText
                    font.family: Theme.uiFont
                    font.pixelSize: 10
                    font.weight: Theme.emphasisFontWeight
                }
            }

            Text {
                id: technicalText
                objectName: metadataStrip.labelObjectName
                Layout.fillWidth: true
                readonly property string compactSize: metadataStrip.sizeText
                readonly property bool showBitDepth: metadataStrip.width >= 164
                text: metadataStrip.directory
                      ? qsTr("Folder")
                      : root.rawParametersRequired
                        ? qsTranslate("RawParameters", "Set image parameters")
                        : (showBitDepth
                           ? metadataStrip.dimensionText + " · " + metadataStrip.depthText + " · " + compactSize
                           : metadataStrip.dimensionText + " · " + compactSize)
                elide: Text.ElideRight
                color: root.selected ? Theme.selectionMutedInk : Theme.mutedInk
                font.family: Theme.monoFont
                font.pixelSize: Theme.metadataFontSize
            }
        }
    }

    Drag.active: tileDragHandler.active && root.selected
    Drag.dragType: Drag.Automatic
    Drag.supportedActions: Qt.CopyAction
    Drag.mimeData: ({ "text/uri-list": root.controller.selectedUriList })
    Drag.imageSource: tileDragHandler.active && root.requestThumbnail ? root.thumbnailUrl : ""
    Drag.hotSpot.x: Math.min(root.width / 2, 80)
    Drag.hotSpot.y: Math.min(root.height / 2, 60)

    width: GridView.view ? GridView.view.cellWidth - 16 : 160
    height: detailsMode ? detailsColumns.rowHeight : width * 0.75 + (displayMode === 2 ? 36 : 48)

    FileToolTip {
        objectName: "thumbnailFileToolTip"
        parent: root
        path: root.path
        fileName: root.fileName
        technicalLabel: root.technicalLabel
        modifiedText: root.modifiedText
        directory: root.directory
        visible: tileMouse.containsMouse && !tileDragHandler.active && root.path.length > 0
                 && (root.displayMode !== 0 || (visualLoader.item !== null && visualLoader.item.textTruncated))
    }

    Loader {
        id: visualLoader
        asynchronous: true
        anchors.fill: parent
        // Cache-buffer cells keep geometry without incubating all their text and
        // layout items. Once requested, retain the visual across delegate reuse.
        active: root.detailsMode || root.visualStarted || root.directory
        sourceComponent: root.detailsMode ? listVisual : gridVisual
    }

    Component {
        id: gridVisual
        Item {
            readonly property bool thumbnailReady: gridPreview.status === Image.Ready
            readonly property bool textTruncated: gridName.truncated || gridMetaStrip.truncated
            Rectangle {
                anchors.fill: parent
                color: root.selected ? Theme.accentSurface : Theme.paperWhite
                opacity: root.selected ? (Theme.darkMode ? 0.42 : 0.65)
                         : tileMouse.containsMouse ? 1.0 : 0.0
                radius: 6
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
            }
            Rectangle {
                id: imageWell
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                anchors.topMargin: 5
                height: Math.round(width * 0.75)
                radius: 6
                color: Theme.thumbnailWell
                border.color: root.selected ? Theme.accent
                            : tileMouse.containsMouse ? Theme.borderStrong : Theme.borderSubtle
                border.width: root.selected ? 2 : 1
                clip: true
                Image {
                    id: gridPreview
                    objectName: "gridImagePreview"
                    anchors.fill: parent
                    source: root.requestThumbnail && !root.directory
                            ? root.thumbnailUrl.toString() + "&shape=grid"
                              + (root.thumbnailFillMode === Image.PreserveAspectCrop ? "-fill" : "") : ""
                    visible: !root.directory
                    opacity: status === Image.Ready ? 1 : 0
                    scale: tileMouse.containsMouse && status === Image.Ready ? 1.02 : 1.0
                    Behavior on opacity { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                    Behavior on scale { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                    asynchronous: true
                    cache: true
                    sourceSize: Qt.size(384, 384)
                    fillMode: root.thumbnailFillMode
                    smooth: !root.settingsController || root.settingsController.smoothDisplay
                    mipmap: !root.settingsController || root.settingsController.smoothDisplay
                }
                Image {
                    id: gridFolderIcon
                    objectName: "gridFolderIcon"
                    anchors.centerIn: parent
                    width: Math.round(Math.min(imageWell.width, imageWell.height) * 0.58)
                    height: width
                    source: root.directory ? root.thumbnailUrl : ""
                    visible: root.directory
                    asynchronous: true
                    cache: true
                    sourceSize: Qt.size(192, 192)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
                Row {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 5
                    spacing: 4
                    visible: !root.directory

                    ThumbnailBadge {
                        objectName: "gridTypeBadge"
                        visible: root.isProfessionalFormat &&
                                 (!root.settingsController || root.settingsController.showThumbnailFormatBadges)
                        text: root.normalizedFileType
                        color: "#BF121216"
                        textColor: "#F4F4F6"
                    }
                    PanoramaBadge {
                        visible: root.panoramaCandidate
                    }
                }
                // Clickable amber CTA pill when RAW/YUV needs parameters
                Rectangle {
                    visible: !root.directory && root.rawParametersRequired
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 5
                    width: rawWarnLabel.implicitWidth + 12
                    height: 18
                    radius: 4
                    color: "#EBDF9F42"
                    z: 3
                    Text {
                        id: rawWarnLabel
                        anchors.centerIn: parent
                        text: qsTr("Configure RAW ↗")
                        color: "#1F1304"
                        font.family: Theme.uiFont
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.selectionRequested(false, false)
                            root.controller.editSelectedRawParameters()
                        }
                    }
                }
            }
            Text {
                id: gridName
                objectName: "gridFileName"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: imageWell.bottom
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 6
                text: root.fileName
                elide: Text.ElideMiddle
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.bodyFontSize
                font.weight: Theme.bodyFontWeight
            }
            MetadataStrip {
                id: gridMetaStrip
                visible: root.displayMode !== 2
                anchors.left: gridName.left
                anchors.right: gridName.right
                anchors.top: gridName.bottom
                anchors.topMargin: 3
                imageDimensions: root.dimensions
                sourceBitDepth: root.bitDepth
                sizeText: root.fileSizeText
                directory: root.directory
                labelObjectName: "gridTechnicalLabel"
            }
        }
    }

    Component {
        id: listVisual
        Item {
            readonly property bool thumbnailReady: listPreview.status === Image.Ready
            readonly property bool textTruncated: listName.truncated
            Rectangle {
                anchors.fill: parent
                color: root.selected ? (root.activePane ? Theme.accentHoverSurface : Theme.pressedSurface)
                                     : tileMouse.containsMouse ? Theme.softHover
                                     : root.macStyle && root.alternateRow ? Theme.paperWhite : "transparent"
                radius: root.detailsRowRadius
            }

            Row {
                anchors.fill: parent
                Item {
                    width: root.detailsColumns.nameWidth
                    height: parent.height
                    clip: true

                    // Compare ordinal badge or subtle checkbox in List View (fixes hidden ordinal bug!)
                    Rectangle {
                        id: listOrdinalDot
                        visible: !root.directory && (root.selected || tileMouse.containsMouse)
                        anchors.left: parent.left
                        anchors.leftMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        width: 18
                        height: 18
                        radius: 9
                        color: root.selected ? Theme.fileSelectionBadge : "transparent"
                        border.width: root.selected ? 0 : 1
                        border.color: Theme.borderStrong
                        Text {
                            anchors.centerIn: parent
                            text: root.selected
                                  ? (root.selectionOrdinal > 0 ? String(root.selectionOrdinal) : "✓")
                                  : "+"
                            color: root.selected ? Theme.primaryButtonText : Theme.faintInk
                            font.family: Theme.monoFont
                            font.pixelSize: 10
                            font.weight: Font.Medium
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.selectionRequested(false, true)
                        }
                    }

                    Image {
                        id: listFileIcon
                        objectName: root.directory ? "listFolderIcon" : "listFileIcon"
                        anchors.left: parent.left
                        anchors.leftMargin: 28
                        anchors.verticalCenter: parent.verticalCenter
                        width: 22
                        height: 18
                        visible: listPreview.status !== Image.Ready
                        source: root.directory ? root.thumbnailUrl : Theme.iconPrefix + "thumbnail-preview.svg"
                        sourceSize: Qt.size(44, 36)
                        fillMode: Image.PreserveAspectFit
                    }
                    Image {
                        id: listPreview
                        objectName: "listImagePreview"
                        anchors.fill: listFileIcon
                        source: root.requestThumbnail && !root.directory
                                ? root.thumbnailUrl.toString() + "&shape=list" : ""
                        visible: status === Image.Ready
                        asynchronous: true
                        sourceSize: Qt.size(48, 48)
                        fillMode: Image.PreserveAspectFit
                        smooth: !root.settingsController || root.settingsController.smoothDisplay
                    }
                    Text {
                        id: listName
                        objectName: "listFileName"
                        anchors.fill: parent
                        anchors.leftMargin: 56
                        anchors.rightMargin: 8
                        text: root.fileName
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 13
                        font.weight: root.selected ? Theme.emphasisFontWeight : Font.Normal
                    }
                }
                DetailsCell {
                    width: root.detailsColumns.resolutionWidth || 0
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                    text: root.directory ? "—"
                        : (root.dimensions && root.dimensions.width > 0 && root.dimensions.height > 0
                           ? root.dimensions.width + "×" + root.dimensions.height : "—")
                }
                Item {
                    width: root.detailsColumns.typeWidth
                    height: parent.height
                    visible: width > 0
                    Rectangle {
                        visible: !root.directory
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: listFmtText.implicitWidth + 10
                        height: 18
                        radius: 4
                        color: root.formatBadgeSurface
                        Text {
                            id: listFmtText
                            anchors.centerIn: parent
                            text: root.normalizedFileType
                            color: root.formatBadgeText
                            font.family: Theme.monoFont
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                        }
                    }
                    Text {
                        visible: root.directory
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Folder")
                        color: Theme.mutedInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                    }
                }
                DetailsCell {
                    width: root.detailsColumns.sizeWidth
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                    text: root.fileSizeText || "—"
                    horizontalAlignment: Text.AlignRight
                }
                DetailsCell {
                    width: root.detailsColumns.dateWidth
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                    text: root.modifiedText || "—"
                }
            }
        }
    }

    component DetailsCell: Text {
        height: parent.height
        visible: width > 0
        leftPadding: 8
        rightPadding: 8
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: root.selected && root.activePane ? Theme.selectionMutedInk : Theme.mutedInk
        font.family: Theme.uiFont
        font.pixelSize: Theme.captionFontSize
    }

    Rectangle {
        objectName: "thumbnailKeyboardFocus"
        visible: root.keyboardCurrent
        anchors.fill: parent
        anchors.margins: 1
        radius: root.detailsMode ? root.detailsRowRadius : Theme.radius
        color: "transparent"
        border.width: root.detailsMode ? 1 : 2
        border.color: Theme.keyboardFocus
    }

    // One-hand Compare Queue Toggle / Selection Ordinal Badge (top-right in Grid mode)
    Rectangle {
        visible: !root.detailsMode && !root.directory && (root.selected || tileMouse.containsMouse || quickCheckMouse.containsMouse)
        x: root.width - 30
        y: 10
        width: 20
        height: 20
        radius: 10
        z: 5
        color: root.selected ? Theme.fileSelectionBadge : "#B8121216"
        border.width: root.selected ? 0 : 1
        border.color: "#70FFFFFF"
        scale: root.selected ? 1.0 : 0.92
        Behavior on scale { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutBack } }
        Text {
            anchors.centerIn: parent
            text: root.selected
                  ? (root.selectionOrdinal > 0 ? String(root.selectionOrdinal) : "✓")
                  : "+"
            color: "#FFFFFF"
            font.family: Theme.monoFont
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        ToolTip.visible: quickCheckMouse.containsMouse
        ToolTip.delay: 450
        ToolTip.text: root.selected ? qsTr("Remove from compare queue") : qsTr("Add to compare queue")
        MouseArea {
            id: quickCheckMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.selectionRequested(false, true)
        }
    }

    Loader {
        anchors.fill: parent
        active: root.directory
        sourceComponent: Component {
            DropArea {
                id: folderDropArea
                anchors.fill: parent
                onEntered: function(drag) {
                    if (drag.hasUrls)
                        drag.acceptProposedAction()
                }
                onDropped: function(drop) {
                    if (!drop.hasUrls)
                        return
                    root.controller.copyDroppedUrlsInto(drop.urls, root.path)
                    drop.acceptProposedAction()
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    visible: folderDropArea.containsDrag
                    radius: Theme.radius
                    color: Theme.dropHighlightOverlay
                    border.color: Theme.dropHighlightBorder
                    border.width: 2
                }
            }
        }
    }

    MouseArea {
        id: tileMouse
        objectName: "thumbnailMouseArea"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        onClicked: function (mouse) {
            if (mouse.button === Qt.RightButton) {
                if (!root.selected)
                    root.selectionRequested(false, false);
                root.popupContextMenu();
                return;
            }
            const toggle = (mouse.modifiers & Qt.ControlModifier) || (mouse.modifiers & Qt.MetaModifier);
            const extend = (mouse.modifiers & Qt.ShiftModifier);
            root.selectionRequested(extend, toggle);
        }
        onDoubleClicked: root.activated()
    }

    DragHandler {
        id: tileDragHandler
        acceptedButtons: Qt.LeftButton
        target: null
        enabled: root.contentInteractionEnabled && root.path.length > 0 &&
                 (!contextMenuLoader.item || !contextMenuLoader.item.visible)
        onActiveChanged: {
            if (active && !root.selected)
                root.selectionRequested(false, false);
        }
    }

    property bool contextPopupPending: false
    function popupContextMenu() {
        contextPopupPending = true
        contextMenuLoader.active = true
        if (contextPopupPending && contextMenuLoader.status === Loader.Ready) {
            contextPopupPending = false
            contextMenuLoader.item.popup()
        }
    }
    function closeContextMenu() {
        contextPopupPending = false
        if (contextMenuLoader.item) contextMenuLoader.item.close()
    }
    onPathChanged: closeContextMenu()
    onDirectoryChanged: closeContextMenu()
    onVisibleChanged: {
        if (!visible) closeContextMenu()
    }
    Loader {
        id: contextMenuLoader
        objectName: "thumbnailContextMenuLoader"
        active: false
        sourceComponent: contextMenuComponent
        onLoaded: {
            if (root.contextPopupPending) {
                root.contextPopupPending = false
                item.popup()
            }
        }
    }

    Component {
        id: contextMenuComponent
        ItemContextMenu {
            id: itemMenu
            parent: root
            objectName: root.directory ? "folderContextMenu"
                     : itemMenu.isRawFile ? "rawContextMenu" : "imageContextMenu"
            controller: root.controller
            workspaceController: root.workspaceController
            itemPath: root.path
            isFolder: root.directory
            onOpenRequested: root.activated()
            onResizeRequested: root.imageResizeRequested()
            onExportRequested: root.imageExportRequested()
        }
    }

}
