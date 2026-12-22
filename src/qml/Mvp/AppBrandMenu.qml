pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml
import "."

// Linear / Codex-style brand application menu opened from the '[Logo] Lumen ⌄' trigger.
AppMenu {
    id: root
    property var settingsController: null
    readonly property bool updateAvailable:
        !!settingsController && ["available", "downloaded", "ready"].indexOf(settingsController.updateState) >= 0

    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()

    AppMenuItem {
        objectName: "brandMenuAboutAction"
        text: qsTr("About Lumen")
        onTriggered: root.aboutRequested()
    }
    AppMenuItem {
        objectName: "brandMenuShortcutsAction"
        text: qsTr("Keyboard shortcuts")
        onTriggered: root.settingsRequested(2)
    }
    AppMenuItem {
        objectName: "brandMenuUpdatesAction"
        text: root.updateAvailable ? qsTr("Update available…") : qsTr("Check for updates…")
        onTriggered: root.checkForUpdatesRequested()
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "brandMenuSettingsAction"
        text: qsTr("Settings…")
        shortcutText: {
            if (!root.settingsController)
                return PlatformInfo.shortcut("⌘,", "Ctrl+,")
            const rev = root.settingsController.shortcutsRevision
            void rev
            const sequence = root.settingsController.shortcutFor("settings")
            return sequence ? root.settingsController.nativeShortcutText(sequence) : ""
        }
        onTriggered: root.settingsRequested(0)
    }
    AppMenuItem {
        objectName: "brandMenuDiagnosticsAction"
        text: qsTr("Logs & diagnostics…")
        onTriggered: root.settingsRequested(3)
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "brandMenuGitHubAction"
        text: qsTr("GitHub ↗")
        enabled: !!root.settingsController
        onTriggered: if (root.settingsController) root.settingsController.openRepository()
    }
}
