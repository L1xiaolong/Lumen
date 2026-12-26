cmake_minimum_required(VERSION 3.25)

project(Lumen VERSION 2.0.5 LANGUAGES CXX)
enable_language(C)

option(MVPVIEW_ENABLE_LCMS2 "Enable embedded ICC conversion with LittleCMS when available" ON)
option(LUMEN_ENABLE_FAST_PNG "Enable accelerated libdeflate + zstd indexed-PNG decoder when available" ON)
option(LUMEN_ENABLE_TIFF "Enable multi-frame TIFF support via libtiff when available" ON)
option(LUMEN_ENABLE_GIF "Enable multi-frame GIF export support via giflib when available" ON)
option(LUMEN_ENABLE_WEBP "Enable multi-frame WebP support via libwebp when available" ON)
option(LUMEN_ENABLE_DICOM "Enable DICOM image sequence support via DCMTK when available" ON)
option(MVPVIEW_ENABLE_CRASHPAD "Enable macOS Crashpad crash capture when the pinned build succeeds" ON)
option(MVPVIEW_ENABLE_UI_TESTS "Build and register native window interaction tests" OFF)
option(MVPVIEW_OPTIMIZE_SIZE "Optimize Release builds for binary size with dead-stripping" ON)
option(MVPVIEW_ENABLE_LTO "Enable ThinLTO or LTCG for Release builds when supported" ON)
set(MVPVIEW_GITHUB_REPOSITORY "L1xiaolong/Lumen" CACHE STRING
    "GitHub owner/repository used for project links and fork updates")
set(MVPVIEW_UPDATE_MIRROR_HOST "" CACHE STRING
    "Optional HTTPS host serving /latest/release.json and mirrored installers")
set(MVPVIEW_UPDATE_PUBLIC_KEY "" CACHE STRING
    "Base64-encoded 32-byte Ed25519 public key used to verify in-app update installers")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if(MVPVIEW_OPTIMIZE_SIZE)
    if(MSVC)
        add_compile_options($<$<CONFIG:Release>:/O1> $<$<CONFIG:Release>:/Gw> $<$<CONFIG:Release>:/Gy>)
        add_link_options($<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
    elseif(APPLE)
        add_compile_options(
            $<$<CONFIG:Release>:-Oz>
            $<$<CONFIG:Release>:-ffunction-sections>
            $<$<CONFIG:Release>:-fdata-sections>
        )
        add_link_options($<$<CONFIG:Release>:-Wl,-dead_strip>)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(
            $<$<CONFIG:Release>:-Oz>
            $<$<CONFIG:Release>:-ffunction-sections>
            $<$<CONFIG:Release>:-fdata-sections>
        )
        add_link_options($<$<CONFIG:Release>:-Wl,--gc-sections>)
    else()
        add_compile_options(
            $<$<CONFIG:Release>:-Os>
            $<$<CONFIG:Release>:-ffunction-sections>
            $<$<CONFIG:Release>:-fdata-sections>
        )
        add_link_options($<$<CONFIG:Release>:-Wl,--gc-sections>)
    endif()
endif()

set(MVPVIEW_LTO_ACTIVE OFF)
if(MVPVIEW_ENABLE_LTO)
    if(MSVC)
        set(MVPVIEW_LTO_ACTIVE ON)
        add_compile_options($<$<CONFIG:Release>:/GL>)
        add_link_options($<$<CONFIG:Release>:/LTCG>)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(MVPVIEW_LTO_ACTIVE ON)
        add_compile_options($<$<CONFIG:Release>:-flto=thin>)
        add_link_options($<$<CONFIG:Release>:-flto=thin>)
    elseif(NOT MINGW)
        include(CheckIPOSupported)
        check_ipo_supported(RESULT _mvpview_ipo_supported)
        if(_mvpview_ipo_supported)
            set(MVPVIEW_LTO_ACTIVE ON)
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        endif()
    endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

find_package(LibRaw 0.21 REQUIRED)
find_package(exiv2 CONFIG REQUIRED)
find_package(libjpeg-turbo 3.1.2 CONFIG REQUIRED)
find_package(PNG 1.6 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(JpegXL REQUIRED)
find_package(OpenEXR 3.3 CONFIG REQUIRED)
if(DEFINED exiv2_VERSION AND exiv2_VERSION VERSION_LESS 0.28)
    message(FATAL_ERROR "Exiv2 0.28 or newer is required (found ${exiv2_VERSION})")
endif()
if(NOT TARGET Exiv2::exiv2lib)
    message(FATAL_ERROR "Exiv2 was found but Exiv2::exiv2lib is unavailable")
endif()
if(APPLE)
    # LibRaw installations using @rpath must also run in the build tree.
    list(APPEND CMAKE_BUILD_RPATH "${LibRaw_LIBRARY_DIR}")
    if(NOT CMAKE_CROSSCOMPILING)
        include(CheckCXXSourceRuns)
        set(CMAKE_REQUIRED_INCLUDES "${LibRaw_INCLUDE_DIR}/libraw")
        set(CMAKE_REQUIRED_LIBRARIES "${LibRaw_LIBRARY}")
        check_cxx_source_runs(
            "#include <libraw.h>\nint main() { return libraw_version() ? 0 : 1; }"
            MVPVIEW_LIBRAW_RUNTIME_WORKS
        )
        unset(CMAKE_REQUIRED_INCLUDES)
        unset(CMAKE_REQUIRED_LIBRARIES)
        if(NOT MVPVIEW_LIBRAW_RUNTIME_WORKS)
            message(FATAL_ERROR "LibRaw was found but its runtime dependencies are unusable")
        endif()
    endif()
endif()
message(STATUS "Camera RAW support: LibRaw ${LibRaw_VERSION}")
message(STATUS "Image metadata support: Exiv2 ${exiv2_VERSION}")

set(MVPVIEW_HAS_LCMS2 OFF)
if(MVPVIEW_ENABLE_LCMS2)
    find_package(LCMS2 QUIET)
    if(LCMS2_FOUND)
        set(MVPVIEW_HAS_LCMS2 ON)
        message(STATUS "Embedded ICC color management: LittleCMS ${LCMS2_VERSION}")
    else()
        message(STATUS "Embedded ICC color management disabled: LittleCMS was not found")
    endif()
endif()

# macOS Crashpad is built by its own GN pipeline (cmake/Crashpad.cmake) when the diagnostics
# target is configured. Switching it off keeps the rest of the feature intact: the service
# reports crash capture as unavailable instead of failing the configuration.
set(MVPVIEW_HAS_CRASHPAD OFF)
if(APPLE AND MVPVIEW_ENABLE_CRASHPAD)
    set(MVPVIEW_HAS_CRASHPAD ON)
    message(STATUS "Crash capture: Crashpad (macOS)")
elseif(APPLE)
    message(STATUS "Crash capture disabled: macOS Crashpad is switched off")
endif()

# Qt 6.9 is the validated baseline. The QML module policies used below (QTP0004, Qt 6.8+), the
# QQuickRhiItem compositing behaviour the canvas relies on, and the Qt6::GuiPrivate dependency
# all require a matched Qt build, so the minimum and the packaged runtime must not diverge.
find_package(Qt6 6.9 REQUIRED COMPONENTS
    Core Gui Network Quick QuickControls2 QuickLayouts QuickTemplates2 Svg ShaderTools LinguistTools
)
find_package(Qt6GuiPrivate 6.9 CONFIG REQUIRED)

if(APPLE)
    # Homebrew's library directory can also contain a second Qt installation.
    # Resolve Qt's @rpath dependencies against the selected SDK first.
    get_target_property(_lumen_qt_core_binary Qt6::Core LOCATION)
    if(_lumen_qt_core_binary MATCHES "^(.+)/[^/]+[.]framework/")
        set(_lumen_qt_library_dir "${CMAKE_MATCH_1}")
    else()
        get_filename_component(_lumen_qt_library_dir "${_lumen_qt_core_binary}" DIRECTORY)
    endif()
    list(PREPEND CMAKE_BUILD_RPATH "${_lumen_qt_library_dir}")

    set(_lumen_macos_qt_tools "")
    if(TARGET Qt6::qtpaths AND TARGET Qt6::macdeployqt)
        set(_lumen_macos_qt_tools "$<TARGET_FILE:Qt6::qtpaths>\n$<TARGET_FILE:Qt6::macdeployqt>\n")
    endif()
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/macos-qt-tools-$<CONFIG>.txt"
        CONTENT "${_lumen_macos_qt_tools}")
endif()

# The production QML renderer uses Qt's QRhi API.  Keep this check close to
# dependency discovery so an incomplete Qt SDK fails during configuration with
# an actionable error instead of much later while compiling qml_image_canvas.
if(NOT TARGET Qt6::GuiPrivate)
    message(FATAL_ERROR
        "Qt6::GuiPrivate is required by the QML RHI renderer. Install the "
        "private QtGui development headers for the selected Qt SDK.")
endif()

# macOS 26 keeps the legacy AGL framework directory but removes its binary. Qt 6.9's
# WrapOpenGL probe sees the directory and adds an unusable link flag even though this app uses
# Metal. Keep OpenGL (required by QtGui's interface) while dropping only the missing AGL link.
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL
   AND NOT EXISTS "/System/Library/Frameworks/AGL.framework/Versions/A/AGL")
    set_property(TARGET WrapOpenGL::WrapOpenGL PROPERTY
        INTERFACE_LINK_LIBRARIES "-framework OpenGL")
endif()

qt_standard_project_setup()
include(cmake/Warnings.cmake)
include(CTest)

execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    OUTPUT_VARIABLE MVPVIEW_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT MVPVIEW_BUILD_ID)
    set(MVPVIEW_BUILD_ID "source-archive")
endif()
add_subdirectory(third_party/miniz)
add_subdirectory(src)

# The local test suite is kept outside the public source distribution.
if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()

message(STATUS "=== Lumen Feature Matrix (v${PROJECT_VERSION}, ${CMAKE_BUILD_TYPE}) ===")
message(STATUS "  Core codecs    : LibRaw ${LibRaw_VERSION} | Exiv2 ${exiv2_VERSION} | libjpeg-turbo ${libjpeg-turbo_VERSION} | JpegXL ${JpegXL_VERSION} | OpenEXR ${OpenEXR_VERSION}")
message(STATUS "  Color (LCMS2)  : ${MVPVIEW_HAS_LCMS2} (option=${MVPVIEW_ENABLE_LCMS2})")
message(STATUS "  Fast PNG       : ${LUMEN_HAS_FAST_PNG} (option=${LUMEN_ENABLE_FAST_PNG})")
message(STATUS "  TIFF / GIF     : TIFF=${LUMEN_HAS_TIFF} (opt=${LUMEN_ENABLE_TIFF}) | GIF=${LUMEN_HAS_GIF} (opt=${LUMEN_ENABLE_GIF})")
message(STATUS "  WebP / DICOM   : WebP=${LUMEN_HAS_WEBP} (opt=${LUMEN_ENABLE_WEBP}) | DICOM=${LUMEN_HAS_DICOM} (opt=${LUMEN_ENABLE_DICOM})")
message(STATUS "  Build options  : SizeOpt=${MVPVIEW_OPTIMIZE_SIZE} | Release LTO=${MVPVIEW_LTO_ACTIVE} (option=${MVPVIEW_ENABLE_LTO}) | Crashpad=${MVPVIEW_HAS_CRASHPAD} | UITests=${MVPVIEW_ENABLE_UI_TESTS}")
