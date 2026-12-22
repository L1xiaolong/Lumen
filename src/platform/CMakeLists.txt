qt_add_library(mvpview_platform STATIC
    image_export_picker.h
    image_export_picker.cpp
    native_file_dialog.h
    native_file_dialog.cpp
    full_screen_presentation_controller.h
    full_screen_presentation_controller.cpp
    legacy_compat.h
    platform_services.h
    platform_services.cpp
    platform_shortcuts.h
    platform_shortcuts.cpp
)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(mvpview_platform PRIVATE
        macos_launch_probe.h
        macos_launch_probe.mm
    )
    set_source_files_properties(full_screen_presentation_controller.cpp PROPERTIES LANGUAGE OBJCXX)
    set_source_files_properties(image_export_picker.cpp native_file_dialog.cpp macos_launch_probe.mm PROPERTIES
        LANGUAGE OBJCXX COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(mvpview_platform PRIVATE "-framework AppKit" "-framework UniformTypeIdentifiers")
endif()

if(WIN32)
    target_link_libraries(mvpview_platform PRIVATE user32 mpr ole32 shell32 uuid)
endif()

target_include_directories(mvpview_platform PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mvpview_platform PUBLIC mvpview_core Qt6::Core Qt6::Gui)
mvpview_enable_warnings(mvpview_platform)
add_library(lumen_platform ALIAS mvpview_platform)
