pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Rectangle {
    id: root
    objectName: "compareLumaHistogram_" + root.slot

    required property var controller
    property int slot: 0
    readonly property color plotFillColor: Theme.darkMode ? "#40E8ECEF" : "#2E18181B"
    readonly property color plotStrokeColor: Theme.darkMode ? "#E6F4F4F6" : "#D918181B"
    readonly property color gridColor: Theme.darkMode ? "#14FFFFFF" : "#12000000"
    readonly property bool themeDark: Theme.darkMode
    onThemeDarkChanged: refreshHistogram()
    readonly property var histogramData: {
        const rev = root.controller ? root.controller.histogramRevision : 0
        const paths = root.controller ? root.controller.paths : []
        void rev
        void paths
        return root.controller ? root.controller.histogram(root.slot) : ({})
    }
    readonly property bool isLoading: {
        const rev = root.controller ? root.controller.revision : 0
        void rev
        return histogramData.loading === true
            || (!!root.controller && root.controller.slotLoading(root.slot))
    }
    readonly property bool hasBins: {
        const channels = histogramData && histogramData.channels ? histogramData.channels : []
        return channels.length > 0 && channels[0] && channels[0].bins && channels[0].bins.length > 0
    }

    implicitWidth: 164
    implicitHeight: 58
    radius: 6
    color: Theme.inspectionOverlay
    border.width: 1
    border.color: Theme.inspectionOverlayBorder
    clip: true

    function refreshHistogram() {
        if (root.visible)
            graph.requestPaint()
    }
    onVisibleChanged: if (visible) graph.requestPaint()
    onHistogramDataChanged: refreshHistogram()

    function request() {
        if (root.controller)
            root.controller.requestHistogram(root.slot)
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onPathsChanged() {
            root.refreshHistogram()
        }
    }

    onSlotChanged: {
        refreshHistogram()
        if (visible && root.controller)
            request()
    }
    onWidthChanged: refreshHistogram()
    onHeightChanged: refreshHistogram()

    Text {
        anchors.centerIn: parent
        visible: !root.hasBins
        text: root.isLoading ? qsTr("Loading…") : "—"
        color: Theme.inspectionMutedText
        font.family: Theme.monoFont
        font.pixelSize: Theme.metadataFontSize
    }

    Canvas {
        id: graph
        anchors.fill: parent
        anchors.margins: 6
        antialiasing: true

        onPaint: {
            const context = getContext("2d")
            context.reset()

            // Subtle quarter gridlines for Studio scope readability
            context.strokeStyle = root.gridColor
            context.lineWidth = 1
            for (let q = 1; q <= 3; ++q) {
                const gx = Math.round(width * q / 4) + 0.5
                context.beginPath()
                context.moveTo(gx, 0)
                context.lineTo(gx, height)
                context.stroke()
            }

            const channels = root.histogramData.channels || []
            const channel = channels.length > 0 ? channels[0] : null
            if (!channel || !channel.bins || channel.bins.length === 0)
                return

            const samples = Math.max(2, Math.min(channel.bins.length, Math.floor(width)))
            const values = []
            let maximum = 0
            for (let point = 0; point < samples; ++point) {
                const start = Math.floor(point * channel.bins.length / samples)
                const end = Math.max(start + 1,
                                     Math.floor((point + 1) * channel.bins.length / samples))
                let count = 0
                for (let bin = start; bin < end; ++bin)
                    count += Number(channel.bins[bin])
                values.push(count)
                maximum = Math.max(maximum, count)
            }
            if (maximum <= 0)
                return

            const bottom = height - 1
            context.beginPath()
            context.moveTo(0, bottom)
            for (let point = 0; point < samples; ++point) {
                const x = point * width / (samples - 1)
                const y = bottom - (height - 4) * values[point] / maximum
                context.lineTo(x, y)
            }
            context.lineTo(width, bottom)
            context.closePath()
            context.fillStyle = root.plotFillColor
            context.fill()

            context.beginPath()
            for (let point = 0; point < samples; ++point) {
                const x = point * width / (samples - 1)
                const y = bottom - (height - 4) * values[point] / maximum
                if (point === 0) context.moveTo(x, y)
                else context.lineTo(x, y)
            }
            context.strokeStyle = root.plotStrokeColor
            context.lineWidth = 1.2
            context.stroke()
        }
    }
}
