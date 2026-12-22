pragma ComponentBehavior: Bound

import QtQuick
import MvpViewQml

// Shared drop-target highlight overlay used by workspace, pane, and sidebar DropAreas.
Rectangle {
    anchors.fill: parent
    anchors.margins: 4
    color: Theme.dropHighlightOverlay
    border.color: Theme.dropHighlightBorder
    border.width: 2
    radius: Theme.workspaceRadius - 2
}
