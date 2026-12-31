set(MVPVIEW_CODEC_PLUGIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/codecs" CACHE INTERNAL
    "Build-tree directory containing lazy-loaded codec and metadata plugins")

function(mvpview_configure_codec_plugin target_name)
    set_target_properties(${target_name} PROPERTIES
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY "${MVPVIEW_CODEC_PLUGIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY "${MVPVIEW_CODEC_PLUGIN_DIR}"
    )
    foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
        string(TOUPPER "${cfg}" cfg_upper)
        set_target_properties(${target_name} PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY_${cfg_upper} "${MVPVIEW_CODEC_PLUGIN_DIR}"
            RUNTIME_OUTPUT_DIRECTORY_${cfg_upper} "${MVPVIEW_CODEC_PLUGIN_DIR}"
        )
    endforeach()
    if(APPLE)
        set_target_properties(${target_name} PROPERTIES
            SUFFIX ".dylib"
            INSTALL_RPATH "@executable_path/../Frameworks;@loader_path/../../Frameworks"
        )
    endif()
    if(MVPVIEW_OPTIMIZE_SIZE)
        if(MSVC)
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:/O2>)
        else()
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-O2>)
        endif()
    endif()
    mvpview_enable_warnings(${target_name})
endfunction()

add_library(lumen_codec_libraw MODULE
    camera_raw_decoder.h
    camera_raw_decoder.cpp
    camera_raw_plugin_entry.cpp
    codec_plugin_abi.h
    codec_plugin_host_bridge.cpp
)
target_include_directories(lumen_codec_libraw PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lumen_codec_libraw PRIVATE mvpview_core Qt6::Core Qt6::Gui LibRaw::LibRaw)
target_compile_definitions(lumen_codec_libraw PRIVATE
    MVPVIEW_PLUGIN_NEEDS_QT_BRIDGE=1
    MVPVIEW_PLUGIN_NEEDS_COLOR_BRIDGE=1
)
mvpview_configure_codec_plugin(lumen_codec_libraw)

add_library(lumen_codec_jxl_exr MODULE
    jxl_exr_decoder.h
    jxl_exr_decoder.cpp
    jxl_native_metadata.h
    jxl_native_metadata.cpp
    jxl_exr_plugin_entry.cpp
    codec_plugin_abi.h
    codec_plugin_host_bridge.cpp
)
target_include_directories(lumen_codec_jxl_exr PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lumen_codec_jxl_exr PRIVATE
    mvpview_core Qt6::Core Qt6::Gui JpegXL::JpegXL OpenEXR::OpenEXR
)
target_compile_definitions(lumen_codec_jxl_exr PRIVATE
    MVPVIEW_PLUGIN_NEEDS_QT_BRIDGE=1
    MVPVIEW_PLUGIN_NEEDS_COLOR_BRIDGE=1
)
mvpview_configure_codec_plugin(lumen_codec_jxl_exr)

add_library(lumen_metadata_exiv2 MODULE
    metadata_exiv2_lock.h
    qfile_exiv2_io.h
    metadata_reader.h
    jpeg_gain_map_metadata.cpp
    jpeg_gain_map_metadata.h
    native_metadata.cpp
    native_metadata.h
    metadata_reader.cpp
    metadata_writer.h
    metadata_writer.cpp
    metadata_exiv2_plugin_entry.cpp
    codec_plugin_abi.h
    codec_plugin_host_bridge.cpp
)
target_include_directories(lumen_metadata_exiv2 PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lumen_metadata_exiv2 PRIVATE mvpview_core Qt6::Core Qt6::Gui Exiv2::exiv2lib)
target_compile_definitions(lumen_metadata_exiv2 PRIVATE
    MVPVIEW_PLUGIN_NEEDS_JXL_META_BRIDGE=1
)
mvpview_configure_codec_plugin(lumen_metadata_exiv2)

add_library(lumen_color_lcms2 MODULE
    encoded_color_management.h
    encoded_color_management.cpp
    color_lcms2_plugin_entry.cpp
    codec_plugin_abi.h
)
target_include_directories(lumen_color_lcms2 PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lumen_color_lcms2 PRIVATE mvpview_core Qt6::Core Qt6::Gui)
target_compile_definitions(lumen_color_lcms2 PRIVATE
    MVPVIEW_HAS_LCMS2=$<BOOL:${MVPVIEW_HAS_LCMS2}>
)
if(MVPVIEW_HAS_LCMS2)
    target_link_libraries(lumen_color_lcms2 PRIVATE LCMS2::LCMS2)
endif()
mvpview_configure_codec_plugin(lumen_color_lcms2)

qt_add_library(mvpview_io STATIC
    image_decoder.h
    image_decoder_registry.h
    image_decoder_registry.cpp
    default_image_decoder.h
    default_image_decoder.cpp
    supported_image_formats.h
    supported_image_formats.cpp
    disk_cache_manager.h
    disk_cache_manager.cpp
    camera_raw_decoder.h
    raw_image_decoder.h
    raw_image_decoder.cpp
    raw_preset_store.h
    raw_preset_store.cpp
    qt_image_decoder.h
    qt_image_decoder.cpp
    png_preview_decoder.h
    png_preview_decoder.cpp
    sequence_image_codec.h
    sequence_image_codec.cpp
    jxl_exr_decoder.h
    codec_plugin_abi.h
    codec_plugin_loader.h
    codec_plugin_loader.cpp
    codec_proxies.cpp
    jpeg_stripe_cache.h
    panorama_source.h
    panorama_source.cpp
    metadata_reader.h
    encoded_color_management.h
    directory_scanner.h
    directory_scanner.cpp
    directory_snapshot_store.h
    directory_snapshot_store.cpp
    image_loader.h
    image_loader.cpp
    image_transformer.h
    image_transformer.cpp
    image_edit_snapshot.h
    image_edit_snapshot.cpp
    image_exporter.h
    image_exporter.cpp
    single_file_rename.h
    batch_rename.cpp
    batch_rename.h
    single_file_rename.cpp
    drop_copy_operation.h
    drop_copy_operation.cpp
    file_undo_operations.h
    file_undo_operations.cpp
    thumbnail_disk_cache.h
    thumbnail_disk_cache.cpp
)

target_include_directories(mvpview_io PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mvpview_io PRIVATE libjpeg-turbo::jpeg PNG::PNG ZLIB::ZLIB)
target_compile_definitions(mvpview_io PRIVATE
    MVPVIEW_HAS_LCMS2=$<BOOL:${MVPVIEW_HAS_LCMS2}>
    MVPVIEW_LIBRAW_VERSION="${LibRaw_VERSION}"
    MVPVIEW_JXL_VERSION="${JpegXL_VERSION}"
    MVPVIEW_OPENEXR_VERSION="${OpenEXR_VERSION}"
    MVPVIEW_EXIV2_VERSION="${exiv2_VERSION}"
    MVPVIEW_LCMS2_VERSION="${LCMS2_VERSION}"
    $<$<OR:$<BOOL:${BUILD_TESTING}>,$<BOOL:${MVPVIEW_ENABLE_UI_TESTS}>,$<NOT:$<CONFIG:Release>>>:MVPVIEW_CODEC_PLUGIN_DIR="${MVPVIEW_CODEC_PLUGIN_DIR}">
)
add_dependencies(mvpview_io
    lumen_codec_libraw
    lumen_codec_jxl_exr
    lumen_metadata_exiv2
    lumen_color_lcms2
)
if(APPLE)
    # Apple Clang can search /usr/local/include before imported system includes.
    # Resolve quoted png.h includes from the libpng installation CMake selected.
    target_compile_options(mvpview_io PRIVATE "SHELL:-iquote \"${PNG_PNG_INCLUDE_DIR}\"")
endif()
if(TARGET libjpeg-turbo::turbojpeg)
    target_sources(mvpview_io PRIVATE jpeg_stripe_cache.cpp)
    target_link_libraries(mvpview_io PRIVATE libjpeg-turbo::turbojpeg)
    target_compile_definitions(mvpview_io PRIVATE MVPVIEW_JPEG_STRIPES=1
        MVPVIEW_TURBOJPEG_VERSION="${libjpeg-turbo_VERSION}")
endif()
# Heavy codec and metadata adapters (LibRaw, OpenEXR/libjxl, Exiv2, LittleCMS2) are
# loaded lazily via QLibrary on first format hit so cold startup avoids linking them.
target_link_libraries(mvpview_io
    PUBLIC mvpview_core mvpview_diagnostics Qt6::Core Qt6::Gui
)
# The accelerated indexed-PNG path is controlled explicitly by LUMEN_ENABLE_FAST_PNG.
set(LUMEN_HAS_FAST_PNG OFF CACHE INTERNAL "Whether fast indexed PNG inflate is enabled")
if(LUMEN_ENABLE_FAST_PNG)
    find_package(libdeflate CONFIG QUIET)
    find_package(zstd CONFIG QUIET)
    if((TARGET libdeflate::libdeflate_shared OR TARGET libdeflate::libdeflate_static)
       AND (TARGET zstd::libzstd OR TARGET zstd::libzstd_shared OR TARGET zstd::libzstd_static))
        add_library(lumen_inflate STATIC ../../third_party/deflate_stream/lib/deflate_decompress.c)
        set_target_properties(lumen_inflate PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
        if(TARGET libdeflate::libdeflate_shared)
            target_link_libraries(lumen_inflate PUBLIC libdeflate::libdeflate_shared)
        else()
            target_link_libraries(lumen_inflate PUBLIC libdeflate::libdeflate_static)
        endif()
        target_sources(mvpview_io PRIVATE png_indexed_decoder.cpp png_indexed_decoder.h)
        # GCC's -O2 slows the PNG row reconstruction loop on large RGB previews.
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            set_property(SOURCE png_indexed_decoder.cpp APPEND PROPERTY
                COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>")
        endif()
        target_link_libraries(mvpview_io PRIVATE lumen_inflate)
        if(MVPVIEW_OPTIMIZE_SIZE)
            # Keep hot pixel-decoding and inflate loops optimized for throughput.
            if(MSVC)
                target_compile_options(lumen_inflate PRIVATE $<$<CONFIG:Release>:/O2>)
            else()
                target_compile_options(lumen_inflate PRIVATE $<$<CONFIG:Release>:-O2>)
            endif()
        endif()
        if(TARGET zstd::libzstd)
            target_link_libraries(mvpview_io PRIVATE zstd::libzstd)
        elseif(TARGET zstd::libzstd_shared)
            target_link_libraries(mvpview_io PRIVATE zstd::libzstd_shared)
        else()
            target_link_libraries(mvpview_io PRIVATE zstd::libzstd_static)
        endif()
        target_compile_definitions(mvpview_io PRIVATE LUMEN_FAST_INDEXED_PNG)
        set(LUMEN_HAS_FAST_PNG ON CACHE INTERNAL "Whether fast indexed PNG inflate is enabled")
    endif()
endif()
if(MVPVIEW_OPTIMIZE_SIZE)
    if(MSVC)
        target_compile_options(mvpview_io PRIVATE $<$<CONFIG:Release>:/O2>)
    else()
        target_compile_options(mvpview_io PRIVATE $<$<CONFIG:Release>:-O2>)
    endif()
endif()
mvpview_enable_warnings(mvpview_io)
add_library(lumen_io ALIAS mvpview_io)

if(BUILD_TESTING)
    add_executable(startup_preview_test startup_preview_test.cpp)
    target_link_libraries(startup_preview_test PRIVATE mvpview_io)
    if(TARGET lumen_inflate)
        target_compile_definitions(startup_preview_test PRIVATE LUMEN_FAST_INDEXED_PNG)
    endif()
    mvpview_enable_warnings(startup_preview_test)
    add_test(NAME startup_preview COMMAND startup_preview_test)
    set_tests_properties(startup_preview PROPERTIES TIMEOUT 30)

    add_executable(png_viewport_test png_viewport_test.cpp)
    target_link_libraries(png_viewport_test PRIVATE mvpview_io)
    mvpview_enable_warnings(png_viewport_test)
    add_test(NAME png_viewport COMMAND png_viewport_test)
    set_tests_properties(png_viewport PROPERTIES TIMEOUT 30)
endif()

set(LUMEN_HAS_TIFF OFF CACHE INTERNAL "Whether multi-frame TIFF support is enabled")
set(LUMEN_HAS_GIF OFF CACHE INTERNAL "Whether multi-frame GIF support is enabled")
set(LUMEN_HAS_WEBP OFF CACHE INTERNAL "Whether multi-frame WebP support is enabled")
set(LUMEN_HAS_DICOM OFF CACHE INTERNAL "Whether DICOM sequence support is enabled")

if(LUMEN_ENABLE_TIFF)
    find_package(TIFF QUIET)
    if(TARGET TIFF::TIFF)
        target_link_libraries(mvpview_io PRIVATE TIFF::TIFF)
        target_compile_definitions(mvpview_io PRIVATE LUMEN_MULTIFRAME_TIFF)
        set(LUMEN_HAS_TIFF ON CACHE INTERNAL "Whether multi-frame TIFF support is enabled")
        if(BUILD_TESTING)
            add_executable(tiff_decode_test tiff_decode_test.cpp)
            target_link_libraries(tiff_decode_test PRIVATE mvpview_io TIFF::TIFF)
            mvpview_enable_warnings(tiff_decode_test)
            add_test(NAME tiff_decode COMMAND tiff_decode_test)
            set_tests_properties(tiff_decode PROPERTIES TIMEOUT 30)
        endif()
    endif()
endif()
if(LUMEN_ENABLE_GIF)
    find_package(GIF QUIET)
    if(TARGET GIF::GIF)
        target_link_libraries(mvpview_io PRIVATE GIF::GIF)
        target_compile_definitions(mvpview_io PRIVATE LUMEN_MULTIFRAME_GIF_WRITE)
        set(LUMEN_HAS_GIF ON CACHE INTERNAL "Whether multi-frame GIF support is enabled")
    endif()
endif()
if(LUMEN_ENABLE_WEBP)
    find_package(WebP CONFIG QUIET)
    if(TARGET WebP::webpdemux AND TARGET WebP::webp)
        target_link_libraries(mvpview_io PRIVATE WebP::webpdemux WebP::webp)
        target_compile_definitions(mvpview_io PRIVATE LUMEN_MULTIFRAME_WEBP)
        set(LUMEN_HAS_WEBP ON CACHE INTERNAL "Whether multi-frame WebP support is enabled")
    endif()
endif()
if(LUMEN_ENABLE_DICOM)
    find_package(DCMTK 3.7 CONFIG QUIET)
    if(TARGET DCMTK::dcmimage AND TARGET DCMTK::dcmjpeg AND TARGET DCMTK::dcmjpls)
        target_sources(mvpview_io PRIVATE dicom_sequence_codec.cpp)
        target_link_libraries(mvpview_io PRIVATE DCMTK::dcmimage DCMTK::dcmjpeg DCMTK::dcmjpls)
        target_compile_definitions(mvpview_io PRIVATE LUMEN_MULTIFRAME_DICOM)
        set(LUMEN_HAS_DICOM ON CACHE INTERNAL "Whether DICOM sequence support is enabled")
    endif()
endif()
