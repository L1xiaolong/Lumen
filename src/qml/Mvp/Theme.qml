pragma Singleton
import QtQuick

QtObject {
    property bool darkMode: false
    property string canvasBackgroundMode: "dark"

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
    readonly property color elevationHalo: darkMode ? "#24000000" : "#08000000"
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
    readonly property color dangerHover: darkMode ? "#E06363" : "#B4282D"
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
    readonly property color overlay: darkMode ? "#66000000" : "#2E000000"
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

    // Studio inspection chrome and floating HUD overlays stay dark and translucent.
    readonly property color studioToolbar: "#141417"
    readonly property color studioSurface: "#141417"
    readonly property color studioElevated: "#1C1C21"
    readonly property color studioHover: "#28282E"
    readonly property color studioPressed: "#303037"
    readonly property color studioActiveSurface: "#2D2D43"
    readonly property color studioActiveHover: "#383852"
    readonly property color studioBorder: "#1EFFFFFF"
    readonly property color studioToolbarBorder: "#18FFFFFF"
    readonly property color studioDivider: "#26262D"
    readonly property color studioInk: "#E6E6EB"
    readonly property color studioMutedInk: "#9E9EA8"
    readonly property color studioAccentText: "#B4BAFF"
    readonly property color inspectionOverlay: "#D4121216"
    readonly property color inspectionOverlayMuted: "#DF121216"
    readonly property color inspectionOverlayBorder: "#20FFFFFF"
    readonly property color inspectionText: "#F4F4F6"
    readonly property color inspectionMutedText: "#9E9EA8"
    readonly property color inspectionAccentText: "#B4BAFF"
    readonly property color dropHighlightOverlay: darkMode ? "#1E8E97FF" : "#144C58C0"
    readonly property color dropHighlightBorder: accent
    readonly property color focusRing: accent

    function slotAccent(index) {
        const colors = ["#5B6AE6", "#168F76", "#D97706", "#C84B93"]
        const idx = Number.isFinite(index) ? Math.max(0, Math.min(colors.length - 1, Math.floor(index))) : 0
        return colors[idx]
    }

    // Compact file-type badges used by image metadata rows.
    readonly property color encodedBadgeSurface: darkMode ? "#21263B" : "#ECEEFF"
    readonly property color encodedBadgeBorder: darkMode ? "#323A5C" : "#D3D7FB"
    readonly property color encodedBadgeText: darkMode ? "#A8B1FF" : "#4450B8"
    readonly property color yuvBadgeSurface: darkMode ? "#1D3633" : "#E5F5F2"
    readonly property color yuvBadgeBorder: darkMode ? "#305753" : "#B9DED7"
    readonly property color yuvBadgeText: darkMode ? "#7CE0CE" : "#136F63"
    readonly property color rawBadgeSurface: darkMode ? "#3D2D1B" : "#FFF2E0"
    readonly property color rawBadgeBorder: darkMode ? "#634829" : "#EDD0A8"
    readonly property color rawBadgeText: darkMode ? "#F2B96F" : "#9A5510"

    // Restrained neutral selection in sidebar & lists keeps accent special for CTAs.
    readonly property color sidebarActionInk: darkMode ? "#D4D4DC" : "#2E2E36"
    readonly property color explorerSelectionBg: darkMode ? "#20FFFFFF" : "#14000000"
    readonly property color explorerHoverBg: softHover
    readonly property color explorerIndentGuide: darkMode ? "#16FFFFFF" : "#10000000"
    readonly property string iconPrefix: darkMode ? "qrc:/icons/ui-dark/" : "qrc:/icons/ui/"
    readonly property real disabledOpacity: darkMode ? 0.48 : 0.38
    readonly property color sidebarSurface: shellSurface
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
    readonly property color activePaneHeader: darkMode ? "#1B1B21" : "#FAFAFC"
    readonly property color activePaneAccent: accent

    readonly property int unit: 4
    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 20
    readonly property int space6: 24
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
    readonly property string uiFont:
        typeof systemUiFontFamily !== "undefined" ? systemUiFontFamily : ""
    readonly property string monoFont:
        typeof systemFixedFontFamily !== "undefined" ? systemFixedFontFamily : ""
}
