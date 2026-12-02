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
    readonly property string modifiedText: detailsMode && !isNaN(modifiedAt.getTime())
                                          ? modifiedAt.toLocaleString(Qt.locale(), Locale.ShortFormat) : ""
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
    signal activated
    signal selectionRequested(bool extend, bool toggle)
    signal imageResizeRequested()
    signal imageExportRequested()

    component MetadataStrip: Item {
        id: metadataStrip
        required property string typeText
        required property var imageDimensions
        required property int sourceBitDepth
        required property string sizeText
        required property bool directory
        property string labelObjectName
        property string badgeObjectName

        readonly property string normalizedType: typeText.toUpperCase()
        readonly property bool yuvType: normalizedType === "YUV"
        readonly property bool rawType: normalizedType === "RAW" || normalizedType === "DNG" ||
                                        normalizedType === "CR2" || normalizedType === "CR3" ||
                                        normalizedType === "NEF" || normalizedType === "NRW" ||
                                        normalizedType === "ARW" || normalizedType === "SR2" ||
                                        normalizedType === "SRF" || normalizedType === "RAF" ||
                                        normalizedType === "ORF" || normalizedType === "ORW" ||
                                        normalizedType === "RW2" || normalizedType === "PEF" ||
                                        normalizedType === "IIQ" || normalizedType === "3FR" ||
                                        normalizedType === "ERF" || normalizedType === "MEF" ||
                                        normalizedType === "MOS" || normalizedType === "MRW" ||
                                        normalizedType === "X3F"
        readonly property color badgeSurface: yuvType ? Theme.yuvBadgeSurface
                                                     : rawType ? Theme.rawBadgeSurface
                                                               : Theme.encodedBadgeSurface
        readonly property color badgeBorder: yuvType ? Theme.yuvBadgeBorder
                                                    : rawType ? Theme.rawBadgeBorder
                                                              : Theme.encodedBadgeBorder
        readonly property color badgeInk: yuvType ? Theme.yuvBadgeText
                                                 : rawType ? Theme.rawBadgeText
                                                           : Theme.encodedBadgeText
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
                objectName: metadataStrip.badgeObjectName
                visible: !metadataStrip.directory
                Layout.preferredWidth: typeLabel.implicitWidth + 10
                Layout.preferredHeight: 17
                radius: 4
                color: metadataStrip.badgeSurface
                border.width: 1
                border.color: metadataStrip.badgeBorder

                Text {
                    id: typeLabel
                    anchors.centerIn: parent
                    text: metadataStrip.normalizedType
                    color: metadataStrip.badgeInk
                    font.family: Theme.uiFont
                    font.pixelSize: 10
                    font.weight: Theme.emphasisFontWeight
                }
            }

            Text {
                id: technicalText
                objectName: metadataStrip.labelObjectName
                Layout.fillWidth: true
                text: metadataStrip.directory
                      ? qsTr("Folder")
                      : root.rawParametersRequired
                        ? qsTranslate("RawParameters", "Set image parameters")
                        : metadataStrip.dimensionText + " · " +
                        metadataStrip.depthText + " · " + metadataStrip.sizeText
                elide: Text.ElideRight
                color: root.selected ? Theme.selectionMutedInk : Theme.mutedInk
                font.family: Theme.uiFont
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
                color: root.selected ? Theme.fileSelectionSurface : tileMouse.containsMouse ? Theme.paperWhite : "transparent"
                radius: 6
                border.width: 1
                border.color: root.selected ? Theme.fileSelectionBorder : tileMouse.containsMouse ? Theme.borderSubtle : "transparent"
            }
            Rectangle {
                id: imageWell
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 6
                height: Math.round(width * 0.75)
                radius: 4
                color: Theme.thumbnailWell
                border.color: Theme.borderSubtle
                border.width: 0
                clip: true
                Image {
                    id: gridPreview
                    objectName: "gridImagePreview"
                    anchors.fill: parent
                    // Keep both URL and requested size stable while the GridView moves. Changing
                    // either one cancels the current async response and briefly clears the texture,
                    // which appears as periodic flashing during a long scroll.
                    source: root.requestThumbnail && !root.directory
                            ? root.thumbnailUrl.toString() + "&shape=grid"
                              + (root.thumbnailFillMode === Image.PreserveAspectCrop ? "-fill" : "") : ""
                    visible: !root.directory
                    opacity: status === Image.Ready ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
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
                PanoramaBadge {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 4
                    visible: root.panoramaCandidate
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
                typeText: root.fileType
                imageDimensions: root.dimensions
                sourceBitDepth: root.bitDepth
                sizeText: root.fileSizeText
                directory: root.directory
                labelObjectName: "gridTechnicalLabel"
                badgeObjectName: "gridTypeBadge"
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

                    Image {
                        id: listFileIcon
                        objectName: root.directory ? "listFolderIcon" : "listFileIcon"
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 18
                        height: 18
                        visible: listPreview.status !== Image.Ready
                        source: root.directory ? root.thumbnailUrl : Theme.iconPrefix + "thumbnail-preview.svg"
                        sourceSize: Qt.size(36, 36)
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
                        anchors.leftMargin: 34
                        anchors.rightMargin: 8
                        text: root.fileName
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: Theme.bodyFontSize
                    }
                }
                DetailsCell {
                    width: root.detailsColumns.dateWidth
                    text: root.modifiedText || "—"
                }
                DetailsCell {
                    width: root.detailsColumns.typeWidth
                    text: root.directory ? qsTr("Folder") : root.fileType.toUpperCase()
                }
                DetailsCell {
                    width: root.detailsColumns.sizeWidth
                    text: root.fileSizeText || "—"
                    horizontalAlignment: Text.AlignRight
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

    Rectangle {
        visible: root.selected && !root.detailsMode
        x: root.width - 30
        y: 12
        width: 18
        height: 18
        radius: 9
        color: Theme.fileSelectionBadge
        Text {
            anchors.centerIn: parent
            visible: root.selectionOrdinal > 0
            text: root.selectionOrdinal
            color: Theme.primaryButtonText
            font.family: Theme.monoFont
            font.pixelSize: 10
            font.weight: Font.Medium
        }
        Rectangle {
            anchors.centerIn: parent
            visible: root.selectionOrdinal <= 0
            width: 6
            height: 6
            radius: 3
            color: Theme.primaryButtonText
        }
    }

    DropArea {
        id: folderDropArea
        anchors.fill: parent
        enabled: root.directory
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
            color: "#197893A6"
            border.color: Theme.primaryButton
            border.width: 2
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
