pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtCore
import MvpViewQml

Rectangle {
    id: root
    objectName: "imagePropertiesContent"
    property var controller: null
    property string iconPrefix: Theme.iconPrefix
    property bool draggable: false
    property bool compactHeader: false
    property bool inspectionActive: true
    property int selectionCount: 1
    property int currentTab: 0
    property var scrollPositions: [0, 0, 0]
    property var expandedGroups: ({})
    property string displayedPath: controller ? controller.path : ""
    property string exportStatus: ""
    property bool exportStatusIsError: false
    readonly property bool hasItem: !!controller && controller.path.length > 0
    readonly property int effectiveTab: controller && controller.directory ? 0 : currentTab
    readonly property bool textSelectionActive: {
        const focusItem = root.Window.window ? root.Window.window.activeFocusItem : null
        const edit = focusItem as TextEdit
        if (edit && edit.readOnly) return true
        const input = focusItem as TextInput
        return !!input && input.readOnly
    }
    readonly property var groups: !hasItem ? [] : effectiveTab === 0
        ? controller.overviewGroups : effectiveTab === 2 ? controller.advancedGroups : []
    readonly property bool hasDetailedMetadata: hasItem && controller.advancedGroups.some(function(group) {
        return !!group.nativeMetadata
    })
    readonly property var exposurePills: {
        if (!hasItem || !controller || controller.directory || effectiveTab !== 0)
            return []
        const captureGroup = (controller.overviewGroups || []).find(function(g) { return g.id === "capture" })
        if (!captureGroup || !captureGroup.fields)
            return []
        const wanted = ["focal-length", "aperture", "exposure", "iso"]
        const pills = []
        for (let i = 0; i < wanted.length; ++i) {
            const field = captureGroup.fields.find(function(f) { return f.id === wanted[i] })
            if (field && String(field.value || "").trim().length > 0)
                pills.push({ id: field.id, label: field.label, value: String(field.value) })
        }
        return pills
    }
    signal closeRequested()
    signal headerDragStarted(point position)
    signal headerDragMoved(point position)
    color: Theme.canvasSurface
    clip: true

    function selectTab(index) {
        scrollPositions[effectiveTab] = scroll.contentY
        currentTab = index
        Qt.callLater(function() {
            body.forceLayout()
            scroll.contentY = Math.min(scrollPositions[effectiveTab] || 0,
                                       Math.max(0, scroll.contentHeight - scroll.height))
        })
    }

    // Opens the save dialog for the property export. The destination folder and
    // file name default to the image's folder and
    // "<file>_properties_<yyyymmddhhmm>"; the user can change both. The
    // native-channel histogram analysis starts now so its statistics are ready
    // by the time a destination is confirmed.
    function openExport() {
        if (!controller || !hasItem || controller.directory) return
        controller.requestHistogram(1)
        const targetUrl = controller.suggestedExportTargetUrl()
        let folder = controller.suggestedExportFolder()
        if (!folder || folder.toString().length === 0)
            folder = StandardPaths.writableLocation(StandardPaths.PicturesLocation)
        propertiesExportDialog.currentFolder = folder
        if (targetUrl && targetUrl.toString().length > 0) {
            propertiesExportDialog.selectedFile = targetUrl
        } else {
            const base = folder.toString().replace(/\/+$/, "")
            propertiesExportDialog.selectedFile = base + "/" + controller.suggestedExportFileName()
        }
        propertiesExportDialog.open()
    }

    function runExport(target) {
        if (!controller) return
        const result = controller.exportProperties(target)
        if (result && result.ok) {
            exportStatus = qsTr("Exported: %1").arg(result.path)
            exportStatusIsError = false
        } else {
            exportStatus = result && result.error ? result.error
                                                   : qsTr("Unable to write the export file.")
            exportStatusIsError = true
        }
        exportStatusTimer.restart()
    }

    onDisplayedPathChanged: {
        scrollPositions = [0, 0, 0]
        expandedGroups = ({})
        exportStatus = ""
        exportStatusIsError = false
        scroll.contentY = 0
    }

    InspectorHeader {
        id: header
        width: parent.width
        title: qsTr("Properties")
        fileName: root.hasItem ? root.controller.fileName : qsTr("No item selected")
        iconPrefix: root.iconPrefix
        draggable: root.draggable
        compactMode: root.compactHeader
        dragObjectName: "imagePropertiesDragHeader"
        closeObjectName: "closePropertiesButton"
        closeToolTip: qsTr("Close properties")
        onCloseRequested: root.closeRequested()
        onDragStarted: function(position) { root.headerDragStarted(position) }
        onDragMoved: function(position) { root.headerDragMoved(position) }
    }
    InspectorTabs {
        id: tabs
        objectName: "propertiesTabs"
        y: header.height
        width: parent.width
        visible: root.hasItem && !root.controller.directory
        labels: [qsTr("Overview"), qsTr("Histogram"), qsTr("Advanced")]
        currentIndex: root.currentTab
        tabObjectNamePrefix: "imagePropertiesTab-"
        onSelected: function(index) { root.selectTab(index) }
    }
    Flickable {
        id: scroll
        objectName: "imagePropertiesScroll"
        anchors.top: tabs.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        contentWidth: width
        contentHeight: body.implicitHeight + 32
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: AppScrollBar {}
        Column {
            id: body
            x: 12; y: 16
            width: scroll.width - 24
            spacing: 12
            Text {
                visible: !root.hasItem
                width: parent.width
                text: root.selectionCount > 1
                    ? qsTr("%1 items selected. Select one item to view its properties.").arg(root.selectionCount)
                    : qsTr("Select an item to view its properties.")
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 13
            }
            Text {
                visible: root.hasItem && (root.controller.loading || root.controller.metadataLoading)
                width: parent.width
                text: root.controller && root.controller.loading ? qsTr("Loading image…") : qsTr("Reading metadata…")
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
            Column {
                visible: root.hasItem && root.controller.errorText.length > 0
                width: parent.width
                spacing: 8
                Text {
                    width: parent.width
                    text: root.controller ? root.controller.errorText : ""
                    wrapMode: Text.WrapAnywhere
                    color: Theme.danger
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                }
                SettingsButton {
                    objectName: "retryPropertiesButton"
                    text: qsTr("Retry")
                    onClicked: root.controller.reload()
                }
            }
            SettingsButton {
                visible: root.hasItem && root.effectiveTab === 0 && root.controller.warnings.length > 0
                width: parent.width
                text: qsTr("Color or metadata warnings (%1)").arg(root.controller ? root.controller.warnings.length : 0)
                onClicked: root.selectTab(2)
            }
            Flow {
                id: exposureSummaryStrip
                objectName: "exposureSummaryStrip"
                visible: root.exposurePills.length > 0
                width: parent.width
                spacing: 6
                Repeater {
                    model: root.exposurePills
                    delegate: Rectangle {
                        id: exposurePill
                        required property var modelData
                        readonly property string formattedPillText:
                            modelData.id === "iso" && !String(modelData.value).toUpperCase().startsWith("ISO")
                            ? "ISO " + modelData.value : String(modelData.value)
                        width: pillRow.implicitWidth + 16
                        height: 26
                        radius: 6
                        color: Theme.subtleSurface
                        border.width: 1
                        border.color: Theme.borderSubtle
                        Accessible.name: (modelData.label ? modelData.label + ": " : "") + formattedPillText
                        HoverHandler { id: pillHover }
                        ToolTip.visible: pillHover.hovered && Boolean(modelData.label)
                        ToolTip.delay: 400
                        ToolTip.text: (modelData.label || "") + ": " + formattedPillText
                        Row {
                            id: pillRow
                            anchors.centerIn: parent
                            spacing: 5
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 6
                                height: 6
                                radius: 3
                                color: exposurePill.modelData.id === "aperture" ? Theme.accent
                                     : exposurePill.modelData.id === "exposure" ? Theme.encodedBadgeText
                                     : exposurePill.modelData.id === "iso" ? Theme.rawBadgeText
                                     : Theme.yuvBadgeText
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: exposurePill.formattedPillText
                                color: Theme.graphiteInk
                                font.family: Theme.monoFont
                                font.pixelSize: 11
                                font.weight: Theme.emphasisFontWeight
                            }
                        }
                    }
                }
            }
            Repeater {
                model: root.hasItem && root.effectiveTab === 2 ? root.controller.warnings : []
                delegate: Rectangle {
                    required property string modelData
                    width: body.width
                    height: warning.implicitHeight + 24
                    radius: Theme.radius
                    color: Theme.dangerSurface
                    border.color: Theme.dangerBorder
                    Text {
                        id: warning
                        x: 12; y: 12
                        width: parent.width - 24
                        text: parent.modelData
                        textFormat: Text.PlainText
                        wrapMode: Text.WrapAnywhere
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        color: Theme.danger
                    }
                }
            }
            Repeater {
                model: root.groups || []
                delegate: Column {
                    id: group
                    required property var modelData
                    objectName: "propertyGroup-" + modelData.id
                    readonly property bool expandable: !!modelData.collapsed
                    readonly property bool expanded: !expandable || !!root.expandedGroups[modelData.id]
                    width: body.width
                    spacing: 8
                    Text {
                        visible: !group.expandable
                        width: parent.width
                        text: group.modelData.title
                        color: Theme.mutedInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Theme.emphasisFontWeight
                        wrapMode: Text.Wrap
                    }
                    SettingsButton {
                        visible: group.expandable
                        width: parent.width
                        text: group.expanded ? qsTr("Hide %1 (%2)").arg(group.modelData.title).arg(group.modelData.fields.length)
                                             : qsTr("Show %1 (%2)").arg(group.modelData.title).arg(group.modelData.fields.length)
                        onClicked: {
                            const next = Object.assign({}, root.expandedGroups)
                            next[group.modelData.id] = !group.expanded
                            root.expandedGroups = next
                        }
                    }
                    Loader {
                        width: parent.width
                        active: group.expanded
                        visible: active
                        sourceComponent: Rectangle {
                            implicitHeight: fields.implicitHeight
                            radius: 7
                            color: Theme.subtleSurface
                            border.width: 1
                            border.color: Theme.borderSubtle
                            PropertyFieldList {
                                id: fields
                                width: parent.width
                                fields: group.modelData.fields
                            }
                        }
                    }
                }
            }
            SettingsButton {
                objectName: "exportPropertiesButton"
                width: parent.width
                visible: root.hasItem && !root.controller.directory && root.groups.length > 0
                enabled: !root.controller || (!root.controller.loading && !root.controller.metadataLoading)
                text: qsTr("Export…")
                onClicked: root.openExport()
            }
            Text {
                objectName: "exportPropertiesStatus"
                visible: root.exportStatus.length > 0
                width: parent.width
                text: root.exportStatus
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                color: root.exportStatusIsError ? Theme.danger : Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
            SettingsButton {
                visible: root.effectiveTab === 0 && root.hasDetailedMetadata
                width: parent.width
                text: qsTr("Detailed metadata")
                onClicked: root.selectTab(2)
            }
            Text {
                visible: root.hasItem && root.effectiveTab === 0 && !root.controller.directory
                    && !root.controller.loading && !root.controller.metadataLoading
                    && !root.hasDetailedMetadata
                    && root.controller.errorText.length === 0
                    && !root.groups.some(function(g) { return g.id === "capture" || g.id === "description" })
                width: parent.width
                text: qsTr("No capture or descriptive metadata is available.")
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
            PropertiesHistogram {
                width: parent.width
                visible: root.hasItem && root.effectiveTab === 1
                height: visible ? implicitHeight : 0
                active: visible && root.inspectionActive
                controller: root.controller
            }

        }
    }
    NativeFileDialog {
        id: propertiesExportDialog
        objectName: "propertiesExportDialog"
        title: qsTr("Export properties")
        mode: NativeFileDialog.SaveFile
        nameFilters: [qsTr("Text files (*.txt)")]
        defaultSuffix: "txt"
        onAccepted: root.runExport(selectedFile)
    }
    Timer {
        id: exportStatusTimer
        interval: 6000
        onTriggered: {
            root.exportStatus = ""
            root.exportStatusIsError = false
        }
    }
}
