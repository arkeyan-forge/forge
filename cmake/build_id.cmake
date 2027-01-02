# The commit the runtime was configured from, for the log's first lines: arkeyan_build_id(<path to host/log.cpp>) in each
# folder whose targets compile it (a source's properties reach the targets of their own folder only).
function(arkeyan_build_id source)
    get_property(build GLOBAL PROPERTY ARKEYAN_BUILD_ID)
    if(NOT build)
        execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            OUTPUT_VARIABLE build OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        execute_process(COMMAND git diff --quiet HEAD -- common runtime consoles ArkeyanRecompLib WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            RESULT_VARIABLE dirty ERROR_QUIET)
        if(NOT build AND ARKEYAN_KIT_VERSION AND NOT ARKEYAN_KIT_VERSION STREQUAL "0.0.0")
            set(build "of kit ${ARKEYAN_KIT_VERSION}") # a kit is built from a copy of the source, without its history
        elseif(NOT build)
            set(build unknown)
        elseif(dirty)
            string(APPEND build "-dirty")
        endif()
        set_property(GLOBAL PROPERTY ARKEYAN_BUILD_ID "${build}")
    endif()
    set_property(SOURCE ${source} APPEND PROPERTY COMPILE_DEFINITIONS "ARKEYAN_BUILD=\"${build}\"")
endfunction()
