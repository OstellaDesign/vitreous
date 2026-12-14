# Explicit header-only dependency discovery for source builds. No downloads.
include_guard(GLOBAL)

function(armistice_require_stb default_directory)
    set(ARMISTICE_STB_INCLUDE_DIR "${default_directory}" CACHE PATH
        "Directory containing the compatible stb_image.h, stb_image_write.h and stb_truetype.h headers")
    foreach(_header IN ITEMS stb_image.h stb_image_write.h stb_truetype.h)
        if(NOT EXISTS "${ARMISTICE_STB_INCLUDE_DIR}/${_header}" OR
           IS_DIRECTORY "${ARMISTICE_STB_INCLUDE_DIR}/${_header}")
            message(FATAL_ERROR
                "Missing required STB header: ${ARMISTICE_STB_INCLUDE_DIR}/${_header}. "
                "Supply -DARMISTICE_STB_INCLUDE_DIR=<compatible-header-directory>. "
                "Keep the upstream notices with the selected headers.")
        endif()
    endforeach()
    set(ARMISTICE_STB_INCLUDE_DIR "${ARMISTICE_STB_INCLUDE_DIR}" PARENT_SCOPE)
endfunction()
