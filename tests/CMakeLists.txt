add_executable(core_unit_test core_unit_test.cpp)
target_link_libraries(core_unit_test PRIVATE lumen_core)
mvpview_enable_warnings(core_unit_test)
add_test(NAME core_unit COMMAND core_unit_test)

add_executable(render_unit_test render_unit_test.cpp)
target_link_libraries(render_unit_test PRIVATE lumen_render)
mvpview_enable_warnings(render_unit_test)
add_test(NAME render_unit COMMAND render_unit_test)

add_executable(panorama_source_test panorama_source_test.cpp)
target_link_libraries(panorama_source_test PRIVATE mvpview_io libjpeg-turbo::jpeg)
if(WIN32)
    target_link_libraries(panorama_source_test PRIVATE psapi)
endif()
mvpview_enable_warnings(panorama_source_test)
add_test(NAME panorama_source COMMAND panorama_source_test)
add_test(NAME panorama_source_32k COMMAND panorama_source_test --large)
set_tests_properties(panorama_source_32k PROPERTIES TIMEOUT 240)

add_executable(exr_histogram_test exr_histogram_test.cpp)
target_link_libraries(exr_histogram_test PRIVATE mvpview_io OpenEXR::OpenEXR)
mvpview_enable_warnings(exr_histogram_test)
add_test(NAME exr_histogram COMMAND exr_histogram_test)

add_executable(jpeg_gain_map_metadata_test jpeg_gain_map_metadata_test.cpp)
target_link_libraries(jpeg_gain_map_metadata_test PRIVATE mvpview_io)
mvpview_enable_warnings(jpeg_gain_map_metadata_test)
add_test(NAME jpeg_gain_map_metadata COMMAND jpeg_gain_map_metadata_test)

add_executable(directory_snapshot_test directory_snapshot_test.cpp)
target_link_libraries(directory_snapshot_test PRIVATE mvpview_io)
mvpview_enable_warnings(directory_snapshot_test)
add_test(NAME directory_snapshot COMMAND directory_snapshot_test)

add_executable(cache_regression_test cache_regression_test.cpp)
target_link_libraries(cache_regression_test PRIVATE mvpview_io)
mvpview_enable_warnings(cache_regression_test)
add_test(NAME cache_regression COMMAND cache_regression_test)
set_tests_properties(cache_regression PROPERTIES TIMEOUT 60)

add_executable(properties_export_test
    properties_export_test.cpp
    ${PROJECT_SOURCE_DIR}/src/qml/properties_export.cpp
    ${PROJECT_SOURCE_DIR}/src/qml/properties_export.h
)
target_include_directories(properties_export_test PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(properties_export_test PRIVATE Qt6::Core)
mvpview_enable_warnings(properties_export_test)
add_test(NAME properties_export COMMAND properties_export_test)

set(MVPVIEW_FLOW_TEST_IMAGE_ROOT "${PROJECT_SOURCE_DIR}/test_images")
if(EXISTS "${MVPVIEW_FLOW_TEST_IMAGE_ROOT}/89.CR2" AND
   EXISTS "${MVPVIEW_FLOW_TEST_IMAGE_ROOT}/eos-rp-complete.CR3")
    add_executable(camera_raw_calibration_test camera_raw_calibration_test.cpp)
    target_link_libraries(camera_raw_calibration_test PRIVATE mvpview_io)
    mvpview_enable_warnings(camera_raw_calibration_test)
    add_test(NAME camera_raw_calibration COMMAND camera_raw_calibration_test
        "${MVPVIEW_FLOW_TEST_IMAGE_ROOT}/89.CR2"
        "${MVPVIEW_FLOW_TEST_IMAGE_ROOT}/eos-rp-complete.CR3")
endif()

# End-to-end probe for the property export flow. Uses real images from the
# optional local test_images directory when present.
if(EXISTS "${MVPVIEW_FLOW_TEST_IMAGE_ROOT}")
    add_executable(properties_export_flow_test
        properties_export_flow_test.cpp
        ${PROJECT_SOURCE_DIR}/src/qml/file_catalog_bus.h
        ${PROJECT_SOURCE_DIR}/src/qml/image_properties_controller.cpp
        ${PROJECT_SOURCE_DIR}/src/qml/image_properties_controller.h
        ${PROJECT_SOURCE_DIR}/src/qml/properties_export.cpp
        ${PROJECT_SOURCE_DIR}/src/qml/properties_export.h
    )
    target_include_directories(properties_export_flow_test PRIVATE ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(properties_export_flow_test PRIVATE mvpview_io Qt6::Qml)
    target_compile_definitions(properties_export_flow_test PRIVATE
        MVPVIEW_TEST_IMAGE_ROOT="${MVPVIEW_FLOW_TEST_IMAGE_ROOT}"
        MVPVIEW_TEST_QM="${CMAKE_BINARY_DIR}/src/qml/lumen_zh_CN.qm")
    # The zh_CN catalog is produced by the lumen_app build (lrelease).
    add_dependencies(properties_export_flow_test lumen_app)
    mvpview_enable_warnings(properties_export_flow_test)
    add_test(NAME properties_export_flow COMMAND properties_export_flow_test)
endif()

option(MVPVIEW_ENABLE_GRAPHICS_TESTS "Run tests against Qt Quick's graphics backend" OFF)
if(MVPVIEW_ENABLE_GRAPHICS_TESTS)
    add_executable(panorama_render_test
        panorama_render_test.cpp
    )
    target_link_libraries(panorama_render_test PRIVATE
        lumen_render Qt6::GuiPrivate
    )
    mvpview_enable_warnings(panorama_render_test)
    add_test(NAME panorama_render COMMAND panorama_render_test)
    set_tests_properties(panorama_render PROPERTIES TIMEOUT 50)
endif()
