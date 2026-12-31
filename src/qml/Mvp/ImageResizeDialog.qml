pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

Dialog {
    id: root
    objectName: "imageResizeDialog"

    property var controller: null
    property list<string> sourcePaths: []
    readonly property bool batch: sourcePaths.length > 1
    readonly property bool dimensionsAvailable: batch || (sourceWidth > 0 && sourceHeight > 0)
    property bool percentageMode: false
    property bool keepAspectRatio: true
    property int sourceWidth: 0
    property int sourceHeight: 0
    property bool updatingFields: false
    property string errorText: ""
    property bool awaitingResize: false
    property string resultSummary: ""
    property string resultDetails: ""

    readonly property real targetW: percentageMode && !batch
        ? Math.max(1, Math.round(Number(widthField.text) * sourceWidth / 100)) : Number(widthField.text)
    readonly property real targetH: percentageMode && !batch
        ? Math.max(1, Math.round(Number(heightField.text) * sourceHeight / 100)) : Number(heightField.text)
    readonly property bool validTarget: dimensionsAvailable && widthField.acceptableInput &&
        heightField.acceptableInput && targetW <= 100000 && targetH <= 100000

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onTransformFinished(summary, errors) {
            if (!root.awaitingResize) return
            awaitingUnlockTimer.stop()
            root.awaitingResize = false
            if (errors.length === 0) {
                root.close()
            } else if (root.batch) {
                root.resultSummary = summary
                root.resultDetails = errors.join("\n")
                cancelButton.forceActiveFocus()
            } else {
                root.errorText = errors[0]
            }
        }
        function onTransformBusyChanged() {
            if (root.awaitingResize && root.controller && !root.controller.transformBusy)
                awaitingUnlockTimer.restart()
        }
    }
    Timer {
        id: awaitingUnlockTimer
        interval: 300
        onTriggered: {
            if (root.awaitingResize && (!root.controller || !root.controller.transformBusy)) {
                root.awaitingResize = false
                root.errorText = qsTr("Resize operation was interrupted. Please try again.")
            }
        }
    }
    Timer {
        id: resizeSafetyTimer
        interval: 60000
        running: root.awaitingResize
        onTriggered: {
            if (root.awaitingResize && (!root.controller || !root.controller.transformBusy)) {
                root.awaitingResize = false
                root.errorText = qsTr("Resize did not complete. Please try again.")
            }
        }
    }
    onClosed: {
        awaitingUnlockTimer.stop()
        awaitingResize = false
    }

    modal: true
    focus: true
    width: Math.min(430, parent ? parent.width - 48 : 430)
    height: contentLayout.implicitHeight + topPadding + bottomPadding
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: 20
    closePolicy: awaitingResize ? Popup.NoAutoClose : Popup.CloseOnEscape

    function openForSelection(sourceController) {
        if (!sourceController || !sourceController.canTransform || visible) return
        controller = sourceController
        sourcePaths = controller.selectedImagePaths()
        const size = batch ? Qt.size(0, 0) : controller.selectedImageSize
        sourceWidth = Number(size.width || 0)
        sourceHeight = Number(size.height || 0)
        percentageMode = batch
        keepAspectRatio = true
        awaitingResize = false
        errorText = ""
        resultSummary = ""
        resultDetails = ""
        updatingFields = true
        widthField.text = percentageMode ? "100" : (sourceWidth > 0 ? String(sourceWidth) : "")
        heightField.text = percentageMode ? "100" : (sourceHeight > 0 ? String(sourceHeight) : "")
        updatingFields = false
        open()
        widthField.forceActiveFocus()
        widthField.selectAll()
    }

    function setPercentageMode(percentage) {
        if (percentageMode === percentage)
            return
        percentageMode = percentage
        errorText = ""
        updatingFields = true
        if (percentage) {
            widthField.text = "100"
            heightField.text = "100"
        } else {
            widthField.text = batch ? "" : String(sourceWidth)
            heightField.text = batch ? "" : String(sourceHeight)
        }
        updatingFields = false
    }

    function updateLinkedField(changedWidth) {
        if (updatingFields || !keepAspectRatio || !dimensionsAvailable || (batch && !percentageMode))
            return
        updatingFields = true
        if (percentageMode) {
            if (changedWidth)
                heightField.text = widthField.text
            else
                widthField.text = heightField.text
        } else if (changedWidth) {
            const widthValue = Number(widthField.text)
            if (widthValue > 0)
                heightField.text = String(Math.max(1, Math.round(widthValue * sourceHeight / sourceWidth)))
        } else {
            const heightValue = Number(heightField.text)
            if (heightValue > 0)
                widthField.text = String(Math.max(1, Math.round(heightValue * sourceWidth / sourceHeight)))
        }
        updatingFields = false
    }

    function applyResize() {
        if (awaitingResize || resultSummary || !controller || !dimensionsAvailable)
            return
        if (!validTarget) return
        let targetWidth = Number(widthField.text)
        let targetHeight = Number(heightField.text)
        const minimum = percentageMode ? 0.01 : 1
        if (!Number.isFinite(targetWidth) || !Number.isFinite(targetHeight) ||
                targetWidth < minimum || targetHeight < minimum) {
            errorText = qsTr("Enter positive numeric values.")
            return
        }
        if (batch && percentageMode && (targetWidth > 1000 || targetHeight > 1000)) {
            errorText = qsTr("Enter a percentage between 0.01% and 1000%.")
            return
        }
        if (!batch && percentageMode) {
            targetWidth = Math.max(1, Math.round(sourceWidth * targetWidth / 100))
            targetHeight = Math.max(1, Math.round(sourceHeight * targetHeight / 100))
        }
        // Check the range before Qt converts the JavaScript numbers to C++ int.
        if (Math.round(targetWidth) > 100000 || Math.round(targetHeight) > 100000) {
            errorText = qsTranslate("FileOperations", "Enter dimensions between 1 and 100,000 pixels.")
            return
        }
        const error = batch ? controller.resizeImages(sourcePaths, targetWidth, targetHeight,
                                                      percentageMode, keepAspectRatio)
                            : controller.resizeSelected(Math.round(targetWidth), Math.round(targetHeight))
        if (error.length > 0) {
            errorText = error
            return
        }
        errorText = ""
        if (controller.transformBusy === true) awaitingResize = true
        else close()
    }

    Overlay.modal: Rectangle { color: Theme.overlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 220; easing.type: Easing.OutQuint }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.InCubic }
    }
    background: ElevatedSurface {}

    contentItem: ColumnLayout {
        id: contentLayout
        spacing: 12

        Text {
            Layout.fillWidth: true
            text: root.resultSummary || (root.batch ? qsTr("Resize %1 images").arg(root.sourcePaths.length)
                                                     : qsTr("Resize image"))
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.titleFontSize
            font.weight: Theme.emphasisFontWeight
        }
        SelectionPreview {
            Layout.fillWidth: true
            visible: root.visible && !root.resultSummary
            paths: root.sourcePaths
            detail: root.sourceWidth > 0 ? root.sourceWidth + " × " + root.sourceHeight + " px" : ""
        }

        // Segmented unit switch: the active segment is raised and accented.
        Item {
            id: unitSwitch
            objectName: "unitSwitch"
            Layout.fillWidth: true
            implicitHeight: 34
            visible: !root.resultSummary
            enabled: !root.awaitingResize

            Rectangle {
                anchors.fill: parent
                radius: 6
                color: Theme.softHover
                border.width: 1
                border.color: Theme.opticalGray
            }

            Button {
                id: pixelsSegment
                x: 2
                y: 2
                width: (parent.width - 6) / 2
                height: parent.height - 4
                text: qsTr("Pixels")
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                Accessible.checkable: true
                Accessible.checked: !root.percentageMode
                onClicked: root.setPercentageMode(false)
                background: Rectangle {
                    radius: 4
                    color: !root.percentageMode ? Theme.raisedSurface : "transparent"
                    border.width: pixelsSegment.visualFocus ? 2 : 0
                    border.color: Theme.probeBlue
                }
                contentItem: Text {
                    text: pixelsSegment.text
                    color: !root.percentageMode ? Theme.accent : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: !root.percentageMode ? Theme.emphasisFontWeight : Theme.bodyFontWeight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Button {
                id: percentSegment
                x: parent.width - width - 2
                y: 2
                width: (parent.width - 6) / 2
                height: parent.height - 4
                text: qsTr("Percent")
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                Accessible.checkable: true
                Accessible.checked: root.percentageMode
                onClicked: root.setPercentageMode(true)
                background: Rectangle {
                    radius: 4
                    color: root.percentageMode ? Theme.raisedSurface : "transparent"
                    border.width: percentSegment.visualFocus ? 2 : 0
                    border.color: Theme.probeBlue
                }
                contentItem: Text {
                    text: percentSegment.text
                    color: root.percentageMode ? Theme.accent : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: root.percentageMode ? Theme.emphasisFontWeight : Theme.bodyFontWeight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        GridLayout {
            Layout.fillWidth: true
            visible: !root.resultSummary
            enabled: !root.awaitingResize
            columns: 3
            columnSpacing: 8
            rowSpacing: 10

            Text {
                objectName: "resizeWidthLabel"
                Layout.row: 0
                Layout.column: 0
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Width")
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.metadataFontSize
            }
            IntValidator { id: pixelValidator; bottom: 1; top: 100000 }
            DoubleValidator {
                id: percentValidator
                locale: "C"
                bottom: 0.01
                top: 1000
                decimals: 2
                notation: DoubleValidator.StandardNotation
            }
            AppTextField {
                id: widthField
                Layout.row: 1
                Layout.column: 0
                rightPadding: 32
                Accessible.name: qsTr("Width")
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.percentageMode ? "%" : "px"
                    color: Theme.mutedInk
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                }
                objectName: "resizeWidthField"
                Layout.fillWidth: true
                placeholderText: root.batch && !root.percentageMode ? qsTr("Max width") : ""
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                validator: root.percentageMode ? percentValidator : pixelValidator
                onTextEdited: {
                    root.errorText = ""
                    root.updateLinkedField(true)
                }
                onAccepted: root.applyResize()
            }
            Text {
                objectName: "resizeHeightLabel"
                Layout.row: 0
                Layout.column: 2
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Height")
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.metadataFontSize
            }
            AppTextField {
                id: heightField
                Layout.row: 1
                Layout.column: 2
                rightPadding: 32
                Accessible.name: qsTr("Height")
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.percentageMode ? "%" : "px"
                    color: Theme.mutedInk
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                }
                objectName: "resizeHeightField"
                Layout.fillWidth: true
                placeholderText: root.batch && !root.percentageMode ? qsTr("Max height") : ""
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                validator: root.percentageMode ? percentValidator : pixelValidator
                onTextEdited: {
                    root.errorText = ""
                    root.updateLinkedField(false)
                }
                onAccepted: root.applyResize()
            }
            AppIconButton {
                objectName: "keepAspectCheckBox"
                Layout.row: 1
                Layout.column: 1
                checkable: true
                checked: root.keepAspectRatio
                iconSource: Theme.iconPrefix + (checked ? "link.svg" : "unlink.svg")
                toolTipText: qsTr("Keep aspect ratio")
                onToggled: {
                    root.keepAspectRatio = checked
                    if (checked) root.updateLinkedField(true)
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 6
            visible: !root.resultSummary
            enabled: !root.awaitingResize
            Repeater {
                model: root.batch ? ["25%", "50%", "75%"] : ["25%", "50%", "75%", "1920 px ↔", "1080 px ↕"]
                delegate: SettingsButton {
                    required property string modelData
                    required property int index
                    text: modelData
                    implicitWidth: labelWidth.advanceWidth(text) + 18
                    implicitHeight: 28
                    onClicked: {
                        root.errorText = ""
                        root.setPercentageMode(index < 3)
                        if (index < 3) {
                            widthField.text = heightField.text = String([25, 50, 75][index])
                        } else {
                            root.keepAspectRatio = true
                            if (index === 3) widthField.text = "1920"
                            else heightField.text = "1080"
                            root.updateLinkedField(index === 3)
                        }
                    }
                }
            }
            FontMetrics { id: labelWidth; font.family: Theme.uiFont; font.pixelSize: 13 }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: resizePreview.implicitHeight + 18
            visible: !root.resultSummary
            color: Theme.subtleSurface
            border.color: root.validTarget && !root.errorText ? Theme.borderSubtle : Theme.danger
            radius: 8
            Text {
                id: resizePreview
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 20
                text: root.errorText || (!root.validTarget
                    ? qsTr("Enter valid dimensions.")
                    : root.batch ? widthField.text + " × " + heightField.text + (root.percentageMode ? " %" : " px")
                    : root.sourceWidth + " × " + root.sourceHeight + "  →  " + root.targetW + " × " + root.targetH +
                      " px   (" + Math.round((root.targetW * root.targetH / (root.sourceWidth * root.sourceHeight) - 1) * 100) + "%)")
                color: root.validTarget && !root.errorText ? Theme.graphiteInk : Theme.danger
                font.family: Theme.monoFont
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
        }

        Text {
            Layout.fillWidth: true
            visible: !root.resultSummary
            text: root.batch && !root.percentageMode && root.keepAspectRatio
                  ? qsTr("Fit each image within these dimensions. Originals are updated in place (undoable).")
                  : qsTr("Interpolation: bicubic · Updates original in place (undoable)")
            color: Theme.mutedInk
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.family: Theme.uiFont
            font.pixelSize: Theme.metadataFontSize
        }

        ScrollView {
            visible: !!root.resultSummary
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(details.contentHeight + details.topPadding + details.bottomPadding, 192)
            contentWidth: availableWidth

            TextArea {
                id: details
                readOnly: true
                selectByMouse: true
                text: root.resultDetails
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                background: null
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            Layout.topMargin: 2
            spacing: 8
            BusyIndicator { visible: root.awaitingResize; running: visible; implicitWidth: 22; implicitHeight: 22 }
            SettingsButton {
                id: cancelButton
                text: root.resultSummary ? qsTr("Close") : qsTr("Cancel")
                enabled: !root.awaitingResize
                onClicked: root.close()
            }
            SettingsButton {
                objectName: "resizeAcceptButton"
                text: root.awaitingResize ? qsTr("Processing…") : qsTr("Resize")
                primary: true
                visible: !root.resultSummary
                enabled: !root.awaitingResize && root.validTarget
                onClicked: root.applyResize()
            }
        }
    }
}
