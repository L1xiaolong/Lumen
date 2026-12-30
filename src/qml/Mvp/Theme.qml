pragma Singleton
pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

QtObject {
    property bool darkMode: AppRuntime.appSettings ? AppRuntime.appSettings.darkTheme : false
    property string canvasBackgroundMode: AppRuntime.appSettings
        ? AppRuntime.appSettings.canvasBackground : "dark"

    // Neutral Zinc-inspired flat surfaces (Linear / Notion / Codex layered aesthetic).
    readonly property color shellSurface: darkMode ? "#101012" : "#F5F5F7"
    readonly property color canvasSurface: darkMode ? "#161619" : "#FFFFFF"
    readonly property color subtleSurface: darkMode ? "#1B1B1F" : "#F7F7F9"
    readonly property color sensorWhite: canvasSurface
    readonly property color paperWhite: darkMode ? "#1B1B1F" : "#F5F5F7"
    readonly property color raisedSurface: darkMode ? "#1F1F24" : "#FFFFFF"
    readonly property color opticalGray: darkMode ? "#27272D" : "#E6E6EA"
    readonly property color borderSubtle: darkMode ? "#14FFFFFF" : "#12000000"
    readonly property color borderStrong: darkMode ? "#22FFFFFF" : "#1F000000"
    readonly property color shadowAmbient: darkMode ? "#66000000" : "#1F000000"
    readonly property color shadowContact: darkMode ? "#40000000" : "#14000000"
    readonly property color popupBorder: darkMode ? "#1FFFFFFF" : "#14000000"
    readonly property color softHover: darkMode ? "#14FFFFFF" : "#0B000000"
    readonly property color pressedSurface: darkMode ? "#1EFFFFFF" : "#14000000"
    readonly property color graphiteInk: darkMode ? "#EFEFF2" : "#18181B"
    readonly property color mutedInk: darkMode ? "#A0A0AC" : "#56565F"
    readonly property color faintInk: darkMode ? "#828290" : "#6B6B76"

    // Indigo is reserved for primary CTAs, active toggles, and selection marks.
    // Foreground accent stays WCAG AA on subtle/accent surfaces; solid fills stay AA with white text.
    readonly property color accent: darkMode ? "#8E97FF" : "#4C58C0"
    readonly property color accentSurface: darkMode ? "#282A44" : "#EEEEFB"
    readonly property color accentHoverSurface: darkMode ? "#323558" : "#E3E5F8"
    readonly property color selectionMutedInk: darkMode ? "#B9BCD4" : "#555870"
    readonly property color probeBlue: accent
    readonly property color paneSecondaryAccent: darkMode ? "#7CE0CE" : "#136F63"
    readonly property color paneSecondaryOnAccent: darkMode ? "#0B2420" : "#FFFFFF"
    readonly property color paneSecondarySurface: darkMode ? "#1F3936" : "#E5F5F2"
    readonly property color exposureAmber: darkMode ? "#E0A357" : "#B87524"
    readonly property color danger: darkMode ? "#F17A7A" : "#C42B30"
    readonly property color dangerButton: "#C93338"
    readonly property color dangerButtonHover: "#B4282D"
    readonly property color dangerButtonPressed: "#9B2025"
    readonly property color dangerSurface: darkMode ? "#432A2D" : "#FBEDED"
    readonly property color dangerBorder: darkMode ? "#724248" : "#E5BABA"
    readonly property color success: darkMode ? "#85C79C" : "#3E7452"
    readonly property color successSurface: darkMode ? "#243A2C" : "#EAF5EE"
    readonly property color successBorder: darkMode ? "#3E674C" : "#BCD9C6"
    readonly property color accentBorder: darkMode ? "#7F88FF" : "#5E6AD2"
    readonly property color primaryButton: darkMode ? "#525CE6" : "#5E6AD2"
    readonly property color primaryButtonHover: darkMode ? "#4751D6" : "#505CC4"
    readonly property color primaryButtonPressed: darkMode ? "#3D46C4" : "#444FB3"
    readonly property color primaryButtonText: "#FFFFFF"
    readonly property color overlay: darkMode ? "#80000000" : "#33101014"
    readonly property color searchFieldSurface: darkMode ? "#1B1B20" : "#FFFFFF"
    readonly property color searchFieldBorder: darkMode ? "#22FFFFFF" : "#16000000"
    readonly property color searchFieldHoverBorder: darkMode ? "#34FFFFFF" : "#26000000"
    readonly property color searchFieldFocusBorder: accent
    readonly property color dockSurface: darkMode ? "#EB1C1C21" : "#F5FFFFFF"
    readonly property color dockBorder: darkMode ? "#24FFFFFF" : "#1A000000"
    readonly property color canvasBackground:
        canvasBackgroundMode === "dark" ? "#0E0E11"
        : canvasBackgroundMode === "black" ? "#000000"
        : canvasBackgroundMode === "white" ? "#FFFFFF"
        : "#7A7A7E"

    // Inspection chrome and floating HUD overlays follow the active interface theme.
    readonly property bool canvasDark:
        canvasBackgroundMode === "dark" || canvasBackgroundMode === "black"
        || (canvasBackgroundMode === "neutral" && darkMode)
    readonly property color canvasDivider: canvasDark ? "#2EFFFFFF" : "#24000000"
    readonly property color studioToolbar: shellSurface
    readonly property color studioHover: softHover
    readonly property color studioPressed: pressedSurface
    readonly property color studioActiveSurface: accentSurface
    readonly property color studioActiveHover: accentHoverSurface
    readonly property color studioDivider: borderSubtle
    readonly property color studioInk: graphiteInk
    readonly property color studioAccentText: accent
    readonly property color inspectionOverlay: darkMode ? "#D4121216" : "#EBFFFFFF"
    readonly property color inspectionOverlayMuted: darkMode ? "#DF121216" : "#F2F5F5F7"
    readonly property color inspectionOverlayBorder: darkMode ? "#20FFFFFF" : "#1F000000"
    readonly property color inspectionHairline: darkMode ? "#44000000" : "#1A000000"
    readonly property color inspectionText: darkMode ? "#F4F4F6" : "#18181B"
    readonly property color inspectionMutedText: darkMode ? "#9E9EA8" : "#56565F"
    readonly property color inspectionAccentText: accent
    readonly property color dropHighlightOverlay: darkMode ? "#1E8E97FF" : "#144C58C0"
    readonly property color dropHighlightBorder: accent
    readonly property color focusRing: accent

    function slotAccent(index) {
        const colors = ["#5B6AE6", "#168F76", "#D97706", "#C84B93"]
        const idx = Number.isFinite(index) ? Math.max(0, Math.min(colors.length - 1, Math.floor(index))) : 0
        return colors[idx]
    }

    function iconSourceSize(logicalWidth, logicalHeight, dpr) {
        const scale = Math.max(1, (typeof dpr === "number" && isFinite(dpr) && dpr > 0) ? dpr : 1)
        const width = Math.max(1, Math.ceil((logicalWidth > 0 ? logicalWidth : iconSize) * scale))
        const height = Math.max(1, Math.ceil((logicalHeight > 0 ? logicalHeight : iconSize) * scale))
        return Qt.size(width, height)
    }

    // Compact file-type badges used by image metadata rows.
    readonly property color encodedBadgeSurface: darkMode ? "#21263B" : "#ECEEFF"
    readonly property color encodedBadgeText: darkMode ? "#A8B1FF" : "#4450B8"
    readonly property color yuvBadgeSurface: darkMode ? "#1D3633" : "#E5F5F2"
    readonly property color yuvBadgeText: darkMode ? "#7CE0CE" : "#136F63"
    readonly property color rawBadgeSurface: darkMode ? "#3D2D1B" : "#FFF2E0"
    readonly property color rawBadgeText: darkMode ? "#F2B96F" : "#9A5510"

    // Restrained neutral selection in sidebar & lists keeps accent special for CTAs.
    readonly property color sidebarActionInk: darkMode ? "#D4D4DC" : "#2E2E36"
    readonly property color explorerSelectionBg: darkMode ? "#20FFFFFF" : "#14000000"
    readonly property color explorerHoverBg: softHover
    readonly property color explorerIndentGuide: darkMode ? "#16FFFFFF" : "#10000000"
    readonly property string iconPrefix: darkMode ? "image://icons/dark/" : "qrc:/icons/ui/"
    readonly property real disabledOpacity: darkMode ? 0.48 : 0.38
    readonly property int metadataFontSize: 11
    readonly property int bodyFontSize: 13
    readonly property int captionFontSize: 12
    readonly property int titleFontSize: 15
    readonly property int bodyFontWeight: Font.Normal
    readonly property int emphasisFontWeight: Font.Medium
    readonly property real descriptionLineHeight: 1.35

    // Distinct cues for file selection, keyboard focus, and the active pane.
    readonly property color thumbnailWell: darkMode ? "#1C1C21" : "#EFEFF2"
    readonly property color fileSelectionSurface: accentSurface
    readonly property color fileSelectionBadge: primaryButton
    readonly property color fileSelectionBorder: accentBorder
    readonly property color keyboardFocus: accent

    readonly property int unit: 4
    readonly property int toolbarHeight: 44
    readonly property int sidebarWidth: 208
    readonly property int radiusSm: 4
    readonly property int radiusMd: 6
    readonly property int radiusLg: 10
    readonly property int radiusXl: 14
    readonly property int workspaceRadius: radiusLg
    readonly property int radius: radiusMd
    readonly property int popupRadius: radiusLg
    readonly property int popupBorderWidth: 1
    readonly property int iconSize: 20
    readonly property int touchTarget: 32
    readonly property int motionFast: 110
    readonly property int motionNormal: 180
    readonly property int motionSlow: 240
    readonly property int fast: motionFast
    readonly property int normal: motionNormal
    readonly property string uiFont: PlatformInfo.uiFontFamily
    readonly property string monoFont: PlatformInfo.fixedFontFamily
}
