pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

ThumbnailBadge {
    objectName: "thumbnailPanoramaBadge"
    Accessible.name: qsTr("Possible 360° panorama")
    text: "360"
    color: Theme.inspectionOverlayMuted
    textColor: Theme.inspectionText
    border.width: 1
    border.color: Theme.inspectionOverlayBorder
}
