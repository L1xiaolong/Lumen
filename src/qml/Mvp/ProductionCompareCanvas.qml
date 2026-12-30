pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

ImageCanvas {
    id: root

    property var controller: null
    property var attachedController: null
    property var settingsController: null

    viewSynchronized: true
    pixelInspectionEnabled: controller ? controller.pixelValueVisible : false
    backgroundColor: Theme.canvasBackground
    smoothDisplay: !settingsController || settingsController.smoothDisplay === undefined
                   ? true : settingsController.smoothDisplay

    function attachIfNeeded() {
        if (controller && controller !== attachedController) {
            attachedController = controller
            controller.attachCanvas(root)
        }
    }
    onControllerChanged: attachIfNeeded()
    Component.onCompleted: attachIfNeeded()
}
