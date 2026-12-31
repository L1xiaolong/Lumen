pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Item {
    id: root
    required property var controller
    property var workspaceController: controller
    property var settingsController: null
    property bool contentInteractionEnabled: true
    property string path
    property string fileName
    property string technicalLabel
    property string fileType
    property string formatBadge: ""
    property bool isRawFile: false
    property var dimensions
    property bool panoramaCandidate: false
    property int bitDepth: 0
    property bool rawParametersRequired: false
    property string fileSizeText
    property date modifiedAt
    required property var detailsColumns
    property bool alternateRow: false
    property bool activePane: true
    property bool contextMenuVisible: false
    readonly property bool detailsMode: displayMode === 1
    readonly property bool macStyle: PlatformInfo.isMacOS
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
    property url thumbnailUrl
    property bool directory: false
    property bool keyboardCurrent: false
    readonly property int thumbnailFillMode: settingsController && settingsController.thumbnailPresentation === "fill"
                                             ? Image.PreserveAspectCrop : Image.PreserveAspectFit
    property bool selected: false
    property int selectionOrdinal: 0
    property int displayMode: 0
    readonly property string normalizedFileType: formatBadge.length > 0 ? formatBadge : fileType.toUpperCase()
    readonly property bool isYuvFormat: normalizedFileType === "YUV"
    readonly property bool isProfessionalFormat: formatBadge.length > 0 ||
        normalizedFileType === "TIFF" || normalizedFileType === "TIF"
    readonly property color formatBadgeSurface: isYuvFormat ? Theme.yuvBadgeSurface
                                                            : isRawFile ? Theme.rawBadgeSurface
                                                                        : Theme.encodedBadgeSurface
    readonly property color formatBadgeText: isYuvFormat ? Theme.yuvBadgeText
                                                        : isRawFile ? Theme.rawBadgeText
                                                                    : Theme.encodedBadgeText
    readonly property var visualItem: visualLoader.item
    readonly property bool textTruncated: Boolean(visualItem && visualItem.textTruncated)
    readonly property bool draggingActive: tileDragHandler.active
    readonly property bool tileHovered: tileHover.hovered
    signal activated
    signal selectionRequested(bool extend, bool toggle)
    signal imageResizeRequested()
    signal imageExportRequested()
    signal contextMenuRequested(var tile, real localX, real localY)
    signal hoverStateChanged(var tile, bool hovered)

    width: GridView.view ? GridView.view.cellWidth - 16 : 160
    height: detailsMode ? detailsColumns.rowHeight : width * 0.75 + (displayMode === 2 ? 36 : 48)
    // Quantize requested thumbnail resolution to discrete power-friendly tiers matching
    // rendered cellWidth * DPR so small grid cards never over-allocate 384x384 textures.
    readonly property int thumbnailSourceEdge: {
        const physical = Math.ceil(Math.max(width, 64) * root.Screen.devicePixelRatio)
        if (physical <= 128) return 128
        if (physical <= 192) return 192
        if (physical <= 256) return 256
        return 384
    }

    HoverHandler {
        id: tileHover
        blocking: false
        onHoveredChanged: root.hoverStateChanged(root, hovered)
    }

    // Placed behind visualLoader so interactive tile sub-controls (RAW configure pill,
    // list compare-queue toggle, grid '+' badge) sit above tileMouse and remain clickable.
    MouseArea {
        id: tileMouse
        objectName: "thumbnailMouseArea"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: function (mouse) {
            if (mouse.button === Qt.RightButton) {
                if (!root.selected)
                    root.selectionRequested(false, false);
                root.contextMenuRequested(root, mouse.x, mouse.y);
                return;
            }
            const toggle = (mouse.modifiers & Qt.ControlModifier) || (mouse.modifiers & Qt.MetaModifier);
            const extend = (mouse.modifiers & Qt.ShiftModifier);
            root.selectionRequested(extend, toggle);
        }
        onDoubleClicked: root.activated()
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
            readonly property bool textTruncated: gridName.truncated || gridMetaText.truncated
            Rectangle {
                anchors.fill: parent
                color: root.selected ? Theme.accentSurface : Theme.paperWhite
                opacity: root.selected ? (Theme.darkMode ? 0.42 : 0.65)
                         : root.tileHovered ? 1.0 : 0.0
                radius: 6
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
                            : root.tileHovered ? Theme.borderStrong : Theme.borderSubtle
                border.width: root.selected ? 2 : 1
                // Only clip the single hovered tile during 1.02 hover scale so the rest of
                // the contact sheet batches into minimal GPU draw calls.
                clip: root.tileHovered
                Image {
                    id: gridPreview
                    objectName: root.directory ? "gridFolderIcon" : "gridImagePreview"
                    anchors.fill: root.directory ? undefined : parent
                    anchors.margins: root.directory ? 0 : (root.selected ? 2 : 1)
                    anchors.centerIn: root.directory ? parent : undefined
                    width: root.directory ? Math.round(Math.min(imageWell.width, imageWell.height) * 0.58) : 0
                    height: root.directory ? width : 0
                    source: root.directory
                            ? root.thumbnailUrl
                            : (root.requestThumbnail ? root.thumbnailUrl : "")
                    opacity: root.directory || status === Image.Ready ? 1 : 0
                    scale: !root.directory && root.tileHovered && status === Image.Ready ? 1.02 : 1.0
                    asynchronous: true
                    cache: root.directory
                    sourceSize: root.directory
                                ? Qt.size(128, 128)
                                : Qt.size(root.thumbnailSourceEdge, root.thumbnailSourceEdge)
                    fillMode: root.directory ? Image.PreserveAspectFit : root.thumbnailFillMode
                    smooth: root.directory || !root.settingsController || root.settingsController.smoothDisplay
                    mipmap: root.directory || !root.settingsController || root.settingsController.smoothDisplay
                }
                Loader {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 5
                    active: !root.directory &&
                            ((root.isProfessionalFormat &&
                              (!root.settingsController || root.settingsController.showThumbnailFormatBadges)) ||
                             root.panoramaCandidate)
                    sourceComponent: Component {
                        Row {
                            spacing: 4
                            ThumbnailBadge {
                                objectName: "gridTypeBadge"
                                visible: root.isProfessionalFormat &&
                                         (!root.settingsController || root.settingsController.showThumbnailFormatBadges)
                                text: root.normalizedFileType
                                color: Theme.inspectionOverlayMuted
                                textColor: Theme.inspectionText
                                border.width: 1
                                border.color: Theme.inspectionOverlayBorder
                            }
                            PanoramaBadge {
                                visible: root.panoramaCandidate
                            }
                        }
                    }
                }
                // Clickable amber CTA pill loaded only when a headerless RAW/YUV needs parameters
                Loader {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 5
                    z: 3
                    active: !root.directory && root.rawParametersRequired
                    sourceComponent: Component {
                        Rectangle {
                            width: rawWarnLabel.implicitWidth + 12
                            height: 18
                            radius: 4
                            color: "#EBDF9F42"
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
                }
            }
            Text {
                id: gridName
                readonly property string renamePath: root.activePane ? root.path : ""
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
            Text {
                id: gridMetaText
                objectName: "gridTechnicalLabel"
                visible: root.displayMode !== 2
                anchors.left: gridName.left
                anchors.right: gridName.right
                anchors.top: gridName.bottom
                anchors.topMargin: 3
                height: 18
                text: {
                    if (root.directory) return qsTr("Folder")
                    if (root.rawParametersRequired) return qsTranslate("RawParameters", "Set image parameters")
                    const dimText = root.dimensions && root.dimensions.width > 0 && root.dimensions.height > 0
                        ? root.dimensions.width + "×" + root.dimensions.height : qsTr("Reading size…")
                    if (width >= 164) {
                        const depthText = root.bitDepth > 0 ? root.bitDepth + "b" : qsTr("Reading…")
                        return dimText + " · " + depthText + " · " + root.fileSizeText
                    }
                    return dimText + " · " + root.fileSizeText
                }
                elide: Text.ElideRight
                color: root.selected ? Theme.selectionMutedInk : Theme.mutedInk
                font.family: Theme.monoFont
                font.pixelSize: Theme.metadataFontSize
            }
        }
    }

    Component {
        id: listVisual
        Item {
            readonly property bool textTruncated: listName.truncated
            Rectangle {
                anchors.fill: parent
                color: root.selected ? (root.activePane ? Theme.accentHoverSurface : Theme.pressedSurface)
                                     : root.tileHovered ? Theme.softHover
                                     : root.macStyle && root.alternateRow ? Theme.paperWhite : "transparent"
                radius: root.detailsRowRadius
            }

            Row {
                anchors.fill: parent
                Item {
                    width: root.detailsColumns.nameWidth
                    height: parent.height
                    clip: true

                    Rectangle {
                        id: listOrdinalDot
                        visible: !root.directory && (root.selected || root.tileHovered)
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
                        sourceSize: Theme.iconSourceSize(22, 18, root.Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                    }
                    Image {
                        id: listPreview
                        objectName: "listImagePreview"
                        anchors.fill: listFileIcon
                        source: root.requestThumbnail && !root.directory ? root.thumbnailUrl : ""
                        visible: status === Image.Ready
                        asynchronous: true
                        cache: false
                        sourceSize: Qt.size(48, 48)
                        fillMode: Image.PreserveAspectFit
                        smooth: !root.settingsController || root.settingsController.smoothDisplay
                    }
                    Text {
                        id: listName
                        readonly property string renamePath: root.activePane ? root.path : ""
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

    // One-hand Compare Queue Toggle / Selection Ordinal Badge: instantiated only when hovered or selected.
    Loader {
        x: root.width - 30
        y: 10
        z: 5
        active: !root.detailsMode && !root.directory && (root.selected || root.tileHovered)
        sourceComponent: Component {
            Rectangle {
                width: 20
                height: 20
                radius: 10
                color: root.selected ? Theme.fileSelectionBadge : "#B8121216"
                border.width: root.selected ? 0 : 1
                border.color: "#70FFFFFF"
                scale: root.selected ? 1.0 : 0.92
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
        }
    }

    Loader {
        anchors.fill: parent
        active: root.directory
        sourceComponent: Component {
            FileDropArea {
                anchors.fill: parent
                controller: root.controller
                directory: root.path
            }
        }
    }

    DragHandler {
        id: tileDragHandler
        acceptedButtons: Qt.LeftButton
        target: null
        enabled: root.contentInteractionEnabled && root.path.length > 0 && !root.contextMenuVisible
        onActiveChanged: {
            if (!active) return
            if (!root.selected)
                root.selectionRequested(false, false);
            const edge = root.requestThumbnail && !root.directory ? (root.detailsMode ? 128 : 384) : 0
            root.controller.startFileDrag(root.path, Qt.size(edge, edge),
                                          Qt.point(Math.min(root.width / 2, 80), Math.min(root.height / 2, 60)))
        }
    }

    Component.onDestruction: root.hoverStateChanged(root, false)
}
