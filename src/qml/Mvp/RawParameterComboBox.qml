pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

SettingsComboBox {
    font.family: Theme.uiFont
    font.pixelSize: 12
    height: 32
    onVisibleChanged: if (!visible) popup.close()
}
