# XenonRecomp's output checked on the host, one test per level (CTest label): decode (ArkeyanPpcDecoderTest), codegen
# (ArkeyanXenonRecompCodegenTest: the emitted C++ of chosen samples) and execution (ArkeyanXenonRecompTest: the
# translated samples run). Invented PowerPC samples are translated at build time by the patched translator's own
# sources (ArkeyanXenonRecompSampleGen), which first checks each sample's word decodes to the instruction it is named after.
set(XENON_ROOT ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp)
add_executable(ArkeyanXenonRecompSampleGen sample_gen.cpp ${XENON_ROOT}/XenonRecomp/recompiler.cpp
    ${XENON_ROOT}/XenonRecomp/recompiler_config.cpp)
target_include_directories(ArkeyanXenonRecompSampleGen PRIVATE ${XENON_ROOT}/XenonRecomp)
target_precompile_headers(ArkeyanXenonRecompSampleGen PRIVATE ${XENON_ROOT}/XenonRecomp/pch.h) # its sources rely on it
target_link_libraries(ArkeyanXenonRecompSampleGen PRIVATE LibXenonAnalyse XenonUtils fmt::fmt tomlplusplus::tomlplusplus
    xxHash::xxhash)
target_compile_options(ArkeyanXenonRecompSampleGen PRIVATE -Wno-switch -Wno-unused-variable -Wno-null-arithmetic)

set(SAMPLE ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp_sample.h)
# The coverage matrix (each translated opcode and the samples that execute it), a plain table other tests can read.
set(COVERAGE ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp_coverage.tsv)
set(TRANSLATOR ${XENON_ROOT}/thirdparty/disasm/ppc-inst.h ${XENON_ROOT}/XenonRecomp/recompiler.cpp
    ${XENON_ROOT}/XenonRecomp/recompiler_750cl.inl)
# The matrix's decoded column: the opcodes ArkeyanPpcDecoderTest checks; its codegen column: the samples in EXPECTED.
set(DECODED ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp_decoded.txt)
set(EXPECTED ${CMAKE_CURRENT_SOURCE_DIR}/codegen_expected)
file(GLOB EXPECTED_TEXTS CONFIGURE_DEPENDS ${EXPECTED}/*.txt)
add_custom_command(OUTPUT ${SAMPLE} ${COVERAGE} COMMAND ArkeyanPpcDecoderTest ${DECODED}
    COMMAND ArkeyanXenonRecompSampleGen ${SAMPLE} ${COVERAGE} ${DECODED} ${EXPECTED} ${TRANSLATOR}
    DEPENDS ArkeyanXenonRecompSampleGen ArkeyanPpcDecoderTest ${TRANSLATOR} ${EXPECTED_TEXTS}
    COMMENT "Translating the invented XenonRecomp samples")
add_executable(ArkeyanXenonRecompTest xenonrecomp_test.cpp ${SAMPLE} ${COVERAGE})
# SYSTEM: the generated code and ppc_context.h are not held to the project's warnings.
target_include_directories(ArkeyanXenonRecompTest SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${XENON_ROOT}/XenonUtils
    ${XENON_ROOT}/thirdparty/simde)
target_compile_options(ArkeyanXenonRecompTest PRIVATE -fno-strict-aliasing)
arkeyan_add_tests(ArkeyanXenonRecompTest)
add_executable(ArkeyanXenonRecompCodegenTest codegen_test.cpp ${SAMPLE})
target_compile_definitions(ArkeyanXenonRecompCodegenTest PRIVATE ARKEYAN_CODEGEN_SAMPLES="${SAMPLE}"
    ARKEYAN_CODEGEN_EXPECTED="${EXPECTED}")
arkeyan_add_tests(ArkeyanXenonRecompCodegenTest)
# A translated opcode with no sample must be listed as such in coverage.tsv: copy the build's matrix over it.
add_test(NAME ArkeyanXenonRecompCoverage COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol ${COVERAGE}
    ${CMAKE_CURRENT_SOURCE_DIR}/coverage.tsv)

# Registers as locals (docs/tools/toolchain/xenonrecomp.md): invented functions translated with and without them, run
# from the same state, must leave the caller the same registers and memory.
add_executable(ArkeyanXenonRecompLocalsGen locals_sample_gen.cpp ${XENON_ROOT}/XenonRecomp/recompiler.cpp
    ${XENON_ROOT}/XenonRecomp/recompiler_config.cpp)
target_include_directories(ArkeyanXenonRecompLocalsGen PRIVATE ${XENON_ROOT}/XenonRecomp)
target_precompile_headers(ArkeyanXenonRecompLocalsGen PRIVATE ${XENON_ROOT}/XenonRecomp/pch.h)
target_link_libraries(ArkeyanXenonRecompLocalsGen PRIVATE LibXenonAnalyse XenonUtils fmt::fmt tomlplusplus::tomlplusplus
    xxHash::xxhash)
target_compile_options(ArkeyanXenonRecompLocalsGen PRIVATE -Wno-switch -Wno-unused-variable -Wno-null-arithmetic)
set(LOCALS_SAMPLE ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp_locals_sample.h)
add_custom_command(OUTPUT ${LOCALS_SAMPLE} COMMAND ArkeyanXenonRecompLocalsGen ${LOCALS_SAMPLE}
    DEPENDS ArkeyanXenonRecompLocalsGen COMMENT "Translating the invented samples with and without register locals")
add_executable(ArkeyanXenonRecompLocalsTest locals_test.cpp ${LOCALS_SAMPLE})
target_include_directories(ArkeyanXenonRecompLocalsTest SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}
    ${XENON_ROOT}/XenonUtils ${XENON_ROOT}/thirdparty/simde)
target_compile_options(ArkeyanXenonRecompLocalsTest PRIVATE -fno-strict-aliasing)
arkeyan_add_tests(ArkeyanXenonRecompLocalsTest)

# The console's synchronisation idioms, translated with the games' *_as_local options, run on several host threads.
add_executable(ArkeyanXenonRecompOrderingGen ordering_gen.cpp ${XENON_ROOT}/XenonRecomp/recompiler.cpp
    ${XENON_ROOT}/XenonRecomp/recompiler_config.cpp)
target_include_directories(ArkeyanXenonRecompOrderingGen PRIVATE ${XENON_ROOT}/XenonRecomp)
target_precompile_headers(ArkeyanXenonRecompOrderingGen REUSE_FROM ArkeyanXenonRecompSampleGen)
target_link_libraries(ArkeyanXenonRecompOrderingGen PRIVATE LibXenonAnalyse XenonUtils fmt::fmt
    tomlplusplus::tomlplusplus xxHash::xxhash)
target_compile_options(ArkeyanXenonRecompOrderingGen PRIVATE -Wno-switch -Wno-unused-variable -Wno-null-arithmetic)
set(ORDERING_SAMPLE ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp_ordering_sample.h)
add_custom_command(OUTPUT ${ORDERING_SAMPLE} COMMAND ArkeyanXenonRecompOrderingGen ${ORDERING_SAMPLE}
    DEPENDS ArkeyanXenonRecompOrderingGen COMMENT "Translating the invented synchronisation samples")
add_executable(ArkeyanXenonRecompOrderingTest xenonrecomp_ordering_test.cpp ${ORDERING_SAMPLE})
target_include_directories(ArkeyanXenonRecompOrderingTest SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}
    ${XENON_ROOT}/XenonUtils ${XENON_ROOT}/thirdparty/simde)
target_compile_options(ArkeyanXenonRecompOrderingTest PRIVATE -fno-strict-aliasing)
arkeyan_add_tests(ArkeyanXenonRecompOrderingTest)

# Our PowerPC decoder (ppc_decoder.cpp, also built into XenonRecomp) on words built from the instruction-set documents.
add_executable(ArkeyanPpcDecoderTest ppc_decoder_test.cpp ppc_decoder.cpp)
target_include_directories(ArkeyanPpcDecoderTest SYSTEM PRIVATE ${XENON_ROOT}/thirdparty/disasm) # ppc-inst.h
arkeyan_add_tests(ArkeyanPpcDecoderTest)
set_tests_properties(ArkeyanPpcDecoderTest PROPERTIES LABELS decode)
set_tests_properties(ArkeyanXenonRecompCodegenTest PROPERTIES LABELS codegen)
set_tests_properties(ArkeyanXenonRecompTest PROPERTIES LABELS execution)

# The proof that our decoder decodes as the old one did, local only (decoder_compare.sh): ARKEYAN_DECODER_REFERENCE is a
# copy in private/ (git-ignored) of binutils' PowerPC disassembler (GPL), which nothing else builds.
set(ARKEYAN_DECODER_REFERENCE "" CACHE PATH "decoder_compare.sh only: the old disassembler's sources")
if(ARKEYAN_DECODER_REFERENCE)
    add_library(ArkeyanDecoderReference STATIC ${ARKEYAN_DECODER_REFERENCE}/ppc-dis.c ${ARKEYAN_DECODER_REFERENCE}/disasm.c)
    target_include_directories(ArkeyanDecoderReference PUBLIC ${ARKEYAN_DECODER_REFERENCE})
    target_compile_options(ArkeyanDecoderReference PRIVATE -w)
    add_executable(ArkeyanDecoderCompare decoder_compare.cpp decoder_compare_reference.cpp)
    target_link_libraries(ArkeyanDecoderCompare PRIVATE ArkeyanDecoderReference XenonUtils)
endif()
