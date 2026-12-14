# Small product tests link the same Qt/backend libraries as their application.
# Keep each test in its product directory and make it part of the normal build.
function(armistice_add_product_test product target)
    cmake_parse_arguments(_test "" "TEST_NAME" "" ${ARGN})
    if(NOT _test_TEST_NAME)
        set(_test_TEST_NAME "${product}.product_contract")
    endif()
    add_executable(${target} ${_test_UNPARSED_ARGUMENTS})
    target_include_directories(${target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include)
    get_target_property(_product_libs ${product} LINK_LIBRARIES)
    target_link_libraries(${target} PRIVATE ${_product_libs})
    get_target_property(_product_runtime ${product} MSVC_RUNTIME_LIBRARY)
    if(_product_runtime)
        set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY ${_product_runtime})
    endif()
    get_target_property(_product_defines ${product} COMPILE_DEFINITIONS)
    if(_product_defines)
        target_compile_definitions(${target} PRIVATE ${_product_defines})
    endif()
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    add_test(NAME ${_test_TEST_NAME} COMMAND ${target})
    set_tests_properties(${_test_TEST_NAME} PROPERTIES TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_FORCE_STDERR_LOGGING=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endfunction()
