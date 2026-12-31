pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Item {
    id: root
    objectName: "propertiesHistogram"
    property var controller: null
    property bool active: false
    property int selectedChannel: 0
    property bool logScale: false
    property real hoverFraction: -1
    property string observedPath: controller ? controller.path : ""
    property var histogramData: {
        const revision = controller ? controller.histogramRevision : 0
        return controller ? controller.histogram(1) : ({})
    }
    readonly property var channels: histogramData.channels || []
    readonly property var selectedChannelData: selectedChannel >= 0 && selectedChannel < channels.length
        ? channels[selectedChannel] : null
    readonly property string pendingLabel: qsTr("Analyzing…")
    readonly property string unavailableLabel: qsTr("Histogram unavailable")
    readonly property string summaryText: histogramData.summary ? String(histogramData.summary) : ""
    readonly property string unavailableDetail: histogramData.message ? String(histogramData.message) : unavailableLabel
    readonly property int plotLeft: 10
    readonly property int plotTop: 8
    readonly property int plotRight: Math.max(plotLeft + 2, graph.width - 10)
    readonly property int plotBottom: Math.max(plotTop + 2, graph.height - 20)
    readonly property var sampledBins: {
        const channel = selectedChannelData
        const plotWidth = Math.floor(plotRight - plotLeft)
        if (!channel || !channel.bins || channel.bins.length < 2 || plotWidth < 2)
            return ({ values: [], maximum: 0 })
        const samples = Math.max(2, Math.min(channel.bins.length, plotWidth))
        const values = []
        let maximum = 0
        for (let point = 0; point < samples; ++point) {
            const start = Math.floor(point * channel.bins.length / samples)
            const end = Math.max(start + 1, Math.floor((point + 1) * channel.bins.length / samples))
            let count = 0
            for (let bin = start; bin < end; ++bin)
                count += Number(channel.bins[bin])
            values.push(count)
            if (count > maximum) maximum = count
        }
        return ({ values: values, maximum: maximum })
    }
    readonly property string hoverReadoutText: {
        if (hoverFraction < 0 || hoverFraction > 1 || !selectedChannelData)
            return ""
        const vals = sampledBins.values
        if (!vals || vals.length === 0)
            return ""
        const minimum = Number(selectedChannelData.axisMinimum ?? 0)
        const maximumValue = Number(selectedChannelData.axisMaximum ?? histogramData.maximumValue ?? 255)
        const sampleIndex = Math.max(0, Math.min(vals.length - 1, Math.round(hoverFraction * (vals.length - 1))))
        const sampleValue = minimum * (1 - hoverFraction) + maximumValue * hoverFraction
        return formatAxisValue(sampleValue) + " · " + vals[sampleIndex]
    }
    readonly property var statistics: !selectedChannelData ? [] : [
        { id: "histogram-mean", label: qsTr("Mean"), value: formatStatistic(selectedChannelData.mean, 2), mono: true },
        { id: "histogram-variance", label: qsTr("Variance"), value: formatStatistic(selectedChannelData.variance, 2), mono: true },
        { id: "histogram-min", label: qsTr("Min"), value: formatStatistic(selectedChannelData.min, 0), mono: true },
        { id: "histogram-max", label: qsTr("Max"), value: formatStatistic(selectedChannelData.max, 0), mono: true },
        { id: "histogram-median", label: qsTr("Median"), value: formatStatistic(selectedChannelData.median, 1), mono: true }
    ]
    function repaintIfVisible() {
        if (root.visible)
            graph.requestPaint()
    }
    onVisibleChanged: if (visible) graph.requestPaint()
    onPendingLabelChanged: repaintIfVisible()
    onUnavailableDetailChanged: repaintIfVisible()
    onSelectedChannelChanged: repaintIfVisible()
    onLogScaleChanged: repaintIfVisible()
    onSampledBinsChanged: repaintIfVisible()
    implicitHeight: layout.implicitHeight
    function channelName(channel) { return channel.name || "" }
    function formatStatistic(value, decimals) {
        const number = Number(value)
        if (!histogramData.floatingPoint) return number.toFixed(decimals)
        return Number.isInteger(number) ? String(number) : String(Number(number.toPrecision(6)))
    }
    function formatAxisValue(value) {
        if (!histogramData.floatingPoint) return String(Math.round(value))
        if (Math.abs(value) >= 10000 || (value !== 0 && Math.abs(value) < 0.001))
            return value.toExponential(1)
        return String(Number(value.toPrecision(4)))
    }
    function requestHistogram() {
        if (active && controller && controller.path.length > 0) controller.requestHistogram(1)
    }
    onActiveChanged: requestHistogram()
    onObservedPathChanged: { selectedChannel = 0; hoverFraction = -1; requestHistogram() }
    onChannelsChanged: if (selectedChannel >= channels.length) selectedChannel = 0
    onHistogramDataChanged: repaintIfVisible()
    Connections {
        target: Theme
        function onDarkModeChanged() { root.repaintIfVisible() }
    }
    Component.onCompleted: requestHistogram()

    Column {
        id: layout
        width: parent.width
        spacing: 12
        Item {
            width: parent.width
            height: 32
            Text {
                id: channelLabel
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Channel")
                font.family: Theme.uiFont
                font.pixelSize: 12
                color: Theme.mutedInk
            }
            SettingsComboBox {
                id: channelSelector
                objectName: "histogramChannelSelector"
                anchors.left: channelLabel.right
                anchors.leftMargin: 12
                anchors.right: logScaleButton.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                model: root.channels.map(function(channel) { return root.channelName(channel) })
                selectedIndex: root.channels.length > 0 ? root.selectedChannel : -1
                enabled: root.histogramData.valid === true && root.channels.length > 0
                Accessible.name: channelLabel.text
                onActivated: function(index) { root.selectedChannel = index }
            }
            SettingsButton {
                id: logScaleButton
                objectName: "histogramLogScaleButton"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: root.logScale ? qsTr("Log") : qsTr("Linear")
                Accessible.checkable: true
                Accessible.checked: root.logScale
                enabled: root.histogramData.valid === true && root.channels.length > 0
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Toggle logarithmic histogram scale")
                onClicked: root.logScale = !root.logScale
            }
        }
        Rectangle {
            width: parent.width
            height: 190
            radius: Theme.radius
            color: Theme.raisedSurface
            border.color: Theme.opticalGray
            clip: true
            Canvas {
                id: graph
                objectName: "propertiesHistogramGraph"
                anchors.fill: parent
                anchors.margins: 8
                antialiasing: true

                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const context = getContext("2d")
                    context.reset()
                    const left = root.plotLeft
                    const top = root.plotTop
                    const right = root.plotRight
                    const bottom = root.plotBottom

                    context.strokeStyle = Theme.borderSubtle
                    context.lineWidth = 1
                    for (let division = 0; division <= 4; ++division) {
                        const y = top + (bottom - top) * division / 4
                        context.beginPath()
                        context.moveTo(left, Math.round(y) + 0.5)
                        context.lineTo(right, Math.round(y) + 0.5)
                        context.stroke()
                    }
                    context.fillStyle = Theme.mutedInk
                    context.font = "10px \"" + (Theme.monoFont || Theme.uiFont || "monospace") + "\""
                    const minimum = Number(root.selectedChannelData?.axisMinimum ?? 0)
                    const maximumValue = Number(root.selectedChannelData?.axisMaximum ?? root.histogramData.maximumValue ?? 255)
                    for (let tick = 0; tick <= 4; ++tick) {
                        const fraction = tick / 4
                        const x = left + (right - left) * fraction
                        context.textAlign = tick === 0 ? "left" : (tick === 4 ? "right" : "center")
                        context.fillText(root.formatAxisValue(minimum * (1 - fraction) + maximumValue * fraction),
                                         x, height - 4)
                    }

                    if (root.histogramData.loading === true) {
                        context.fillStyle = Theme.mutedInk
                        context.textAlign = "center"
                        context.font = "12px \"" + (Theme.uiFont || "sans-serif") + "\""
                        context.fillText(root.pendingLabel, (left + right) / 2, (top + bottom) / 2)
                        return
                    }
                    const channel = root.selectedChannelData
                    const values = root.sampledBins.values
                    const maximum = root.sampledBins.maximum
                    if (!channel || !values || values.length < 2 || maximum <= 0) {
                        context.fillStyle = Theme.mutedInk
                        context.textAlign = "center"
                        context.font = "12px \"" + (Theme.uiFont || "sans-serif") + "\""
                        context.fillText(root.unavailableDetail,
                                         (left + right) / 2, (top + bottom) / 2)
                        return
                    }
                    const samples = values.length
                    const rawColor = channel.color || Theme.mutedInk
                    const strokeColor = (Theme.darkMode && String(rawColor).toLowerCase() === "#52616b")
                                        ? "#B8C0CC" : rawColor
                    const parsed = Qt.color(strokeColor)
                    const fillColor = Qt.rgba(parsed.r, parsed.g, parsed.b, Theme.darkMode ? 0.36 : 0.32)

                    context.beginPath()
                    context.moveTo(left, bottom)
                    const logDenom = root.logScale ? Math.log(1 + maximum) : 1
                    for (let point = 0; point < samples; ++point) {
                        const x = left + point * (right - left) / (samples - 1)
                        const ratio = root.logScale
                            ? (logDenom > 0 ? Math.log(1 + values[point]) / logDenom : 0)
                            : (values[point] / maximum)
                        const y = bottom - (bottom - top) * ratio
                        context.lineTo(x, y)
                    }
                    context.lineTo(right, bottom)
                    context.closePath()
                    context.fillStyle = fillColor
                    context.fill()

                    context.beginPath()
                    for (let point = 0; point < samples; ++point) {
                        const x = left + point * (right - left) / (samples - 1)
                        const ratio = root.logScale
                            ? (logDenom > 0 ? Math.log(1 + values[point]) / logDenom : 0)
                            : (values[point] / maximum)
                        const y = bottom - (bottom - top) * ratio
                        if (point === 0) context.moveTo(x, y)
                        else context.lineTo(x, y)
                    }
                    context.strokeStyle = strokeColor
                    context.lineWidth = 1.5
                    context.stroke()
                }
            }
            Rectangle {
                id: hoverHairline
                visible: root.hoverFraction >= 0 && root.hoverFraction <= 1 && root.hoverReadoutText.length > 0
                x: Math.round(graph.x + root.plotLeft + root.hoverFraction * (root.plotRight - root.plotLeft))
                y: graph.y + root.plotTop
                width: 1
                height: Math.max(0, root.plotBottom - root.plotTop)
                color: Theme.accent
                z: 2
            }
            Rectangle {
                id: hoverReadoutPill
                visible: hoverHairline.visible
                x: root.hoverFraction > 0.6
                   ? graph.x + root.plotLeft + 8
                   : graph.x + root.plotRight - width - 8
                anchors.top: graph.top
                anchors.topMargin: 6
                width: hoverReadoutLabel.implicitWidth + 12
                height: 20
                radius: 5
                color: Theme.inspectionOverlay
                border.width: 1
                border.color: Theme.inspectionOverlayBorder
                z: 3
                Text {
                    id: hoverReadoutLabel
                    anchors.centerIn: parent
                    text: root.hoverReadoutText
                    color: Theme.inspectionText
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                    font.weight: Font.Medium
                }
            }
            MouseArea {
                anchors.fill: graph
                hoverEnabled: true
                acceptedButtons: Qt.NoButton
                onPositionChanged: function(mouse) {
                    const left = root.plotLeft
                    const right = root.plotRight
                    if (right > left && mouse.x >= left && mouse.x <= right)
                        root.hoverFraction = (mouse.x - left) / (right - left)
                    else
                        root.hoverFraction = -1
                }
                onExited: root.hoverFraction = -1
            }
        }
        Text {
            visible: root.summaryText.length > 0
            width: parent.width
            text: root.summaryText
            wrapMode: Text.Wrap
            color: Theme.mutedInk
            font.family: Theme.monoFont
            font.pixelSize: 10
        }
        Rectangle {
            width: parent.width
            height: visible ? statisticsFields.implicitHeight : 0
            visible: root.statistics.length > 0
            radius: Theme.radius
            color: Theme.raisedSurface
            border.color: Theme.opticalGray
            PropertyFieldList {
                id: statisticsFields
                objectName: "histogramStatistics"
                width: parent.width
                fields: root.statistics
            }
        }
    }
}
