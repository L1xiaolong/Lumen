set_source_files_properties(Mvp/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_policy(SET QTP0004 NEW)

qt_add_executable(LumenQml
    main.cpp
    launch_intent.cpp
    launch_intent.h
    standalone_viewer.cpp
    standalone_viewer.h
    image_clipboard.cpp
    image_clipboard.h
    window_chrome_controller.h
    window_chrome_controller.cpp
    workspace_services.h
    workspace_services.cpp
    app_settings.h
    app_settings.cpp
    file_catalog_bus.h
    browse_controller.h
    browse_controller.cpp
    browse_workspace_controller.h
    browse_workspace_controller.cpp
    thumbnail_image_provider.h
    accounted_texture_factory.h
    thumbnail_image_provider.cpp
    icon_image_provider.h
    icon_image_provider.cpp
    qml_image_canvas.h
    qml_image_canvas.cpp
    png_viewport_item.h
    png_viewport_item.cpp
    raster_viewport.h
    raster_viewport.cpp
    panorama_canvas.h
    panorama_canvas.cpp
    compare_controller.h
    compare_controller.cpp
    image_properties_controller.h
    image_properties_controller.cpp
    properties_export.h
    properties_export.cpp
    full_screen_controller.h
    full_screen_controller.cpp
    raw_parameters_controller.h
    raw_parameters_controller.cpp
)
if(WIN32)
    target_sources(LumenQml PRIVATE windows_launch_bridge.cpp windows_launch_bridge.h
        windows_startup_preview.cpp windows_startup_preview.h)
    target_link_libraries(LumenQml PRIVATE comctl32 advapi32 user32 shell32 gdi32 dwmapi wintrust crypt32)
    # Keep the MinGW COFF symbol table out of the file launched by Explorer.
    # Preserve the matching symbols next to the development binary for GDB.
    string(TOLOWER "${CMAKE_BUILD_TYPE}" lumen_build_type)
    if(MINGW AND lumen_build_type STREQUAL "release" AND CMAKE_OBJCOPY AND CMAKE_STRIP)
        add_custom_command(TARGET LumenQml POST_BUILD
            COMMAND "${CMAKE_OBJCOPY}" --only-keep-debug "$<TARGET_FILE:LumenQml>" "$<TARGET_FILE:LumenQml>.debug"
            COMMAND "${CMAKE_STRIP}" -s "$<TARGET_FILE:LumenQml>"
            COMMAND "${CMAKE_OBJCOPY}" "--add-gnu-debuglink=$<TARGET_FILE:LumenQml>.debug" "$<TARGET_FILE:LumenQml>"
            VERBATIM)
    endif()
elseif(UNIX AND NOT APPLE)
    target_sources(LumenQml PRIVATE linux_launch_bridge.cpp linux_launch_bridge.h)
endif()

qt_add_qml_module(LumenQml
    URI MvpViewQml
    VERSION 1.0
    SOURCES
        file_shortcuts.h
        native_file_dialog_qml.h
        native_file_dialog_qml.cpp
        platform_info.h
        window_trash_shortcut.h
    QML_FILES
        Main.qml
        ViewerWindow.qml
        StandaloneViewerControls.qml
        Mvp/Theme.qml
        Mvp/ShortcutContext.qml
        Mvp/SettingsButton.qml
        Mvp/SettingsToggle.qml
        Mvp/SettingsRow.qml
        Mvp/SettingsHeading.qml
        Mvp/SettingsNotice.qml
        Mvp/SettingsComboBox.qml
        Mvp/SettingsCard.qml
        Mvp/DiagnosticsPage.qml
        Mvp/AppIconButton.qml
        Mvp/AppTextField.qml
        Mvp/AppCheckBox.qml
        Mvp/AppScrollBar.qml
        Mvp/AppProgressBar.qml
        Mvp/AppTextInputDialog.qml
        Mvp/ElevatedSurface.qml
        Mvp/SelectionPreview.qml
        Mvp/ShortcutKeycaps.qml
        Mvp/AppConfirmDialog.qml
        Mvp/AboutDialog.qml
        Mvp/AppBrandMenu.qml
        Mvp/UpdateDialog.qml
        Mvp/AppMenu.qml
        Mvp/AppMenuItem.qml
        Mvp/AppMenuSeparator.qml
        Mvp/ItemContextMenu.qml
        Mvp/SortMenu.qml
        Mvp/BrowserPane.qml
        Mvp/PaneHeader.qml
        Mvp/CompareStagingDock.qml
        Mvp/CompareLumaHistogram.qml
        Mvp/BatchRenameDialog.qml
        Mvp/InlineRename.qml
        Mvp/OrganizeDialog.qml
        Mvp/TransferStatus.qml
        Mvp/FileDropArea.qml
        Mvp/FolderNavigator.qml
        Mvp/InspectorHeader.qml
        Mvp/InspectorTabs.qml
        Mvp/ImagePropertiesContent.qml
        Mvp/ImagePropertiesPanel.qml
        Mvp/ImagePropertiesDialog.qml
        Mvp/ImageOperationsMenu.qml
        Mvp/ImageReadout.qml
        Mvp/ImageResizeDialog.qml
        Mvp/ImageExportDialog.qml
        Mvp/PropertiesHistogram.qml
        Mvp/PropertyFieldList.qml
        Mvp/RawNumberField.qml
        Mvp/RawParameterComboBox.qml
        Mvp/RawParameterRow.qml
        Mvp/RawParametersContent.qml
        Mvp/RawParametersPanel.qml
        Mvp/RawParametersDialog.qml
        Mvp/ProductionCompareCanvas.qml
        Mvp/ProductionFullScreenCanvas.qml
        Mvp/ProductionPanoramaCanvas.qml
        Mvp/TopToolbar.ui.qml
        Mvp/WorkspaceViewControls.qml
        Mvp/WindowCaptionButtons.qml
        Mvp/ApplicationNotices.qml
        Mvp/ThumbnailViewport.qml
        Mvp/NavigationThumbnail.qml
        Mvp/ViewportMinimap.qml
        Mvp/FileToolTip.qml
        Mvp/ThumbnailTile.qml
        Mvp/ThumbnailBadge.qml
        Mvp/PanoramaBadge.qml
        Pages/BrowsePage.qml
        Pages/ComparePage.qml
        Pages/FullScreenPage.qml
)

qt_add_translations(LumenQml
    IMMEDIATE_CALL
    SOURCE_TARGETS
        LumenQml
        mvpview_diagnostics
        mvpview_io
        lumen_codec_libraw
        lumen_codec_jxl_exr
        lumen_metadata_exiv2
        lumen_color_lcms2
    TS_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/i18n/lumen_zh_CN.ts"
    RESOURCE_PREFIX "/i18n"
)

set(_mvpview_qml_icons
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/caption-minimize.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/caption-maximize.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/caption-restore.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/caption-close.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/caption-close-white.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/back.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/forward.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/up.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/down.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/zoom-in.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/zoom-out.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/panorama.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/chevron-down.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder-new.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder-open.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder-move.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder-copy.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/folder-pane-plus.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/windows-folder.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/macos-folder.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/close.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/search.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/sort.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/copy.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/duplicate.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/file-text.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/cut.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/rename.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/trash.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/save.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/keyboard.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/link.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/pin.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/unlink.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/compare.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/cover.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/grid.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/list.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/gallery.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/thumbnail-preview.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/info.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/actual-size.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/smooth-display.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/side-by-side.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/pane-copy.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/pane-move.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/split-vertical.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/fit.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/fullscreen.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/exif.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/histogram.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/pixel-probe.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/rotate-cw-square.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/rotate-ccw-square.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/settings.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/sidebar.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/sync.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/sun.svg
    ${PROJECT_SOURCE_DIR}/assets/icons/ui/moon.svg
)
qt_add_resources(LumenQml "mvpview_qml_icons"
    PREFIX "/icons/ui"
    BASE "${PROJECT_SOURCE_DIR}/assets/icons/ui"
    FILES ${_mvpview_qml_icons}
)

set(_mvpview_brand_assets
    ${PROJECT_SOURCE_DIR}/assets/brand/app_icon.png
    ${PROJECT_SOURCE_DIR}/assets/brand/logo.svg
)
qt_add_resources(LumenQml "mvpview_brand_assets"
    PREFIX "/brand"
    BASE "${PROJECT_SOURCE_DIR}/assets/brand"
    FILES ${_mvpview_brand_assets}
)

target_include_directories(LumenQml PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(LumenQml PRIVATE
    MVPVIEW_PROJECT_VERSION="${PROJECT_VERSION}"
    MVPVIEW_GITHUB_REPOSITORY="${MVPVIEW_GITHUB_REPOSITORY}"
    MVPVIEW_UPDATE_MIRROR_HOST="${MVPVIEW_UPDATE_MIRROR_HOST}"
    MVPVIEW_UPDATE_PUBLIC_KEY="${MVPVIEW_UPDATE_PUBLIC_KEY}"
)
target_link_libraries(LumenQml PRIVATE
    mvpview_browser_backend
    mvpview_render_backend
    mvpview_io
    # QmlImageCanvas implements the QQuickRhiItem renderer directly and uses
    # QRhi resource types.  Do not rely on another Qt target to leak the
    # versioned private QtGui include directory: framework builds on macOS may
    # do that incidentally, while MSYS2/MinGW correctly keeps it private.
    Qt6::GuiPrivate
    Qt6::Network
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::QuickLayouts
    Qt6::QuickTemplates2
    Qt6::Svg
)
mvpview_enable_warnings(LumenQml)

if(BUILD_TESTING AND MVPVIEW_ENABLE_UI_TESTS)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Test)
    target_sources(LumenQml PRIVATE fullscreen_menu_test.cpp fullscreen_menu_test.h
        workspace_file_test.cpp workspace_file_test.h
        standalone_viewer_test.cpp standalone_viewer_test.h)
    target_link_libraries(LumenQml PRIVATE Qt6::Test OpenEXR::OpenEXR)
    if(APPLE)
        target_link_libraries(LumenQml PRIVATE "-framework CoreGraphics")
    elseif(WIN32)
        target_link_libraries(LumenQml PRIVATE user32)
    endif()
    target_compile_definitions(LumenQml PRIVATE MVPVIEW_ENABLE_UI_TESTS)
    add_test(NAME workspace_files COMMAND LumenQml)
    set_tests_properties(workspace_files PROPERTIES
        ENVIRONMENT "LUMEN_WORKSPACE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test-workspace;QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)
    add_test(NAME workspace_file_drag COMMAND LumenQml)
    set_tests_properties(workspace_file_drag PROPERTIES
        ENVIRONMENT "LUMEN_WORKSPACE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test-file-drag;LUMEN_WORKSPACE_TEST_MODE=file_drag;QT_QPA_PLATFORM=offscreen"
        TIMEOUT 15)
    foreach(mode IN ITEMS windowed maximized screen-switch)
        add_test(NAME fullscreen_menu_${mode} COMMAND LumenQml)
        set_tests_properties(fullscreen_menu_${mode} PROPERTIES
            ENVIRONMENT "LUMEN_FULLSCREEN_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test-fullscreen-${mode};LUMEN_FULLSCREEN_TEST_MODE=${mode}"
            RUN_SERIAL TRUE TIMEOUT 60)
    endforeach()
    foreach(mode IN ITEMS cli file-open hot-open standby)
        add_test(NAME standalone_viewer_${mode} COMMAND LumenQml)
        set_tests_properties(standalone_viewer_${mode} PROPERTIES
            ENVIRONMENT "LUMEN_VIEWER_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test-viewer-${mode};LUMEN_VIEWER_TEST_MODE=${mode}"
            RUN_SERIAL TRUE TIMEOUT 30)
    endforeach()
endif()

# The QML executable is the sole production application artifact.
set_target_properties(LumenQml PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
    OUTPUT_NAME "Lumen"
    MACOSX_BUNDLE_BUNDLE_NAME "Lumen"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.mvpview.viewer"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
)

if(APPLE)
    set(LUMEN_MACOS_MIN_VERSION_PLIST_ENTRY "")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(LUMEN_MACOS_MIN_VERSION_PLIST_ENTRY
            "\t<key>LSMinimumSystemVersion</key>\n\t<string>${CMAKE_OSX_DEPLOYMENT_TARGET}</string>\n")
    endif()
    set(LUMEN_MACOS_COPYRIGHT_PLIST_ENTRY "")
    if(MACOSX_BUNDLE_COPYRIGHT)
        set(LUMEN_MACOS_COPYRIGHT_PLIST_ENTRY
            "\t<key>NSHumanReadableCopyright</key>\n\t<string>${MACOSX_BUNDLE_COPYRIGHT}</string>\n")
    endif()
    set_target_properties(LumenQml PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in")
    set(MVPVIEW_SPARKLE_FRAMEWORK "" CACHE PATH "Path to Sparkle.framework for in-app macOS updates")
    if(MVPVIEW_SPARKLE_FRAMEWORK)
        enable_language(OBJCXX)
        set_target_properties(LumenQml PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
        target_sources(LumenQml PRIVATE mac_update_driver.mm mac_update_driver.h)
        set_source_files_properties(mac_update_driver.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_compile_definitions(LumenQml PRIVATE MVPVIEW_HAS_SPARKLE)
        target_link_libraries(LumenQml PRIVATE "${MVPVIEW_SPARKLE_FRAMEWORK}" "-framework Foundation")
        set_property(TARGET LumenQml APPEND PROPERTY BUILD_RPATH "@executable_path/../Frameworks")
        add_custom_command(TARGET LumenQml POST_BUILD
            COMMAND /usr/bin/ditto "${MVPVIEW_SPARKLE_FRAMEWORK}"
                "$<TARGET_BUNDLE_DIR:LumenQml>/Contents/Frameworks/Sparkle.framework"
            VERBATIM)
    endif()
endif()

set(_mvpview_qml_macos_icon "${PROJECT_SOURCE_DIR}/assets/icons/macos/Lumen.icns")
if(APPLE AND EXISTS "${_mvpview_qml_macos_icon}")
    set_source_files_properties("${_mvpview_qml_macos_icon}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(LumenQml PRIVATE "${_mvpview_qml_macos_icon}")
    set_target_properties(LumenQml PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "Lumen.icns")
endif()

# The QML application is the Windows production executable as well, so embed the
# same application icon used by the macOS bundle.
set(_mvpview_qml_windows_icon "${PROJECT_SOURCE_DIR}/assets/icons/windows/Lumen.ico")
if(WIN32 AND EXISTS "${_mvpview_qml_windows_icon}")
    qt_add_resources(LumenQml "mvpview_windows_icon"
        PREFIX "/brand"
        BASE "${PROJECT_SOURCE_DIR}/assets/icons/windows"
        FILES "${_mvpview_qml_windows_icon}"
    )
    set(_mvpview_qml_windows_icon_rc "${CMAKE_CURRENT_BINARY_DIR}/LumenQmlIcon.rc")
    string(CONCAT _mvpview_qml_windows_icon_rc_content
        "IDI_ICON1 ICON \"${_mvpview_qml_windows_icon}\"\n"
        "1 VERSIONINFO\n"
        "FILEVERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0\n"
        "PRODUCTVERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0\n"
        "FILEFLAGSMASK 0x3fL\n"
        "FILEOS 0x40004L\n"
        "FILETYPE 0x1L\n"
        "BEGIN\n"
        "  BLOCK \"StringFileInfo\"\n"
        "  BEGIN\n"
        "    BLOCK \"040904b0\"\n"
        "    BEGIN\n"
        "      VALUE \"FileDescription\", \"Lumen\"\n"
        "      VALUE \"FileVersion\", \"${PROJECT_VERSION}\"\n"
        "      VALUE \"InternalName\", \"Lumen\"\n"
        "      VALUE \"OriginalFilename\", \"Lumen.exe\"\n"
        "      VALUE \"ProductName\", \"Lumen\"\n"
        "      VALUE \"ProductVersion\", \"${PROJECT_VERSION}\"\n"
        "    END\n"
        "  END\n"
        "  BLOCK \"VarFileInfo\"\n"
        "  BEGIN\n"
        "    VALUE \"Translation\", 0x0409, 1200\n"
        "  END\n"
        "END\n")
    file(GENERATE OUTPUT "${_mvpview_qml_windows_icon_rc}"
        CONTENT "${_mvpview_qml_windows_icon_rc_content}")
    add_library(LumenQml_windows_icon OBJECT "${_mvpview_qml_windows_icon_rc}")
    target_sources(LumenQml PRIVATE
        $<TARGET_OBJECTS:LumenQml_windows_icon>
    )
endif()

unset(_mvpview_qml_icons)
unset(_mvpview_brand_assets)
unset(_mvpview_qml_macos_icon)
unset(_mvpview_qml_windows_icon)
unset(_mvpview_qml_windows_icon_rc)
unset(_mvpview_qml_windows_icon_rc_content)

if(WIN32)
    add_dependencies(LumenQml mvpview_crash_handler)
    if(MSVC)
        # Delay-load remaining image codec DLLs on Windows so cold startup loads only
        # core Qt and OS libraries until an image of each format is actually opened.
        target_link_libraries(LumenQml PRIVATE delayimp.lib)
        target_link_options(LumenQml PRIVATE
            /IGNORE:4199
            /DELAYLOAD:tiff.dll
            /DELAYLOAD:gif.dll
            /DELAYLOAD:zstd.dll
            /DELAYLOAD:deflate.dll
            /DELAYLOAD:jpeg62.dll
            /DELAYLOAD:turbojpeg.dll
            /DELAYLOAD:libpng16.dll
        )
    endif()
    add_custom_command(TARGET LumenQml POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:mvpview_crash_handler>
            $<TARGET_FILE_DIR:LumenQml>
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:LumenQml>/codecs"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:lumen_codec_libraw>
            $<TARGET_FILE:lumen_codec_jxl_exr>
            $<TARGET_FILE:lumen_metadata_exiv2>
            $<TARGET_FILE:lumen_color_lcms2>
            "$<TARGET_FILE_DIR:LumenQml>/codecs"
    )
elseif(APPLE)
    add_custom_command(TARGET LumenQml POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:LumenQml>/PlugIns/codecs"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:lumen_codec_libraw>
            $<TARGET_FILE:lumen_codec_jxl_exr>
            $<TARGET_FILE:lumen_metadata_exiv2>
            $<TARGET_FILE:lumen_color_lcms2>
            "$<TARGET_BUNDLE_CONTENT_DIR:LumenQml>/PlugIns/codecs"
    )
else()
    add_custom_command(TARGET LumenQml POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:LumenQml>/codecs"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:lumen_codec_libraw>
            $<TARGET_FILE:lumen_codec_jxl_exr>
            $<TARGET_FILE:lumen_metadata_exiv2>
            $<TARGET_FILE:lumen_color_lcms2>
            "$<TARGET_FILE_DIR:LumenQml>/codecs"
    )
endif()
if(APPLE AND MVPVIEW_HAS_CRASHPAD)
    add_custom_command(TARGET LumenQml POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:LumenQml>/../Helpers"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MVPVIEW_CRASHPAD_HANDLER}"
            "$<TARGET_FILE_DIR:LumenQml>/../Helpers/crashpad_handler")
endif()
