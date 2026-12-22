pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Popup {
    id: root
    objectName: "inlineRename"
    property var controller
    property string sourcePath
    property string failure: ""
    property int selectionEndIndex
    property Flickable trackedFlickable: null
    padding: 0
    width: 230
    height: input.implicitHeight
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Item {}
    function findParentFlickable(item) {
        let ancestor = item ? item.parent : null
        while (ancestor) {
            if (ancestor instanceof Flickable)
                return ancestor
            ancestor = ancestor.parent
        }
        return null
    }
    function commitOrClose() {
        if (!visible) return
        if (!controller || controller.selectionCount !== 1 ||
                controller.selectedPaths[0] !== sourcePath) {
            close()
            return
        }
        controller.renameSelectedTo(input.text)
        close()
    }
    function begin(pane, target, name, isFile) {
        controller = pane
        sourcePath = pane.selectedPaths[0]
        failure = ""
        trackedFlickable = findParentFlickable(target)
        input.text = name
        const dot = name.lastIndexOf(".")
        selectionEndIndex = isFile && dot > 0 ? dot : name.length
        const pt = target.mapToItem(parent, 0, 0)
        width = Math.min(parent.width - 12, Math.max(178, target.width))
        x = Math.max(6, Math.min(parent.width - width - 6, pt.x))
        y = Math.max(6, Math.min(parent.height - height - 6, pt.y + (target.height - height) / 2))
        open()
    }
    onOpened: {
        input.forceActiveFocus()
        input.select(0, selectionEndIndex)
    }
    onClosed: trackedFlickable = null
    Connections {
        target: root.trackedFlickable
        enabled: root.visible
        function onContentYChanged() { root.commitOrClose() }
        function onContentXChanged() { root.commitOrClose() }
    }
    contentItem: AppTextField {
        id: input
        objectName: "inlineRenameField"
        invalid: !!root.failure
        onTextEdited: root.failure = ""
        onAccepted: {
            if (!root.controller || root.controller.selectionCount !== 1 ||
                    root.controller.selectedPaths[0] !== root.sourcePath) {
                root.close()
                return
            }
            root.failure = root.controller.renameSelectedTo(text)
            if (!root.failure) root.close()
        }
        ToolTip.visible: root.visible && !!root.failure
        ToolTip.text: root.failure
    }
}
