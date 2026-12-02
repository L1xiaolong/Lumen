pragma Singleton
import QtQuick

QtObject {
    property bool darkMode: false
    property string canvasBackgroundMode: "dark"

    // Neutral Zinc-inspired surfaces keep image content visually dominant.
    readonly property color sensorWhite: darkMode ? "#111113" : "#FAFAFA"
    readonly property color paperWhite: darkMode ? "#18181B" : "#F4F4F5"
    readonly property color raisedSurface: darkMode ? "#1F1F23" : "#FFFFFF"
    readonly property color opticalGray: darkMode ? "#2C2C32" : "#E4E4E7"
    readonly property color borderSubtle: darkMode ? "#12FFFFFF" : "#0C000000"
    readonly property color borderStrong: darkMode ? "#20FFFFFF" : "#14000000"
    readonly property color elevationHalo: darkMode ? "#28000000" : "#0A000000"
    readonly property color softHover: darkMode ? "#27272B" : "#F0F0F2"
    readonly property color pressedSurface: darkMode ? "#303036" : "#E4E4E7"
    readonly property color graphiteInk: darkMode ? "#EDEDEF" : "#18181B"
    readonly property color mutedInk: darkMode ? "#8E8E98" : "#71717A"
    readonly property color faintInk: darkMode ? "#71717A" : "#A1A1AA"

    // Indigo is reserved for primary CTAs, active toggles, and selection marks.
    readonly property color accent: darkMode ? "#A5A5FF" : "#5B5BD6"
    readonly property color accentSurface: darkMode ? "#2B2B40" : "#EEEEFA"
    readonly property color accentHoverSurface: darkMode ? "#35354E" : "#E3E3F7"
    readonly property color selectionMutedInk: darkMode ? "#B7B7CC" : "#5B5B6E"
    readonly property color probeBlue: accent
    readonly property color exposureAmber: darkMode ? "#E0A357" : "#B87524"
    readonly property color danger: darkMode ? "#F17A7A" : "#E5484D"
    readonly property color dangerHover: darkMode ? "#E06363" : "#D9383D"
    readonly property color dangerSurface: darkMode ? "#432A2D" : "#FBEDED"
    readonly property color dangerBorder: darkMode ? "#724248" : "#E5BABA"
    readonly property color success: darkMode ? "#85C79C" : "#3E7452"
    readonly property color successSurface: darkMode ? "#243A2C" : "#EAF5EE"
    readonly property color successBorder: darkMode ? "#3E674C" : "#BCD9C6"
    readonly property color accentBorder: darkMode ? "#8585E8" : "#7777D8"
    readonly property color primaryButton: accent
    readonly property color primaryButtonHover: darkMode ? "#B5B5FF" : "#5050C6"
    readonly property color primaryButtonPressed: darkMode ? "#9292F0" : "#4444B5"
    readonly property color primaryButtonText: darkMode ? "#161626" : "#FFFFFF"
    readonly property color overlay: darkMode ? "#52000000" : "#29000000"
    readonly property color searchFieldSurface: darkMode ? "#202024" : "#FFFFFF"
    readonly property color searchFieldBorder: darkMode ? "#26FFFFFF" : "#18000000"
    readonly property color searchFieldHoverBorder: darkMode ? "#38FFFFFF" : "#28000000"
    readonly property color searchFieldFocusBorder: accent
    readonly property color canvasBackground:
        canvasBackgroundMode === "dark" ? "#141416"
        : canvasBackgroundMode === "black" ? "#000000"
        : canvasBackgroundMode === "white" ? "#FFFFFF"
        : "#7A7A7E"

    // Studio inspection chrome and floating HUD overlays stay dark and translucent.
    readonly property color studioToolbar: "#18181B"
    readonly property color studioToolbarBorder: "#1FFFFFFF"
    readonly property color studioDivider: "#26FFFFFF"
    readonly property color inspectionOverlay: "#CC141416"
    readonly property color inspectionOverlayMuted: "#D9141416"
    readonly property color inspectionOverlayBorder: "#29FFFFFF"
    readonly property color inspectionText: "#F4F4F6"
    readonly property color inspectionMutedText: "#A1A1AA"
    readonly property color inspectionAccentText: "#A5A5FF"

    // Compact file-type badges used by image metadata rows.
    readonly property color encodedBadgeSurface: darkMode ? "#22364D" : "#E8F1FC"
    readonly property color encodedBadgeBorder: darkMode ? "#36587A" : "#C5D9F1"
    readonly property color encodedBadgeText: darkMode ? "#A9CFF4" : "#315F91"
    readonly property color yuvBadgeSurface: darkMode ? "#203C39" : "#E5F5F2"
    readonly property color yuvBadgeBorder: darkMode ? "#35605B" : "#B9DED7"
    readonly property color yuvBadgeText: darkMode ? "#8BD6CA" : "#267266"
    readonly property color rawBadgeSurface: darkMode ? "#453320" : "#FFF1DE"
    readonly property color rawBadgeBorder: darkMode ? "#6D4F2D" : "#EDCFA4"
    readonly property color rawBadgeText: darkMode ? "#F3BE78" : "#955817"

    // Restrained neutral selection in sidebar & lists keeps accent special for CTAs.
    readonly property color explorerSelectionBg: darkMode ? "#27272A" : "#EBEBEF"
    readonly property color explorerHoverBg: softHover
    readonly property color explorerIndentGuide: darkMode ? "#2E2E34" : "#E4E4E7"
    readonly property string iconPrefix: darkMode ? "qrc:/icons/ui-dark/" : "qrc:/icons/ui/"
    readonly property real disabledOpacity: darkMode ? 0.50 : 0.38
    readonly property color sidebarSurface: darkMode ? "#18181B" : "#F5F5F6"
    readonly property int metadataFontSize: 11
    readonly property int bodyFontSize: 13
    readonly property int captionFontSize: 12
    readonly property int titleFontSize: 16
    readonly property int bodyFontWeight: Font.Normal
    readonly property int emphasisFontWeight: Font.Medium
    readonly property real descriptionLineHeight: 1.35

    // Distinct cues for file selection, keyboard focus, and the active pane.
    readonly property color thumbnailWell: darkMode ? "#1A1A1E" : "#EAEAEB"
    readonly property color fileSelectionSurface: accentSurface
    readonly property color fileSelectionBadge: accent
    readonly property color fileSelectionBorder: accentBorder
    readonly property color keyboardFocus: accent
    readonly property color activePaneHeader: darkMode ? "#1A1A20" : "#F6F6FA"
    readonly property color activePaneAccent: accent

    readonly property int unit: 4
    readonly property int toolbarHeight: 38
    readonly property int sidebarWidth: 260
    readonly property int radius: 6
    readonly property int popupRadius: 8
    readonly property int popupBorderWidth: 1
    readonly property int iconSize: 20
    readonly property int touchTarget: 32
    readonly property int fast: 120
    readonly property int normal: 180
    readonly property int motionFast: 110
    readonly property int motionNormal: 180
    readonly property int motionSlow: 240
    readonly property string uiFont:
        typeof systemUiFontFamily !== "undefined" ? systemUiFontFamily : ""
    readonly property string monoFont:
        typeof systemFixedFontFamily !== "undefined" ? systemFixedFontFamily : ""
}
