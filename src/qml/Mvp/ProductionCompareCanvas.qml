pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

ImageCanvas {
    id: root

    property var controller: null
    property var attachedController: null
    property var settingsController: null

    presentationMode: controller ? controller.presentationMode : 0
    compareAmount: controller ? controller.splitAmount : 0.5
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
    onCompareAmountChanged: {
        if (controller)
            controller.setSplitAmount(root.compareAmount)
    }
}
