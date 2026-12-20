cmake_minimum_required(VERSION 3.21)
project(ArmisticeCore LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/armistice_source_config.cmake")
set(ARMISTICE_CORE_RESOURCE_PROFILE "EXTERNAL" CACHE STRING
    "CORE resources: PRIVATE embeds local corpus; EXTERNAL omits it; PUBLIC_SAMPLE embeds only a pinned reviewed sample")
set_property(CACHE ARMISTICE_CORE_RESOURCE_PROFILE PROPERTY STRINGS PRIVATE EXTERNAL PUBLIC_SAMPLE)
if(NOT ARMISTICE_CORE_RESOURCE_PROFILE MATCHES "^(PRIVATE|EXTERNAL|PUBLIC_SAMPLE)$")
    message(FATAL_ERROR "ARMISTICE_CORE_RESOURCE_PROFILE must be PRIVATE, EXTERNAL or PUBLIC_SAMPLE.")
endif()
option(ARMISTICE_PORTABLE_DEFAULT "Keep application-owned runtime state beside the executable" OFF)
armistice_select_qt(FALSE)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg SvgWidgets)

# ── BICAMERAL MIND (llama.cpp wrapper) ──
# Opt-in per consumer. PRIMAL sets this ON; Officina and other
# non-AI apps leave it OFF so they don't pay the llama.cpp build cost.
option(ARMISTICE_MIND          "Build armistice_mind (llama.cpp wrapper)"   OFF)
option(ARMISTICE_MIND_CUDA     "Enable CUDA backend in llama.cpp (needs toolkit)" OFF)
option(ARMISTICE_MIND_VULKAN   "Enable Vulkan backend in llama.cpp (needs SDK)"   OFF)
option(ARMISTICE_MIND_NCCL     "Enable NCCL multi-GPU support in llama.cpp"       OFF)
option(ARMISTICE_MIND_CCACHE   "Use ccache for llama.cpp compilation"             OFF)
set(ARMISTICE_LLAMA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../ENGINES/llama_cpp"
    CACHE PATH "Path to vendored llama.cpp")

# ── DIFFUSION (stable-diffusion.cpp wrapper) ──
# Sister project to llama.cpp from leejet, recently brought into the
# ggml-org family. Lets us generate character portraits through the
# same backend without an A1111 dependency. OVERSEER turns this ON.
# Built as a delay-loaded stable-diffusion.dll. Mind and Diffusion share one
# vendored llama.cpp ggml target so a combined process never sees two
# incompatible DLL families with the same basenames.
option(ARMISTICE_DIFFUSION      "Build armistice_diffusion (stable-diffusion.cpp wrapper)" OFF)
option(ARMISTICE_DIFFUSION_CUDA "Enable CUDA backend in stable-diffusion.cpp"              OFF)
set(ARMISTICE_SD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../ENGINES/sd_cpp"
    CACHE PATH "Path to vendored stable-diffusion.cpp")

if(ARMISTICE_MIND OR ARMISTICE_DIFFUSION)
    if(NOT EXISTS "${ARMISTICE_LLAMA_ROOT}/CMakeLists.txt")
        message(FATAL_ERROR
            "ARMISTICE_MIND or ARMISTICE_DIFFUSION is ON, but the canonical "
            "llama.cpp/ggml tree was not found at ${ARMISTICE_LLAMA_ROOT}.")
    endif()
    # Tell llama.cpp's CMake we are consuming it as a subproject.
    set(LLAMA_STANDALONE OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_SERVER   OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_COMMON   OFF CACHE BOOL "" FORCE)
    set(LLAMA_CURL           OFF CACHE BOOL "" FORCE)
    set(GGML_CCACHE          ${ARMISTICE_MIND_CCACHE} CACHE BOOL "" FORCE)
    set(GGML_CUDA_NCCL       ${ARMISTICE_MIND_NCCL} CACHE BOOL "" FORCE)

    # Shared libs: llama/ggml build as DLLs. Diffusion-only consumers also
    # instantiate this project (EXCLUDE_FROM_ALL) so sd_cpp reuses exactly the
    # same ggml target instead of compiling a second, same-named ABI family.
    set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
    set(GGML_BACKEND_DL   OFF CACHE BOOL "" FORCE)

    # Older diffusion-only build trees cached libm as MATH_LIBRARY-NOTFOUND.
    # llama.cpp treats a merely-defined value as linkable, while MSVC has no
    # separate libm. Clear that stale upstream cache entry during migration.
    if(WIN32)
        unset(MATH_LIBRARY CACHE)
        unset(MATH_LIBRARY)
    endif()

    # stable-diffusion.cpp requires tensor names >= 128. Apply the definition
    # before either upstream subproject is added so llama, ggml, and sd_cpp all
    # agree on the public ggml_tensor layout.
    add_compile_definitions(GGML_MAX_NAME=128)

    # ggml backend selection.
    if(ARMISTICE_MIND_CUDA OR ARMISTICE_DIFFUSION_CUDA)
        set(GGML_CUDA ON CACHE BOOL "" FORCE)
        message(STATUS "[armistice_ggml] canonical CUDA backend enabled")
    endif()
    if(ARMISTICE_MIND_VULKAN)
        set(GGML_VULKAN ON CACHE BOOL "" FORCE)
        message(STATUS "[armistice_mind] Vulkan backend enabled")
    endif()
    if(NOT ARMISTICE_MIND_CUDA AND NOT ARMISTICE_DIFFUSION_CUDA
       AND NOT ARMISTICE_MIND_VULKAN)
        message(STATUS "[armistice_ggml] CPU-only build (no GPU backend selected)")
    endif()

    # CI/service accounts can legitimately differ from the checkout owner.
    # Trust only the explicitly configured vendored tree, and only while its
    # CMake project queries Git metadata; never alter the user's Git config.
    set(_arm_git_count_was_set FALSE)
    if(DEFINED ENV{GIT_CONFIG_COUNT})
        set(_arm_git_count_was_set TRUE)
        set(_arm_git_count_previous "$ENV{GIT_CONFIG_COUNT}")
    endif()
    if("$ENV{GIT_CONFIG_COUNT}" MATCHES "^[0-9]+$")
        set(_arm_git_config_index "$ENV{GIT_CONFIG_COUNT}")
    else()
        set(_arm_git_config_index 0)
    endif()
    math(EXPR _arm_git_config_count "${_arm_git_config_index} + 1")
    set(ENV{GIT_CONFIG_COUNT} "${_arm_git_config_count}")
    set("ENV{GIT_CONFIG_KEY_${_arm_git_config_index}}" "safe.directory")
    set("ENV{GIT_CONFIG_VALUE_${_arm_git_config_index}}" "${ARMISTICE_LLAMA_ROOT}")

    set(_arm_policy_scope FALSE)
    if(POLICY CMP0194)
        cmake_policy(PUSH)
        # ggml enables ASM unconditionally but supplies no Windows assembler
        # sources. Preserve CMake's documented compatibility behavior at this
        # vendor boundary.
        cmake_policy(SET CMP0194 OLD)
        set(_arm_policy_scope TRUE)
    endif()

    # ggml opens its own project() scope, which emits a CMake developer notice
    # for the deliberate CMP0194 compatibility choice above. Silence developer
    # notices only while configuring this trusted vendor subtree. A normal
    # variable masks (but never mutates) any caller cache entry, and the
    # effective caller value is restored immediately afterward.
    set(_arm_suppress_dev_warnings_was_set FALSE)
    if(DEFINED CMAKE_SUPPRESS_DEVELOPER_WARNINGS)
        set(_arm_suppress_dev_warnings_was_set TRUE)
        set(_arm_suppress_dev_warnings_previous
            "${CMAKE_SUPPRESS_DEVELOPER_WARNINGS}")
    endif()
    set(CMAKE_SUPPRESS_DEVELOPER_WARNINGS TRUE)
    add_subdirectory("${ARMISTICE_LLAMA_ROOT}"
                     "${CMAKE_BINARY_DIR}/llama_cpp_build" EXCLUDE_FROM_ALL)
    if(_arm_suppress_dev_warnings_was_set)
        set(CMAKE_SUPPRESS_DEVELOPER_WARNINGS
            "${_arm_suppress_dev_warnings_previous}")
    else()
        unset(CMAKE_SUPPRESS_DEVELOPER_WARNINGS)
    endif()
    if(_arm_policy_scope)
        cmake_policy(POP)
    endif()

    unset("ENV{GIT_CONFIG_KEY_${_arm_git_config_index}}")
    unset("ENV{GIT_CONFIG_VALUE_${_arm_git_config_index}}")
    if(_arm_git_count_was_set)
        set(ENV{GIT_CONFIG_COUNT} "${_arm_git_count_previous}")
    else()
        unset(ENV{GIT_CONFIG_COUNT})
    endif()

    # Keep upstream diagnostics from drowning product diagnostics. These are
    # deliberately target-local; ARMISTICE sources retain their full warnings.
    if(MSVC AND TARGET llama)
        target_compile_options(llama PRIVATE /wd4244)
    endif()
    if(TARGET ggml-cuda)
        target_compile_options(ggml-cuda PRIVATE
            "$<$<COMPILE_LANGUAGE:CUDA>:-diag-suppress=177>"
            "$<$<COMPILE_LANGUAGE:CUDA>:-diag-suppress=221>"
            "$<$<COMPILE_LANGUAGE:CUDA>:-diag-suppress=550>")
    endif()
endif()

# ── stable-diffusion.cpp (consumed when ARMISTICE_DIFFUSION=ON) ──
# Built with SD_BUILD_SHARED_LIBS=ON and linked to the canonical ggml target
# created above. Examples + WebP + WebM are OFF (we only need the library).
if(ARMISTICE_DIFFUSION)
    if(NOT EXISTS "${ARMISTICE_SD_ROOT}/CMakeLists.txt")
        message(FATAL_ERROR
            "ARMISTICE_DIFFUSION=ON but stable-diffusion.cpp not found at "
            "${ARMISTICE_SD_ROOT}. Clone leejet/stable-diffusion.cpp into "
            "FERRUM/ENGINES/sd_cpp/ first.")
    endif()
    set(SD_BUILD_SHARED_LIBS ON  CACHE BOOL "" FORCE)
    set(SD_BUILD_EXAMPLES    OFF CACHE BOOL "" FORCE)
    # stable-diffusion.dll imports the shared canonical ggml DLLs. Stage those
    # same target artifacts beside it; Diffusion-only EIDOLON and combined
    # Mind+Diffusion OVERSEER therefore consume byte-identical ggml families.
    set(SD_BUILD_SHARED_GGML_LIB ON  CACHE BOOL "" FORCE)
    set(SD_USE_SYSTEM_GGML   OFF CACHE BOOL "" FORCE)
    set(SD_WEBP              OFF CACHE BOOL "" FORCE)
    set(SD_WEBM              OFF CACHE BOOL "" FORCE)
    if(ARMISTICE_DIFFUSION_CUDA)
        set(SD_CUDA          ON  CACHE BOOL "" FORCE)
        message(STATUS "[armistice_diffusion] CUDA backend enabled")
    endif()

    add_subdirectory("${ARMISTICE_SD_ROOT}"
                     "${CMAKE_BINARY_DIR}/sd_cpp_build" EXCLUDE_FROM_ALL)
endif()

# ── ARMISTICE CORE LIBRARY ──
# Shared infrastructure for all ARMISTICE C++ applications:
#   - Theme (palette, colors, fonts, stylesheets)
#   - Chrome (frameless window, title bar, alchemical buttons, cosmo glyph)
#   - Anim (minimize/maximize/restore crossfade animations)
#   - Launcher (phyllotactic bloom splash screen)

add_library(armistice_core STATIC
    src/armistice_bootstrap.cpp
    src/armistice_paths.cpp
    src/armistice_runtime.cpp
    src/armistice_accessibility.cpp
    src/armistice_persistence.cpp
    src/armistice_output_plan.cpp
    src/armistice_media_transcode.cpp
    src/armistice_translexicon.cpp
    src/armistice_theme.cpp
    src/armistice_chrome.cpp
    src/armistice_anim.cpp
    src/armistice_motion.cpp
    src/armistice_native.cpp
    src/armistice_launcher.cpp
    src/armistice_toast.cpp
    src/armistice_widgets.cpp
    src/armistice_static_markdown.cpp
    src/armistice_spinner.cpp
    src/armistice_render.cpp
    src/armistice_logging.cpp
    src/armistice_lifecycle.cpp
    src/armistice_startup_trace.cpp
    # ── Utility register chassis (7zip-class single-purpose tools:
    # drop well + job thread + AUTO_JOB headless hook). 2026-06-12.
    src/armistice_utility.cpp
    # Vault path helpers -- pure string/env logic, no llama dep, used
    # by both Mind-flavored apps (Oracle/Simulacra/Overseer) and Mind-
    # less ones (Eidolon -- image &amp; motion gen via ComfyUI + Diffusion). Compiled
    # unconditionally so ARMISTICE_DIFFUSION=ON / ARMISTICE_MIND=OFF
    # still resolves the GGUF vault correctly.
    src/mind/gguf_paths.cpp
    src/armistice_async.cpp
    src/armistice_dialog.cpp
    # ── armistice::card ── V2 character-card read+write (shared by
    # Simulacra/Overseer; pure-data, no Q_OBJECT, no AUTOMOC).
    src/card/character_card.cpp
    # Headers with Q_OBJECT must be listed for AUTOMOC
    include/armistice/armistice_chrome.h
    include/armistice/armistice_launcher.h
    include/armistice/armistice_toast.h
    include/armistice/armistice_widgets.h
    include/armistice/armistice_spinner.h
    include/armistice/armistice_async.h
    include/armistice/armistice_dialog.h
    include/armistice/armistice_utility.h
    include/armistice/armistice_media_transcode.h
)

target_include_directories(armistice_core PUBLIC include)
option(ARMISTICE_QA_HOOKS "Enable local desktop QA automation" OFF)
target_compile_definitions(armistice_core PUBLIC ARMISTICE_QA_HOOKS=$<BOOL:${ARMISTICE_QA_HOOKS}>)
target_compile_definitions(armistice_core PRIVATE
    ARMISTICE_CANONICAL_PATH_FALLBACK=$<BOOL:${ARMISTICE_CANONICAL_PATH_FALLBACK}>
    ARMISTICE_PORTABLE_DEFAULT=$<BOOL:${ARMISTICE_PORTABLE_DEFAULT}>
    ARMISTICE_PUBLIC_SAMPLE=$<STREQUAL:${ARMISTICE_CORE_RESOURCE_PROFILE},PUBLIC_SAMPLE>)

target_link_libraries(armistice_core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Svg Qt6::SvgWidgets
)

target_compile_options(armistice_core PRIVATE
    /Zc:__cplusplus /permissive- /W4 /utf-8
)

# Keep the precompiled headers private to CORE.
target_precompile_headers(armistice_core PRIVATE
    <QString> <QStringList> <QFileInfo> <QDir> <QSettings> <QJsonObject>
    <QApplication> <QWidget> <QMainWindow> <QPainter> <QLabel> <QPushButton>
    <QLayout> <QTimer> <QEvent> <QPointer>
)

include(CTest)
if(BUILD_TESTING)
    # This test deliberately compiles the resolver against QtCore alone. It
    # cannot acquire corpus resources or inference backends through CORE.
    add_executable(armistice_paths_test
        tests/armistice_paths_test.cpp src/armistice_paths.cpp src/armistice_runtime.cpp)
    target_include_directories(armistice_paths_test PRIVATE include)
    target_compile_definitions(armistice_paths_test PRIVATE
        ARMISTICE_CANONICAL_PATH_FALLBACK=$<BOOL:${ARMISTICE_CANONICAL_PATH_FALLBACK}>)
    target_link_libraries(armistice_paths_test PRIVATE Qt6::Core)
    target_compile_options(armistice_paths_test PRIVATE /utf-8 /W4)
    # Static consumers select their CRT after add_subdirectory(CORE), so
    # resolve the final CORE property at generate time rather than guessing.
    set_property(TARGET armistice_paths_test PROPERTY MSVC_RUNTIME_LIBRARY
        "$<IF:$<BOOL:$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>>,$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>,MultiThreaded$<$<CONFIG:Debug>:Debug>DLL>")
    add_test(NAME core.runtime_paths COMMAND armistice_paths_test)
    set_tests_properties(core.runtime_paths PROPERTIES TIMEOUT 30
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    # Canonical release entries may build an explicit product-target list.
    add_dependencies(armistice_core armistice_paths_test)

    add_executable(armistice_portable_runtime_test
        tests/armistice_portable_runtime_test.cpp src/armistice_runtime.cpp src/armistice_paths.cpp
        src/armistice_logging.cpp)
    target_include_directories(armistice_portable_runtime_test PRIVATE include)
    target_link_libraries(armistice_portable_runtime_test PRIVATE Qt6::Core)
    target_compile_options(armistice_portable_runtime_test PRIVATE /utf-8 /W4)
    target_compile_definitions(armistice_portable_runtime_test PRIVATE
        ARMISTICE_CANONICAL_PATH_FALLBACK=0 ARMISTICE_PORTABLE_DEFAULT=0 ARMISTICE_PUBLIC_SAMPLE=1)
    set_property(TARGET armistice_portable_runtime_test PROPERTY MSVC_RUNTIME_LIBRARY
        "$<IF:$<BOOL:$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>>,$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>,MultiThreaded$<$<CONFIG:Debug>:Debug>DLL>")
    add_test(NAME core.portable_runtime COMMAND armistice_portable_runtime_test)
    set_tests_properties(core.portable_runtime PROPERTIES TIMEOUT 30
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_dependencies(armistice_core armistice_portable_runtime_test)
endif()

# ── EMBEDDED DATA (Translexicon tablet) ──
# The Translexicon is the canonical entity catalog; apps like prognosticator,
# telesma, and void_surfer need it at runtime. When the exe ships as a lone
# onefile distributable (no sibling CODEX/ directory), the on-disk resolver in
# armistice_translexicon.cpp::resolvePath() comes up empty. So we embed a copy
# of the corpus directly into armistice_core via qrc.
#
# HERMETIC EASTER EGG: instead of embedding the plain Translexicon.txt, each
# build freshly stamps it into its alchemical-tablet form (base64 -> glyphs
# U+1F701..U+1F741, square-padded with U+1F741, wrapped as a JSON array of
# row strings — mirror of ANIMA/TOOLS/cipher.py::encode_file_to_alchemical_tablet).
# Resource compression is disabled so the glyph grid stays visible to anyone
# running `strings -e l` or a hex editor against the exe. Runtime decode is
# transparent: armistice_translexicon.cpp::load() detects the .tablet suffix
# and calls tabletDecode() to recover the plaintext.
#
# The resource is accessed as ":/armistice/Translexicon.tablet". Because
# armistice_core is a STATIC library, the resource's auto-registration symbol
# may be dropped by the linker if nothing else in the generated qrc_*.cpp is
# referenced; armistice_translexicon.cpp::load() explicitly forces registration
# via Q_INIT_RESOURCE(armistice_core) on first call.
set(_armistice_corpus_resource "")
set(_armistice_sample_resource "")
if(ARMISTICE_CORE_RESOURCE_PROFILE STREQUAL "PRIVATE")
    set(TRANSLEX_SRC "${ARMISTICE_SOURCE_ROOT}/CODEX/Translexicon.txt" CACHE FILEPATH "Translexicon source to embed")
    set(TRANSLEX_TAB "${CMAKE_CURRENT_BINARY_DIR}/Translexicon.tablet")
    set(TABLET_STAMP "${ARMISTICE_SOURCE_ROOT}/ANIMA/WORKBENCH/tablet_stamp.py" CACHE FILEPATH "Tablet encoder script")
    if(ARMISTICE_PY AND NOT Python3_EXECUTABLE)
        set(Python3_EXECUTABLE "${ARMISTICE_PY}")
    elseif(NOT Python3_EXECUTABLE AND EXISTS "${ARMISTICE_SOURCE_ROOT}/ANIMA/ARCHIVE/bin/python/python.exe")
        set(Python3_EXECUTABLE "${ARMISTICE_SOURCE_ROOT}/ANIMA/ARCHIVE/bin/python/python.exe")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(ARMISTICE_PY "${Python3_EXECUTABLE}")
    foreach(_input IN ITEMS TRANSLEX_SRC TABLET_STAMP)
        if(NOT EXISTS "${${_input}}")
            message(FATAL_ERROR "Missing ${_input}: ${${_input}}. Supply -D${_input}=<file>, or select ARMISTICE_CORE_RESOURCE_PROFILE=EXTERNAL for a build without embedded corpus data.")
        endif()
    endforeach()

    add_custom_command(
        OUTPUT  "${TRANSLEX_TAB}"
        COMMAND "${ARMISTICE_PY}" "${TABLET_STAMP}" "${TRANSLEX_SRC}" "${TRANSLEX_TAB}"
        DEPENDS "${TRANSLEX_SRC}" "${TABLET_STAMP}"
        COMMENT "[armistice_core] Stamping Translexicon tablet (hermetic form)"
        VERBATIM
    )
    set_source_files_properties("${TRANSLEX_TAB}" PROPERTIES GENERATED TRUE)
    set(_armistice_corpus_resource "    <file alias=\"Translexicon.tablet\" compress-algo=\"none\">Translexicon.tablet</file>\n")
elseif(ARMISTICE_CORE_RESOURCE_PROFILE STREQUAL "PUBLIC_SAMPLE")
    set(ARMISTICE_PUBLIC_SAMPLE_FILE "" CACHE FILEPATH "Explicit reviewed public sample; never defaults to private corpus")
    set(ARMISTICE_PUBLIC_SAMPLE_SHA256 "" CACHE STRING "Expected SHA256 of the reviewed sample")
    if(NOT IS_ABSOLUTE "${ARMISTICE_PUBLIC_SAMPLE_FILE}" OR
       NOT EXISTS "${ARMISTICE_PUBLIC_SAMPLE_FILE}" OR
       IS_DIRECTORY "${ARMISTICE_PUBLIC_SAMPLE_FILE}" OR
       IS_SYMLINK "${ARMISTICE_PUBLIC_SAMPLE_FILE}")
        message(FATAL_ERROR "PUBLIC_SAMPLE requires an explicit absolute, regular ARMISTICE_PUBLIC_SAMPLE_FILE.")
    endif()
    string(LENGTH "${ARMISTICE_PUBLIC_SAMPLE_SHA256}" _sample_hash_length)
    if(NOT _sample_hash_length EQUAL 64 OR NOT ARMISTICE_PUBLIC_SAMPLE_SHA256 MATCHES "^[0-9a-fA-F]+$")
        message(FATAL_ERROR "PUBLIC_SAMPLE requires ARMISTICE_PUBLIC_SAMPLE_SHA256 from its reviewed manifest.")
    endif()
    file(SIZE "${ARMISTICE_PUBLIC_SAMPLE_FILE}" _sample_size)
    file(SHA256 "${ARMISTICE_PUBLIC_SAMPLE_FILE}" _sample_hash)
    string(TOLOWER "${ARMISTICE_PUBLIC_SAMPLE_SHA256}" _expected_sample_hash)
    if(_sample_size GREATER 65536 OR _sample_size EQUAL 0 OR NOT _sample_hash STREQUAL _expected_sample_hash)
        message(FATAL_ERROR "PUBLIC_SAMPLE is empty, exceeds 64 KiB, or differs from its reviewed SHA256.")
    endif()
    configure_file("${ARMISTICE_PUBLIC_SAMPLE_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/translexicon_sample.txt" COPYONLY)
    set(_armistice_sample_resource "    <file alias=\"translexicon_sample.txt\" compress-algo=\"none\">translexicon_sample.txt</file>\n")
endif()

# Generate a qrc that pins compress-algo="none" on the tablet so the glyphs
# survive into the binary verbatim (required for the easter-egg readability).
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/armistice_core.qrc"
"<!DOCTYPE RCC>
<RCC version=\"1.0\">
  <qresource prefix=\"/armistice\">
${_armistice_corpus_resource}${_armistice_sample_resource}    <file alias=\"fonts/Inter_400Regular.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_400Regular.ttf</file>
    <file alias=\"fonts/Inter_500Medium.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_500Medium.ttf</file>
    <file alias=\"fonts/Inter_600SemiBold.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_600SemiBold.ttf</file>
    <file alias=\"fonts/Inter_700Bold.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_700Bold.ttf</file>
    <file alias=\"fonts/Inter_800ExtraBold.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_800ExtraBold.ttf</file>
    <file alias=\"fonts/Inter_900Black.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_900Black.ttf</file>
    <file alias=\"fonts/Cinzel_700Bold.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Cinzel_700Bold.ttf</file>
    <file alias=\"fonts/JetBrainsMono_400Regular.ttf\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/JetBrainsMono_400Regular.ttf</file>
    <file alias=\"fonts/Cinzel_OFL.txt\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Cinzel_OFL.txt</file>
    <file alias=\"fonts/JetBrainsMono_OFL.txt\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/JetBrainsMono_OFL.txt</file>
    <file alias=\"fonts/Inter_OFL.txt\">${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter_OFL.txt</file>
    <file alias=\"cursors/cosmo_busy.ani\">${CMAKE_CURRENT_SOURCE_DIR}/resources/cursors/cosmo_busy.ani</file>
  </qresource>
</RCC>
")
qt6_add_resources(ARMISTICE_CORE_RES
    "${CMAKE_CURRENT_BINARY_DIR}/armistice_core.qrc"
)
set_source_files_properties(${ARMISTICE_CORE_RES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_sources(armistice_core PRIVATE ${ARMISTICE_CORE_RES})

if(BUILD_TESTING)
    # Inspect the actual compiled qrc without opening an application window.
    add_executable(armistice_resource_profile_test
        tests/armistice_resource_profile_test.cpp ${ARMISTICE_CORE_RES})
    target_link_libraries(armistice_resource_profile_test PRIVATE Qt6::Core)
    target_compile_options(armistice_resource_profile_test PRIVATE /utf-8 /W4)
    target_compile_definitions(armistice_resource_profile_test PRIVATE
        ARMISTICE_EXPECT_EMBEDDED_CORPUS=$<STREQUAL:${ARMISTICE_CORE_RESOURCE_PROFILE},PRIVATE>
        ARMISTICE_EXPECT_PUBLIC_SAMPLE=$<STREQUAL:${ARMISTICE_CORE_RESOURCE_PROFILE},PUBLIC_SAMPLE>
        ARMISTICE_EXPECT_SAMPLE_SHA256="${ARMISTICE_PUBLIC_SAMPLE_SHA256}")
    set_property(TARGET armistice_resource_profile_test PROPERTY MSVC_RUNTIME_LIBRARY
        "$<IF:$<BOOL:$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>>,$<TARGET_PROPERTY:armistice_core,MSVC_RUNTIME_LIBRARY>,MultiThreaded$<$<CONFIG:Debug>:Debug>DLL>")
    add_test(NAME core.resource_profile COMMAND armistice_resource_profile_test)
    set_tests_properties(core.resource_profile PROPERTIES TIMEOUT 30
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_dependencies(armistice_core armistice_resource_profile_test)
endif()

# The two inference backends intentionally use separate runtime directories,
# but their ggml DLL basenames overlap. GPU and CPU graphs must also remain
# physically separate: a CPU executable cannot safely consume a later CUDA
# publication whose transitive runtime directory was never registered.
if(ARMISTICE_MIND OR ARMISTICE_DIFFUSION)
    if(ARMISTICE_MIND_CUDA OR ARMISTICE_DIFFUSION_CUDA OR ARMISTICE_MIND_VULKAN)
        set(_ARMISTICE_GGML_FLAVOR "gpu")
    else()
        set(_ARMISTICE_GGML_FLAVOR "cpu")
    endif()
    armistice_inference_runtime_dirs("${_ARMISTICE_GGML_FLAVOR}")
    message(STATUS
        "[armistice_ggml] isolated ${_ARMISTICE_GGML_FLAVOR} runtime: ${ARMISTICE_MIND_BIN}")
endif()

# The secure Windows search policy intentionally excludes PATH. Resolve the
# CUDA redistributable directory at configure time and make it an explicit,
# checked user directory for Mind/Diffusion. CUDA 13's Windows packages place
# cublas beside its transitive cublasLt dependency under bin/x64.
if(ARMISTICE_MIND_CUDA OR ARMISTICE_DIFFUSION_CUDA)
    set(_ARMISTICE_CUDA_BIN_CANDIDATES)
    if(CUDAToolkit_BIN_DIR)
        list(APPEND _ARMISTICE_CUDA_BIN_CANDIDATES
            "${CUDAToolkit_BIN_DIR}/x64"
            "${CUDAToolkit_BIN_DIR}")
    endif()
    if(CMAKE_CUDA_COMPILER)
        get_filename_component(_ARMISTICE_NVCC_BIN "${CMAKE_CUDA_COMPILER}" DIRECTORY)
        list(APPEND _ARMISTICE_CUDA_BIN_CANDIDATES
            "${_ARMISTICE_NVCC_BIN}/x64"
            "${_ARMISTICE_NVCC_BIN}")
    endif()
    list(REMOVE_DUPLICATES _ARMISTICE_CUDA_BIN_CANDIDATES)

    unset(ARMISTICE_CUDA_RUNTIME_BIN)
    foreach(_candidate IN LISTS _ARMISTICE_CUDA_BIN_CANDIDATES)
        file(GLOB _armistice_cublas_runtime LIST_DIRECTORIES FALSE
            "${_candidate}/cublas64_*.dll")
        if(_armistice_cublas_runtime)
            set(ARMISTICE_CUDA_RUNTIME_BIN "${_candidate}")
            break()
        endif()
    endforeach()
    if(NOT ARMISTICE_CUDA_RUNTIME_BIN)
        message(FATAL_ERROR
            "CUDA inference is enabled, but no cublas64 runtime was found in: "
            "${_ARMISTICE_CUDA_BIN_CANDIDATES}")
    endif()
    target_compile_definitions(armistice_core PRIVATE
        "ARMISTICE_CUDA_BIN_DIR=L\"${ARMISTICE_CUDA_RUNTIME_BIN}\"")
    message(STATUS
        "[armistice_ggml] secure CUDA runtime directory: ${ARMISTICE_CUDA_RUNTIME_BIN}")
endif()

if(ARMISTICE_MIND)
    target_sources(armistice_core PRIVATE
        src/mind/mind.cpp
        src/mind/embedding_mind.cpp
        src/mind/reranker_mind.cpp
        src/mind/bicameral.cpp
        src/mind/prompts.cpp
        src/mind/q_mind.cpp
        include/armistice/mind/q_mind.h  # Q_OBJECT -> AUTOMOC
    )
    target_link_libraries(armistice_core PUBLIC llama)
    target_compile_definitions(armistice_core PUBLIC ARMISTICE_HAS_MIND=1)

    # Delay-load the llama.cpp DLLs so we can redirect their search path
    # to FERRUM/ENGINES/llama_cpp/bin/ before the first llama call. See
    # armistice::mind::initBackend() for the SetDefaultDllDirectories dance.
    # INTERFACE link options propagate to any exe linking armistice_core.
    if(MSVC)
        target_link_libraries(armistice_core INTERFACE delayimp)
        target_link_options(armistice_core INTERFACE
            "/DELAYLOAD:llama.dll"
            "/DELAYLOAD:ggml.dll"
            "/DELAYLOAD:ggml-base.dll"
            "/DELAYLOAD:ggml-cpu.dll"
        )
    endif()

    # Stage llama.dll in the selected flavor directory. The canonical ggml
    # family is handled once, for both backend directories, below.
    set(_MIND_STAGE_CMDS COMMAND ${CMAKE_COMMAND} -E make_directory "${ARMISTICE_MIND_BIN}")
    list(APPEND _MIND_STAGE_CMDS
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:llama>" "${ARMISTICE_MIND_BIN}/")
    add_custom_command(TARGET armistice_core POST_BUILD
        ${_MIND_STAGE_CMDS}
        COMMENT "[armistice_mind] staging llama.dll in ${ARMISTICE_MIND_BIN}"
        VERBATIM
    )
    target_compile_definitions(armistice_core PRIVATE
        "ARMISTICE_MIND_BIN_DIR=L\"${ARMISTICE_MIND_BIN}\"")
endif()

if(ARMISTICE_DIFFUSION)
    target_sources(armistice_core PRIVATE
        src/diffusion/diffusion.cpp
    )
    # stable-diffusion's CMake calls its target stable-diffusion (or
    # whatever ${SD_LIB} resolves to). Per its CMakeLists.txt the
    # default is "stable-diffusion" -- that's what we link against.
    target_link_libraries(armistice_core PUBLIC stable-diffusion)
    target_compile_definitions(armistice_core PUBLIC ARMISTICE_HAS_DIFFUSION=1)
    target_include_directories(armistice_core PUBLIC
        "${ARMISTICE_SD_ROOT}/include")

    # Delay-load stable-diffusion.dll so we can redirect its search
    # path to FERRUM/ENGINES/sd_cpp/bin/ before the first call. Same
    # dance as Mind does for llama.dll. See armistice::diffusion::initBackend.
    if(MSVC)
        target_link_libraries(armistice_core INTERFACE delayimp)
        target_link_options(armistice_core INTERFACE
            "/DELAYLOAD:stable-diffusion.dll"
        )
    endif()

    # Stage stable-diffusion.dll in its central runtime directory. The
    # canonical ggml family is handled once, for both directories, below.
    set(_DIFF_STAGE_TARGETS stable-diffusion)
    set(_DIFF_STAGE_CMDS COMMAND ${CMAKE_COMMAND} -E make_directory "${ARMISTICE_DIFFUSION_BIN}")
    foreach(_t ${_DIFF_STAGE_TARGETS})
        list(APPEND _DIFF_STAGE_CMDS
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${_t}>" "${ARMISTICE_DIFFUSION_BIN}/")
    endforeach()
    add_custom_command(TARGET armistice_core POST_BUILD
        ${_DIFF_STAGE_CMDS}
        COMMENT "[armistice_diffusion] staging stable-diffusion.dll in ${ARMISTICE_DIFFUSION_BIN}"
        VERBATIM
    )
    target_compile_definitions(armistice_core PRIVATE
        "ARMISTICE_DIFFUSION_BIN_DIR=L\"${ARMISTICE_DIFFUSION_BIN}\"")
endif()

# Every inference product publishes an explicit, flavor-isolated ggml DLL
# allow-list to both backend runtime directories. The always-run target first
# removes every ggml*.dll, copies only this build graph's target artifacts,
# then verifies the two directories are complete, clean, and byte-identical.
# CPU builds therefore cannot clobber the canonical GPU graph (or vice versa),
# while EIDOLON/OVERSEER build order remains deterministic within the GPU bin.
if(ARMISTICE_MIND OR ARMISTICE_DIFFUSION)
    set(_ARMISTICE_GGML_STAGE_TARGETS ggml ggml-base ggml-cpu)
    if((ARMISTICE_MIND_CUDA OR ARMISTICE_DIFFUSION_CUDA) AND TARGET ggml-cuda)
        list(APPEND _ARMISTICE_GGML_STAGE_TARGETS ggml-cuda)
    endif()
    if(ARMISTICE_MIND_VULKAN AND TARGET ggml-vulkan)
        list(APPEND _ARMISTICE_GGML_STAGE_TARGETS ggml-vulkan)
    endif()

    set(_ARMISTICE_GGML_EXPECTED_FILES)
    foreach(_t IN LISTS _ARMISTICE_GGML_STAGE_TARGETS)
        list(APPEND _ARMISTICE_GGML_EXPECTED_FILES "${_t}.dll")
    endforeach()
    list(JOIN _ARMISTICE_GGML_EXPECTED_FILES "," _ARMISTICE_GGML_EXPECTED_CSV)

    set(_ARMISTICE_GGML_PURGE_SCRIPT
        "${CMAKE_CURRENT_BINARY_DIR}/armistice_purge_ggml.cmake")
    file(GENERATE OUTPUT "${_ARMISTICE_GGML_PURGE_SCRIPT}" CONTENT [=[
if(NOT DEFINED ARMISTICE_GGML_STAGE_DIR)
    message(FATAL_ERROR "ARMISTICE_GGML_STAGE_DIR is required")
endif()
file(GLOB _armistice_stale_ggml LIST_DIRECTORIES FALSE
    "${ARMISTICE_GGML_STAGE_DIR}/ggml*.dll")
if(_armistice_stale_ggml)
    file(REMOVE ${_armistice_stale_ggml})
endif()
]=])

    set(_ARMISTICE_GGML_VERIFY_SCRIPT
        "${CMAKE_CURRENT_BINARY_DIR}/armistice_verify_ggml.cmake")
    file(GENERATE OUTPUT "${_ARMISTICE_GGML_VERIFY_SCRIPT}" CONTENT [=[
foreach(_required IN ITEMS
        ARMISTICE_GGML_PRIMARY_DIR
        ARMISTICE_GGML_SECONDARY_DIR
        ARMISTICE_GGML_EXPECTED_CSV)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "${_required} is required")
    endif()
endforeach()
string(REPLACE "," ";" _armistice_expected "${ARMISTICE_GGML_EXPECTED_CSV}")
foreach(_dir IN ITEMS
        "${ARMISTICE_GGML_PRIMARY_DIR}"
        "${ARMISTICE_GGML_SECONDARY_DIR}")
    file(GLOB _armistice_actual LIST_DIRECTORIES FALSE "${_dir}/ggml*.dll")
    foreach(_path IN LISTS _armistice_actual)
        get_filename_component(_name "${_path}" NAME)
        list(FIND _armistice_expected "${_name}" _expected_index)
        if(_expected_index EQUAL -1)
            message(FATAL_ERROR "Unexpected staged ggml DLL: ${_path}")
        endif()
    endforeach()
    foreach(_name IN LISTS _armistice_expected)
        if(NOT EXISTS "${_dir}/${_name}")
            message(FATAL_ERROR "Missing staged ggml DLL: ${_dir}/${_name}")
        endif()
    endforeach()
endforeach()
foreach(_name IN LISTS _armistice_expected)
    file(SHA256 "${ARMISTICE_GGML_PRIMARY_DIR}/${_name}" _primary_sha)
    file(SHA256 "${ARMISTICE_GGML_SECONDARY_DIR}/${_name}" _secondary_sha)
    if(NOT _primary_sha STREQUAL _secondary_sha)
        message(FATAL_ERROR "Staged ggml DLL mismatch: ${_name}")
    endif()
endforeach()
]=])

    set(_ARMISTICE_GGML_STAGE_COMMANDS)
    foreach(_dir IN ITEMS "${ARMISTICE_MIND_BIN}" "${ARMISTICE_DIFFUSION_BIN}")
        list(APPEND _ARMISTICE_GGML_STAGE_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}"
            COMMAND ${CMAKE_COMMAND}
                "-DARMISTICE_GGML_STAGE_DIR=${_dir}"
                -P "${_ARMISTICE_GGML_PURGE_SCRIPT}")
        foreach(_t IN LISTS _ARMISTICE_GGML_STAGE_TARGETS)
            list(APPEND _ARMISTICE_GGML_STAGE_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:${_t}>" "${_dir}/")
        endforeach()
    endforeach()
    list(APPEND _ARMISTICE_GGML_STAGE_COMMANDS
        COMMAND ${CMAKE_COMMAND}
            "-DARMISTICE_GGML_PRIMARY_DIR=${ARMISTICE_MIND_BIN}"
            "-DARMISTICE_GGML_SECONDARY_DIR=${ARMISTICE_DIFFUSION_BIN}"
            "-DARMISTICE_GGML_EXPECTED_CSV=${_ARMISTICE_GGML_EXPECTED_CSV}"
            -P "${_ARMISTICE_GGML_VERIFY_SCRIPT}")

    add_custom_target(armistice_stage_ggml
        ${_ARMISTICE_GGML_STAGE_COMMANDS}
        DEPENDS ${_ARMISTICE_GGML_STAGE_TARGETS}
        COMMENT "[armistice_ggml] publishing verified ${_ARMISTICE_GGML_FLAVOR} DLLs to both runtime bins"
        VERBATIM
    )
    add_dependencies(armistice_core armistice_stage_ggml)
endif()

# ── C ENGINE (pure C, linked for codex/entity access) ──
set(ARMISTICE_C_ROOT "${ARMISTICE_SOURCE_ROOT}/FERRUM/TOOLS" CACHE PATH "Native forge engine source root")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/armistice_stb.cmake")
armistice_require_stb("${ARMISTICE_C_ROOT}/src/vendor")

add_library(armistice_engine STATIC
    "${ARMISTICE_C_ROOT}/src/engine.c"
    "${ARMISTICE_C_ROOT}/src/core/forge_common.c"
    "${ARMISTICE_C_ROOT}/src/core/render3d.c"
    "${ARMISTICE_C_ROOT}/src/core/font.c"
)
target_compile_definitions(armistice_engine PUBLIC
    ARMISTICE_CANONICAL_PATH_FALLBACK=$<BOOL:${ARMISTICE_CANONICAL_PATH_FALLBACK}>)

target_include_directories(armistice_engine PUBLIC
    "${ARMISTICE_C_ROOT}/src"
    "${ARMISTICE_C_ROOT}/src/core"
    "${ARMISTICE_STB_INCLUDE_DIR}"
)
