# The ARM translator (docs/tools/toolchain/armrecomp.md), and its output checked on the host: invented samples and an
# invented library are translated at build time, then run by ArkeyanArmRecompTest.
add_library(ArkeyanArmTranslator STATIC elf_image.cpp ctr_image.cpp arm_translate.cpp arm_writer.cpp
    arm_neon.cpp)
target_include_directories(ArkeyanArmTranslator PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ArkeyanArmTranslator PUBLIC fmt::fmt)
add_executable(ArkeyanArmRecomp main.cpp)
target_link_libraries(ArkeyanArmRecomp PRIVATE ArkeyanArmTranslator)
if(WIN32 AND NOT ARKEYAN_UWP)
    configure_file(${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/armrecomp.rc.in armrecomp.rc @ONLY)
    target_sources(ArkeyanArmRecomp PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/armrecomp.rc)
    target_include_directories(ArkeyanArmRecomp PRIVATE ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
endif()
arkeyan_quality(ArkeyanArmTranslator)
arkeyan_quality(ArkeyanArmRecomp)

# The translated samples run on the build machine; their code needs clang's builtins.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CROSSCOMPILING)
    return()
endif()
add_executable(ArkeyanArmRecompSampleGen sample_gen.cpp)
target_link_libraries(ArkeyanArmRecompSampleGen PRIVATE ArkeyanArmTranslator)
arkeyan_quality(ArkeyanArmRecompSampleGen)
set(SAMPLES ${CMAKE_CURRENT_BINARY_DIR}/arm_samples.h)
add_custom_command(OUTPUT ${SAMPLES} COMMAND ArkeyanArmRecompSampleGen ${SAMPLES}
    DEPENDS ArkeyanArmRecompSampleGen arm_samples.inc COMMENT "Translating the invented ARM samples")

# The three libraries' bytes as files, then their translation into one program.
set(LIBRARY ${CMAKE_CURRENT_BINARY_DIR}/library)
add_executable(ArkeyanArmRecompLibraryGen library_gen.cpp)
arkeyan_quality(ArkeyanArmRecompLibraryGen)
set(TRANSLATED ${LIBRARY}/arm_recomp.0.cpp ${LIBRARY}/arm_func_mapping.cpp ${LIBRARY}/arm_recomp_shared.h)
add_custom_command(OUTPUT ${TRANSLATED}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${LIBRARY}
    COMMAND ArkeyanArmRecompLibraryGen ${LIBRARY}/sample.so ${LIBRARY}/sample_2.so ${LIBRARY}/sample_3.so ${LIBRARY}/sample_thumb.so
    COMMAND ArkeyanArmRecomp ${LIBRARY}/sample.so ${LIBRARY} 200000 ${LIBRARY}/sample_2.so ${LIBRARY}/sample_3.so ${LIBRARY}/sample_thumb.so # clear of the samples' addresses
    COMMAND ${CMAKE_COMMAND} -E touch ${TRANSLATED} # it leaves an unchanged file alone
    DEPENDS ArkeyanArmRecomp ArkeyanArmRecompLibraryGen COMMENT "Translating the invented ARM libraries")
add_library(ArkeyanArmRecompSampleCode STATIC ${LIBRARY}/arm_recomp.0.cpp ${LIBRARY}/arm_func_mapping.cpp)
target_include_directories(ArkeyanArmRecompSampleCode PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${LIBRARY})
target_compile_options(ArkeyanArmRecompSampleCode PRIVATE -fno-strict-aliasing -w)
add_executable(ArkeyanArmRecompTest arm_translate_test.cpp ${SAMPLES})
target_include_directories(ArkeyanArmRecompTest SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${LIBRARY})
target_compile_options(ArkeyanArmRecompTest PRIVATE -fno-strict-aliasing)
target_link_libraries(ArkeyanArmRecompTest PRIVATE ArkeyanArmTranslator ArkeyanArmRecompSampleCode)
add_dependencies(ArkeyanArmRecompTest ArkeyanArmRecompSampleCode)
arkeyan_add_tests(ArkeyanArmRecompTest)
