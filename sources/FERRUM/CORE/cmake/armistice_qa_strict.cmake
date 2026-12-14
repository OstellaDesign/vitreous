# Target-scoped adversarial compiler policy for ARMISTICE-owned sources.
#
# FERRUM_QA_STRICT is deliberately opt-in.  Products enroll each owned target
# explicitly with armistice_enable_strict_qa(); vendor targets are never swept
# up by a directory-wide /WX or global CMAKE_CXX_FLAGS mutation.

if(DEFINED ENV{FERRUM_QA_STRICT})
    if("$ENV{FERRUM_QA_STRICT}" STREQUAL "1")
        set(_armistice_qa_strict_default ON)
    elseif("$ENV{FERRUM_QA_STRICT}" STREQUAL "0")
        set(_armistice_qa_strict_default OFF)
    else()
        message(FATAL_ERROR
            "FERRUM_QA_STRICT must be exactly 0 or 1 when defined")
    endif()
else()
    set(_armistice_qa_strict_default OFF)
endif()
option(FERRUM_QA_STRICT
    "Enable target-scoped /W4 warnings-as-errors for owned sources"
    ${_armistice_qa_strict_default})
if(DEFINED ENV{FERRUM_QA_STRICT})
    # Fleet builds set an explicit 0/1 contract. Override any stale CMake cache
    # value so a prior strict configure cannot contaminate a normal build (or
    # vice versa). Direct CMake users without the environment may still use -D.
    set(FERRUM_QA_STRICT ${_armistice_qa_strict_default} CACHE BOOL
        "Enable target-scoped /W4 warnings-as-errors for owned sources" FORCE)
endif()

function(armistice_enable_strict_qa target_name)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR
            "armistice_enable_strict_qa: unknown target '${target_name}'")
    endif()
    if(NOT FERRUM_QA_STRICT)
        return()
    endif()

    # Product CMake files currently declare /W3 directly. Remove that exact
    # owned-target flag before adding /W4 so MSVC does not emit one D9025
    # override warning per translation unit. Generator expressions and every
    # non-warning option remain untouched.
    get_target_property(_armistice_existing_options
        "${target_name}" COMPILE_OPTIONS)
    if(_armistice_existing_options)
        list(REMOVE_ITEM _armistice_existing_options /W3)
        set_property(TARGET "${target_name}" PROPERTY COMPILE_OPTIONS
            "${_armistice_existing_options}")
    endif()

    # Qt and other third-party angle-bracket headers stay external. Every W4
    # diagnostic in an enrolled owned target fails; the explicit /we set also
    # pins high-risk classes if a future toolchain shifts their warning level.
    target_compile_options("${target_name}" PRIVATE
        $<$<COMPILE_LANG_AND_ID:C,MSVC>:
            /W4
            /WX
            /external:anglebrackets
            /external:W0
            /we4172
            /we4302
            /we4311
            /we4700
            /we4715
            /we4789>
        $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:
            /W4
            /WX
            /external:anglebrackets
            /external:W0
            /we4172
            /we4302
            /we4311
            /we4700
            /we4715
            /we4789
            /we4834>
    )
    target_link_options("${target_name}" PRIVATE
        $<$<LINK_LANG_AND_ID:C,MSVC>:/WX>
        $<$<LINK_LANG_AND_ID:CXX,MSVC>:/WX>)
    message(STATUS
        "[FERRUM_QA_STRICT] owned target enrolled: ${target_name}")
endfunction()
