# Shared source-build discovery. A normal CMake build never publishes to EXE
# or shared inference runtime directories; registered release entries opt in.
include_guard(GLOBAL)

get_filename_component(_armistice_source_root
    "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(ARMISTICE_SOURCE_ROOT "${_armistice_source_root}" CACHE PATH
    "Root of the ARMISTICE source checkout")
option(ARMISTICE_PUBLISH_ARTIFACTS
    "Publish fleet sidecars and shared runtimes (release workflow only)" OFF)
option(ARMISTICE_CANONICAL_PATH_FALLBACK
    "Allow canonical runtime discovery after executable-relative lookup" OFF)


# Public source-copy profile only; canonical/installed builds retain OFF.
option(ARMISTICE_PUBLIC_BUILD_PATHS
    "Remap app-owned source/build paths in public MSVC binaries" OFF)
if(ARMISTICE_PUBLIC_BUILD_PATHS)
    if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        message(FATAL_ERROR "ARMISTICE_PUBLIC_BUILD_PATHS currently requires Windows MSVC.")
    endif()
    # A compiler that ignores /pathmap must fail this real __FILE__ probe.
    # Remap generated sources too, while keeping real build directories private.
    include(CMakePushCheckState)
    include(CheckCXXSourceCompiles)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_FLAGS
        "/experimental:deterministic \"/pathmap:${CMAKE_BINARY_DIR}=armistice-build\"")
    unset(ARMISTICE_PUBLIC_PATHMAP_WORKS CACHE)
    check_cxx_source_compiles(
        "constexpr char path[] = __FILE__; static_assert(path[0]=='a' && path[1]=='r' && path[2]=='m' && path[3]=='i', \"MSVC /pathmap did not rewrite the generated source path\"); int main(){return 0;}"
        ARMISTICE_PUBLIC_PATHMAP_WORKS)
    cmake_pop_check_state()
    if(NOT ARMISTICE_PUBLIC_PATHMAP_WORKS)
        message(FATAL_ERROR "Public path remapping is unsupported or ineffective with this compiler; use a compatible MSVC toolchain.")
    endif()
    add_compile_options(
        "$<$<OR:$<COMPILE_LANG_AND_ID:C,MSVC>,$<COMPILE_LANG_AND_ID:CXX,MSVC>>:/experimental:deterministic>"
        "$<$<OR:$<COMPILE_LANG_AND_ID:C,MSVC>,$<COMPILE_LANG_AND_ID:CXX,MSVC>>:/pathmap:${ARMISTICE_SOURCE_ROOT}=armistice-source>"
        "$<$<OR:$<COMPILE_LANG_AND_ID:C,MSVC>,$<COMPILE_LANG_AND_ID:CXX,MSVC>>:/pathmap:${CMAKE_BINARY_DIR}=armistice-build>")
endif()

# A macro deliberately leaves the selected prefix in the consuming directory.
# Explicit Qt6_DIR, CMAKE_PREFIX_PATH, and their environment forms win over
# repository-local SDK fallbacks. CMAKE_PREFIX_PATH can contain several roots.
macro(armistice_select_qt static_qt)
    if(NOT Qt6_DIR AND NOT CMAKE_PREFIX_PATH
       AND NOT DEFINED ENV{Qt6_DIR} AND NOT DEFINED ENV{CMAKE_PREFIX_PATH})
        if(${static_qt})
            set(_armistice_qt_fallback "${ARMISTICE_SOURCE_ROOT}/FERRUM/ENGINES/qt6_static")
        else()
            set(_armistice_qt_fallback "${ARMISTICE_SOURCE_ROOT}/FERRUM/ENGINES/qt6/6.8.3/msvc2022_64")
        endif()
        if(EXISTS "${_armistice_qt_fallback}/lib/cmake/Qt6/Qt6Config.cmake")
            set(CMAKE_PREFIX_PATH "${_armistice_qt_fallback}")
        endif()
    endif()
endmacro()

macro(armistice_capture_qt_prefix)
    if(NOT Qt6_DIR OR NOT EXISTS "${Qt6_DIR}/Qt6Config.cmake")
        message(FATAL_ERROR "Qt6 package directory is unavailable. Set Qt6_DIR or CMAKE_PREFIX_PATH.")
    endif()
    get_filename_component(ARMISTICE_QT_ROOT "${Qt6_DIR}/../../.." ABSOLUTE)
endmacro()

# Build-tree staging keeps CPU/GPU and llama/diffusion namespaces disjoint.
# The release path remains byte-for-byte compatible with the fleet registry.
macro(armistice_inference_runtime_dirs flavor)
    if(ARMISTICE_PUBLISH_ARTIFACTS)
        if("${flavor}" STREQUAL "cpu")
            set(ARMISTICE_MIND_BIN "${ARMISTICE_LLAMA_ROOT}/bin_cpu")
            set(ARMISTICE_DIFFUSION_BIN "${ARMISTICE_SD_ROOT}/bin_cpu")
        else()
            set(ARMISTICE_MIND_BIN "${ARMISTICE_LLAMA_ROOT}/bin")
            set(ARMISTICE_DIFFUSION_BIN "${ARMISTICE_SD_ROOT}/bin")
        endif()
    else()
        set(ARMISTICE_MIND_BIN "${CMAKE_BINARY_DIR}/runtime/${flavor}/llama")
        set(ARMISTICE_DIFFUSION_BIN "${CMAKE_BINARY_DIR}/runtime/${flavor}/diffusion")
    endif()
endmacro()
