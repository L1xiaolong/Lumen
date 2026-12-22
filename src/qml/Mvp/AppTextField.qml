pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

// Unified single-line text input used by dialogs. Mirrors the search-field
// tokens so every editable field in the app shares one visual style.
TextField {
    id: root
    property bool invalid: false

    selectByMouse: true
    hoverEnabled: true
    implicitHeight: 32
    leftPadding: 10
    rightPadding: 10
    opacity: enabled ? 1 : Theme.disabledOpacity
    verticalAlignment: TextInput.AlignVCenter
    color: Theme.graphiteInk
    selectionColor: Theme.primaryButton
    selectedTextColor: Theme.primaryButtonText
    placeholderTextColor: Theme.faintInk
    font.family: Theme.uiFont
    font.pixelSize: Theme.bodyFontSize

    background: Rectangle {
        radius: Theme.radiusMd
        color: Theme.searchFieldSurface
        border.width: 1
        Rectangle {
            visible: root.activeFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: parent.radius + 3
            color: "transparent"
            border.width: 3
            border.color: Qt.alpha(root.invalid ? Theme.danger : Theme.accent, 0.20)
        }
        border.color: root.invalid ? Theme.danger
                    : root.activeFocus ? Theme.searchFieldFocusBorder
                    : root.hovered ? Theme.searchFieldHoverBorder : Theme.searchFieldBorder
        Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
    }
}
