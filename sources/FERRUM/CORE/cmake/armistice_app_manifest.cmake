# ─── armistice_app_manifest ────────────────────────────────────────────────
# Generate a sidecar JSON manifest next to a deployed FERRUM app exe so
# Asterion's hub can auto-discover the app's GRADUS identity, display name,
# subtitle, and blurb without a hand-curated baseline entry.
#
# Inspired by the Python Crucible's `parse_identity()` pattern: the source
# IS the manifest. Each app declares its metadata in CMakeLists where the
# target is defined; the macro emits `<exe-stem>.armistice.json` next to
# the deployed exe via a POST_BUILD custom command. Asterion reads it on
# next launch.
#
# Lookup priority in asterion (high → low):
#   1. <exe-stem>.armistice.json sidecar  (this macro emits it)
#   2. ferrumBaseline() entry              (hand-curated, kept as fallback)
#   3. autoDetectApp()                     (fills optional missing fields)
#
# An executable with neither a complete sidecar nor a baseline entry is not
# a fleet product. This keeps helper/process-host binaries out of the hub.
#
# Usage (in app's CMakeLists.txt, after the deploy logic that copies the
# exe to its final destination):
#
#     include(${CMAKE_SOURCE_DIR}/../../CORE/cmake/armistice_app_manifest.cmake)
#     armistice_app_manifest(topos
#         IDENTITY "RETICULUM"
#         DISPLAY  "TOPOS"
#         SUBTITLE "Visual Complex Analysis"
#         BLURB    "Conformal / Iterative / Riemann modes; amplitwist + Cosmopoiesis."
#         DEPLOY_DIR "${CMAKE_SOURCE_DIR}/../../EXE"
#     )
#
# The macro both:
#   1. Writes <target>.armistice.json into ${CMAKE_BINARY_DIR}/ at configure
#      time (so the file exists for editing/inspection)
#   2. Adds a POST_BUILD step that copies it to DEPLOY_DIR/<exe-stem>.armistice.json
#      so the sidecar lands next to the deployed exe
# ────────────────────────────────────────────────────────────────────────────

include("${CMAKE_CURRENT_LIST_DIR}/armistice_source_config.cmake")

function(armistice_app_manifest target)
    set(_options)
    set(_oneValue  IDENTITY DISPLAY DEPLOY_DIR EXE_STEM)
    # SUBTITLE/BLURB are multi-value so embedded semicolons (which CMake's
    # arg-list expansion treats as element separators) survive the trip
    # through cmake_parse_arguments. We rejoin them with "; " below.
    set(_multiValue SUBTITLE BLURB)
    cmake_parse_arguments(_M "${_options}" "${_oneValue}" "${_multiValue}" ${ARGN})

    # Rejoin multi-value args -- preserves semicolons in user-facing text.
    # Strip per-element whitespace first so the user-typed "; " isn't
    # doubled by our "; " separator after CMake's list-split.
    function(_armistice_rejoin out_var)
        set(_pieces)
        foreach(_p ${ARGN})
            string(STRIP "${_p}" _p)
            if(_p)
                list(APPEND _pieces "${_p}")
            endif()
        endforeach()
        string(JOIN "; " _joined ${_pieces})
        set(${out_var} "${_joined}" PARENT_SCOPE)
    endfunction()

    if(_M_SUBTITLE)
        _armistice_rejoin(_M_SUBTITLE ${_M_SUBTITLE})
    endif()
    if(_M_BLURB)
        _armistice_rejoin(_M_BLURB ${_M_BLURB})
    endif()

    if(NOT _M_IDENTITY)
        message(FATAL_ERROR
            "[armistice_app_manifest] ${target}: IDENTITY is required "
            "(closed-set GRADUS_ALCHYMIAE LAT, e.g. 'RETICULUM').")
    endif()
    if(NOT _M_DISPLAY)
        set(_M_DISPLAY "${target}")
        string(TOUPPER "${_M_DISPLAY}" _M_DISPLAY)
    endif()
    if(NOT _M_SUBTITLE)
        set(_M_SUBTITLE "")
    endif()
    if(NOT _M_BLURB)
        set(_M_BLURB "")
    endif()
    if(NOT _M_EXE_STEM)
        # Asterion looks for <exe-filename-stem>.armistice.json next to the
        # exe. Convention: the deployed exe filename is the uppercased target
        # name plus .exe (e.g. target=topos -> TOPOS.exe -> TOPOS.armistice.json).
        string(TOUPPER "${target}" _M_EXE_STEM)
    endif()

    # Escape any embedded double-quotes, newlines, backslashes for JSON safety.
    set(_id "${_M_IDENTITY}")
    set(_dn "${_M_DISPLAY}")
    set(_st "${_M_SUBTITLE}")
    set(_bl "${_M_BLURB}")
    foreach(_v _id _dn _st _bl)
        string(REPLACE "\\" "\\\\" ${_v} "${${_v}}")
        string(REPLACE "\""  "\\\""  ${_v} "${${_v}}")
        string(REPLACE "\n"  "\\n"   ${_v} "${${_v}}")
        string(REPLACE "\r"  ""      ${_v} "${${_v}}")
    endforeach()

    set(_json_path "${CMAKE_CURRENT_BINARY_DIR}/${_M_EXE_STEM}.armistice.json")
    file(WRITE "${_json_path}"
"{
  \"schema\":   \"armistice.app.manifest/1\",
  \"identity\": \"${_id}\",
  \"display\":  \"${_dn}\",
  \"subtitle\": \"${_st}\",
  \"blurb\":    \"${_bl}\",
  \"kind\":     \"ferrum\"
}
")

    message(STATUS "[armistice_app_manifest] ${target} -> ${_M_EXE_STEM}.armistice.json (identity=${_M_IDENTITY})")

    if(_M_DEPLOY_DIR AND ARMISTICE_PUBLISH_ARTIFACTS)
        # Copy the sidecar next to the deployed exe after build. Using
        # add_custom_command(TARGET ... POST_BUILD) so it runs every build
        # and tracks the deployed location even if it differs from the
        # build tree. Depends on _json_path so editing the JSON triggers
        # a re-copy.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_M_DEPLOY_DIR}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_json_path}"
                    "${_M_DEPLOY_DIR}/${_M_EXE_STEM}.armistice.json"
            COMMENT "[armistice_app_manifest] deploying ${_M_EXE_STEM}.armistice.json"
            VERBATIM
        )
    endif()
endfunction()
