cmake_minimum_required(VERSION 3.22)
project(Vitreous LANGUAGES CXX C)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/cmake/armistice_source_config.cmake")

include(CTest)

set(VITREOUS_MODEL_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/model_fixtures")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

option(VITREOUS_STATIC "Build with static Qt6 (true single-file exe)" OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/vitreous_source_inputs.cmake")
vitreous_header_directory(VITREOUS_IMAGE_HEADERS_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/src/vendor"
    stb_image.h stb_image_write.h qoi.h tinyexr.h exr_reader.hh streamreader.hh)
vitreous_header_directory(VITREOUS_MODEL_HEADERS_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor" tiny_obj_loader.h stl_reader.h)
if(VITREOUS_STATIC)
    vitreous_configure_jasper("${ARMISTICE_SOURCE_ROOT}/FERRUM/ENGINES/vendor/jasper_install")
endif()
set(VITREOUS_BRIDGE_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/vitreous_bridges.rc")
vitreous_configure_bridge_resources("${CMAKE_CURRENT_SOURCE_DIR}/vitreous.rc"
    "${VITREOUS_BRIDGE_RESOURCE}" VITREOUS_BRIDGE_INPUTS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/vitreous.rc")
# RCDATA files are binary prerequisites, so resource objects must also rebuild
# when their bytes change without a source/CMake timestamp changing.
set_source_files_properties("${VITREOUS_BRIDGE_RESOURCE}" PROPERTIES
    OBJECT_DEPENDS "${VITREOUS_BRIDGE_INPUTS}")

if(VITREOUS_STATIC)
    armistice_select_qt(TRUE)
    # Inherit the same Release CRT in the viewer, shared code, and tests.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
else()
    armistice_select_qt(FALSE)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Svg SvgWidgets OpenGL OpenGLWidgets PrintSupport)
armistice_capture_qt_prefix()

if(VITREOUS_STATIC)
    get_target_property(vitreous_qt_type Qt6::Core TYPE)
    if(NOT vitreous_qt_type STREQUAL "STATIC_LIBRARY")
        message(FATAL_ERROR "VITREOUS_STATIC requires a static Qt SDK built with the static MSVC runtime.")
    endif()
    set(vitreous_plugins
        Qt6::QWindowsIntegrationPlugin Qt6::QModernWindowsStylePlugin
        Qt6::QGifPlugin Qt6::QICOPlugin Qt6::QJpegPlugin
        Qt6::QSvgPlugin Qt6::QSvgIconPlugin Qt6::QWebpPlugin Qt6::QTiffPlugin
        Qt6::QTgaPlugin Qt6::QWbmpPlugin Qt6::QICNSPlugin Qt6::QJp2Plugin)
    if(BUILD_TESTING)
        list(APPEND vitreous_plugins Qt6::QOffscreenIntegrationPlugin)
    endif()
    foreach(plugin IN LISTS vitreous_plugins)
        if(NOT TARGET ${plugin})
            message(FATAL_ERROR "VITREOUS_STATIC requires the ${plugin} target in the Qt SDK.")
        endif()
    endforeach()
endif()

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../CORE ${CMAKE_BINARY_DIR}/armistice_core)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/cmake/armistice_app_icon.cmake)
armistice_app_icon(vitreous VITREOUS_RC)

# Qt/the application use /MT in the one-file build, but several embedded
# decoder DLLs use /MD. Embed the official release redist payload as well;
# finding it on the build machine's PATH would hide a broken clean install.
if(WIN32)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    set(CMAKE_INSTALL_DEBUG_LIBRARIES FALSE)
    set(CMAKE_INSTALL_DEBUG_LIBRARIES_ONLY FALSE)
    set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE) # Windows 10/11 provide the UCRT.
    include(InstallRequiredSystemLibraries)
    set(VITREOUS_RUNTIME_INPUTS)
    foreach(runtime IN ITEMS msvcp140 vcruntime140 vcruntime140_1)
        set(VITREOUS_${runtime}_PATH "")
        foreach(runtime_path IN LISTS CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
            get_filename_component(runtime_name "${runtime_path}" NAME)
            if(runtime_name STREQUAL "${runtime}.dll")
                file(TO_CMAKE_PATH "${runtime_path}" VITREOUS_${runtime}_PATH)
                break()
            endif()
        endforeach()
        if(NOT EXISTS "${VITREOUS_${runtime}_PATH}")
            message(FATAL_ERROR
                "Vitreous requires the official MSVC release redist ${runtime}.dll. "
                "Install the matching Visual Studio redist build component or set MSVC_REDIST_DIR.")
        endif()
        vitreous_existing_file("MSVC release runtime ${runtime}.dll"
            "${VITREOUS_${runtime}_PATH}" VITREOUS_${runtime}_PATH)
        list(APPEND VITREOUS_RUNTIME_INPUTS "${VITREOUS_${runtime}_PATH}")
    endforeach()
    set(VITREOUS_RUNTIME_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/msvc_runtime.rc")
    configure_file(cmake/msvc_runtime.rc.in "${VITREOUS_RUNTIME_RESOURCE}" @ONLY)
    set_source_files_properties("${VITREOUS_RUNTIME_RESOURCE}" PROPERTIES
        OBJECT_DEPENDS "${VITREOUS_RUNTIME_INPUTS}")
endif()

# Note: MUPDF_ROOT used to point at the old ${ARMISTICE_SOURCE_ROOT}/FERRUM/vendor/
# tree (pre-ENGINES restructure) and was wired into target_include_
# directories for fitz.h. With the bridge-DLL split, vitreous.exe never
# sees fitz.h directly -- the bridge is a pure C surface -- so the
# include is unused. Path removed to avoid drift if someone later wires
# it for a real consumer.

set(VITREOUS_SOURCES
    src/main.cpp
    tests/vitreous_logging_test.cpp
    tests/vitreous_window_test.cpp
    tests/vitreous_filmstrip_test.cpp
    tests/vitreous_print_test.cpp
    tests/vitreous_help_preview.cpp
    tests/vitreous_tabs_test.cpp
    src/vitreous_workspace.cpp
    src/vitreous_workspace.h
    src/vitreous_instance.cpp
    src/vitreous_instance.h
    src/print_output.cpp
    src/help_panel.cpp
    src/vitreous_window.cpp
    src/image_canvas.cpp
    src/chameleon.cpp
    src/playlist.cpp
    src/format_registry.cpp
    src/gif_player.cpp
    src/filmstrip.cpp
    src/compare_view.cpp
    src/ratings.cpp
    src/text_preview.cpp
    src/external_link_policy.cpp
    src/syntax_highlighter.cpp
    # toast.cpp removed -- Toast class now lives in armistice_core
    src/model_canvas.cpp
    ${VITREOUS_BRIDGE_RESOURCE}
    ${VITREOUS_RC}
    ${VITREOUS_RUNTIME_RESOURCE}
)

# Always use bridge renderers -- MuPDF and Ghostscript isolated in DLLs
# to avoid harfbuzz symbol conflicts (static) and /MT vs /MD mismatch (dynamic)
list(APPEND VITREOUS_SOURCES src/pdf_renderer_bridge.cpp src/gs_renderer_bridge.cpp
    src/raw_renderer_bridge.cpp src/avif_renderer_bridge.cpp src/heif_renderer_bridge.cpp
    src/djvu_renderer_bridge.cpp src/jxl_renderer_bridge.cpp
    src/embedded_bridge_loader.cpp src/gs_temp_lifecycle.cpp)

# Tier 2: stb/single-header fallback loader (HDR, PSD, QOI, EXR, PCX, PIC)
list(APPEND VITREOUS_SOURCES src/stb_loader.cpp src/stb_impl.c)

add_executable(vitreous WIN32 ${VITREOUS_SOURCES})
if(VITREOUS_RC)
    qt6_add_resources(vitreous vitreous_window_icon
        PREFIX "/vitreous"
        BASE "${CMAKE_CURRENT_BINARY_DIR}"
        FILES "${CMAKE_CURRENT_BINARY_DIR}/vitreous_resolved.ico"
    )
endif()
# The embedded MuPDF bridge isolates its HarfBuzz and CRT from Qt.
target_compile_definitions(vitreous PRIVATE VITREOUS_NO_PDF)
target_link_libraries(vitreous PRIVATE
    armistice_core
    Qt6::Network Qt6::Svg Qt6::SvgWidgets
    Qt6::OpenGL Qt6::OpenGLWidgets Qt6::PrintSupport
    opengl32 dwmapi)
if(WIN32)
    target_link_libraries(vitreous PRIVATE advapi32 ole32 windowscodecs)
endif()

target_include_directories(vitreous PRIVATE
    src
    "${VITREOUS_IMAGE_HEADERS_DIR}"
    "${VITREOUS_MODEL_HEADERS_DIR}"
    ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/include
)

if(VITREOUS_STATIC)
    qt6_import_plugins(vitreous NO_DEFAULT INCLUDE ${vitreous_plugins})
endif()

target_compile_options(vitreous PRIVATE
    /Zc:__cplusplus /permissive- /W3 /utf-8
)

# Focused model-loader contract. OBJ/STL route through the production
# executable; the helper covers ordinary Unicode plus an unprefixed absolute
# Unicode path beyond 260 characters. Production-executable probes drive a
# valid model -> invalid model replacement and corrupt image/document loads.
add_custom_target(vitreous_model_test
    COMMAND $<TARGET_FILE:vitreous> --verify-model
        ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.obj
    COMMAND $<TARGET_FILE:vitreous> --verify-model
        ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl
    COMMAND $<TARGET_FILE:vitreous_model_unicode_test>
        ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl
    COMMAND $<TARGET_FILE:vitreous_model_unicode_test>
        ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl --long
    COMMAND $<TARGET_FILE:vitreous> --verify-model-window-state
        ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl
    COMMAND $<TARGET_FILE:vitreous> --verify-artifact-window-state
    COMMAND $<TARGET_FILE:vitreous> --verify-navigation-focus
    COMMAND $<TARGET_FILE:vitreous> --verify-async-artifact-state
        ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_document.pdf
        ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_animation.gif
    DEPENDS vitreous vitreous_model_unicode_test
    USES_TERMINAL
    VERBATIM
)

# Focused console integrity target. It embeds the same bridge resources as the
# product, validates content-addressed cache repair and every required export,
# exercises Ratings persistence receipts, and locks the advertised model-format
# registry to implemented loaders without booting the GUI.
if(WIN32)
    add_executable(vitreous_model_unicode_test EXCLUDE_FROM_ALL
        tests/vitreous_model_test.cpp
        src/model_canvas.cpp
    )
    target_include_directories(vitreous_model_unicode_test PRIVATE src "${VITREOUS_MODEL_HEADERS_DIR}")
    target_link_libraries(vitreous_model_unicode_test PRIVATE
        Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
        opengl32)
    target_compile_options(vitreous_model_unicode_test PRIVATE
        /Zc:__cplusplus /permissive- /W3 /utf-8)

    add_executable(vitreous_instance_test EXCLUDE_FROM_ALL
        tests/vitreous_instance_test.cpp src/vitreous_instance.cpp src/vitreous_instance.h
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/src/armistice_runtime.cpp)
    target_include_directories(vitreous_instance_test PRIVATE src
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/include)
    target_compile_definitions(vitreous_instance_test PRIVATE ARMISTICE_PORTABLE_DEFAULT=0)
    target_link_libraries(vitreous_instance_test PRIVATE Qt6::Core Qt6::Network advapi32 user32)
    target_compile_options(vitreous_instance_test PRIVATE /Zc:__cplusplus /permissive- /W3 /utf-8)
    add_executable(vitreous_portable_instance_test EXCLUDE_FROM_ALL
        tests/vitreous_portable_instance_test.cpp src/vitreous_instance.cpp src/vitreous_instance.h
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/src/armistice_runtime.cpp)
    target_include_directories(vitreous_portable_instance_test PRIVATE src
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/include)
    target_link_libraries(vitreous_portable_instance_test PRIVATE Qt6::Core Qt6::Network advapi32 user32)
    target_compile_definitions(vitreous_portable_instance_test PRIVATE ARMISTICE_PORTABLE_DEFAULT=0)
    target_compile_options(vitreous_portable_instance_test PRIVATE /Zc:__cplusplus /permissive- /W3 /utf-8)
    add_executable(vitreous_integrity_test EXCLUDE_FROM_ALL
        tests/vitreous_integrity_test.cpp
        src/embedded_bridge_loader.cpp
        src/gs_temp_lifecycle.cpp
        src/ratings.cpp
        src/text_preview.cpp
        src/external_link_policy.cpp
        src/format_registry.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/src/armistice_persistence.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/src/armistice_runtime.cpp
        ${VITREOUS_BRIDGE_RESOURCE}
        ${VITREOUS_RUNTIME_RESOURCE}
    )
    target_include_directories(vitreous_integrity_test PRIVATE
        src
        ${CMAKE_CURRENT_SOURCE_DIR}/../../CORE/include
    )
    target_link_libraries(vitreous_integrity_test PRIVATE Qt6::Core)
    target_compile_definitions(vitreous_integrity_test PRIVATE ARMISTICE_PORTABLE_DEFAULT=0)
    target_compile_options(vitreous_integrity_test PRIVATE
        /Zc:__cplusplus /permissive- /W3 /utf-8
    )
    if(VITREOUS_STATIC AND TARGET Qt6::QOffscreenIntegrationPlugin)
        qt6_import_plugins(vitreous_model_unicode_test NO_DEFAULT INCLUDE Qt6::QOffscreenIntegrationPlugin)
    endif()

    if(BUILD_TESTING)
        # Keep tiny first-party text model fixtures source-only in exports.
        # Their runtime format extensions are staged in the owned build tree;
        # .obj compiled-object admission remains forbidden in source packages.
        file(MAKE_DIRECTORY "${VITREOUS_MODEL_FIXTURE_DIR}")
        foreach(format obj stl)
            configure_file("${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/test_model_${format}.txt"
                "${VITREOUS_MODEL_FIXTURE_DIR}/test_model.${format}" COPYONLY)
        endforeach()
        add_test(NAME vitreous.source_inputs
            COMMAND ${CMAKE_COMMAND}
                "-DVITREOUS_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DTEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/source_input_tests"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vitreous_source_inputs_test.cmake")
        add_test(NAME vitreous.instance COMMAND vitreous_instance_test)
        add_test(NAME vitreous.portable_instance COMMAND vitreous_portable_instance_test)
        set_tests_properties(vitreous.portable_instance PROPERTIES TIMEOUT 35)
        add_test(NAME vitreous.integrity COMMAND vitreous_integrity_test)
        add_test(NAME vitreous.portable_logging COMMAND vitreous --verify-portable-logging)
        add_test(NAME vitreous.filmstrip_lifecycle COMMAND vitreous --verify-filmstrip)
        add_test(NAME vitreous.print_output COMMAND vitreous --verify-print-output)
        add_test(NAME vitreous.help_overlay COMMAND vitreous --verify-help-overlay
            ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_document.pdf)
        add_test(NAME vitreous.tabs COMMAND vitreous --verify-tabs
            ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_document.pdf
            ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl)
        add_test(NAME vitreous.window_runtime COMMAND vitreous --verify-window-runtime
            ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl
            ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_document.pdf)
        add_test(NAME vitreous.model_obj
            COMMAND vitreous --verify-model
                ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.obj)
        add_test(NAME vitreous.model_obj_materials
            COMMAND vitreous_model_unicode_test --obj-materials)
        add_test(NAME vitreous.model_stl
            COMMAND vitreous --verify-model
                ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl)
        add_test(NAME vitreous.model_stl_unicode
            COMMAND vitreous_model_unicode_test
                ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl)
        add_test(NAME vitreous.model_stl_unicode_long
            COMMAND vitreous_model_unicode_test
                ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl --long)
        add_test(NAME vitreous.model_failure_window_state
            COMMAND vitreous --verify-model-window-state
                ${VITREOUS_MODEL_FIXTURE_DIR}/test_model.stl)
        add_test(NAME vitreous.artifact_failure_window_state
            COMMAND vitreous --verify-artifact-window-state)
        add_test(NAME vitreous.navigation_focus
            COMMAND vitreous --verify-navigation-focus)
        add_test(NAME vitreous.file_selection
            COMMAND vitreous --verify-file-selection)
        add_test(NAME vitreous.async_artifact_generation
            COMMAND vitreous --verify-async-artifact-state
                ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_document.pdf
                ${CMAKE_CURRENT_SOURCE_DIR}/test_files/test_animation.gif)
        set(VITREOUS_TEST_RUNTIME_DIR
            "${CMAKE_CURRENT_BINARY_DIR}/test_runtime")
        file(MAKE_DIRECTORY
            "${VITREOUS_TEST_RUNTIME_DIR}/localappdata"
            "${VITREOUS_TEST_RUNTIME_DIR}/appdata"
            "${VITREOUS_TEST_RUNTIME_DIR}/temp")
        set(VITREOUS_QUALITY_TESTS
            vitreous.source_inputs
            vitreous.instance
            vitreous.portable_instance
            vitreous.integrity
            vitreous.portable_logging
            vitreous.filmstrip_lifecycle
            vitreous.print_output
            vitreous.help_overlay
            vitreous.tabs
            vitreous.window_runtime
            vitreous.model_obj
            vitreous.model_obj_materials
            vitreous.model_stl
            vitreous.model_stl_unicode
            vitreous.model_stl_unicode_long
            vitreous.model_failure_window_state
            vitreous.artifact_failure_window_state
            vitreous.navigation_focus
            vitreous.file_selection
            vitreous.async_artifact_generation)
        set_tests_properties(${VITREOUS_QUALITY_TESTS} PROPERTIES
            TIMEOUT 30
            ENVIRONMENT
                "VITREOUS_BRIDGE_CACHE_ROOT=${VITREOUS_TEST_RUNTIME_DIR}/localappdata;LOCALAPPDATA=${VITREOUS_TEST_RUNTIME_DIR}/localappdata;APPDATA=${VITREOUS_TEST_RUNTIME_DIR}/appdata;TEMP=${VITREOUS_TEST_RUNTIME_DIR}/temp;TMP=${VITREOUS_TEST_RUNTIME_DIR}/temp"
            # Dynamic Qt tests must be runnable from CTest without a bare EXE
            # launch that triggers Windows' Qt6Gui.dll system-error dialog.
            ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")

        set_tests_properties(vitreous.portable_instance PROPERTIES TIMEOUT 35)
        # This helper probes decoded model data without constructing a native window.
        set_property(TEST vitreous.model_obj_materials vitreous.model_stl_unicode
            vitreous.model_stl_unicode_long APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

        # One explicit build-and-test entry prevents a registered-but-unbuilt
        # CTest suite. It is intentionally opt-in so ordinary product builds
        # do not require an interactive desktop or mutate a user cache.
        add_custom_target(vitreous_quality_gate
            COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
            DEPENDS vitreous
                    vitreous_integrity_test
                    vitreous_instance_test
                    vitreous_portable_instance_test
                    vitreous_model_unicode_test
            USES_TERMINAL
            VERBATIM)
    endif()
endif()
