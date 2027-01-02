# Fuzz targets of the parsers of untrusted input (cmake/Quality.cmake, arkeyan_add_fuzzers;
# docs/getting-started/testing.md, "Fuzzing"). Corpora are synthetic inputs only: never a disc's files, a figure dump
# or a player's save.
add_executable(ArkeyanPacketFuzz packet_fuzz.cpp)
target_link_libraries(ArkeyanPacketFuzz PRIVATE ArkeyanNetplayTransport)

add_executable(ArkeyanFigureFuzz figure_fuzz.cpp ${CMAKE_SOURCE_DIR}/runtime/host/portal_emulated.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/portal_identity.cpp)
target_link_libraries(ArkeyanFigureFuzz PRIVATE ArkeyanArtReader)

add_executable(ArkeyanSavesFuzz saves_fuzz.cpp)
target_link_libraries(ArkeyanSavesFuzz PRIVATE ArkeyanArtReader)

add_executable(ArkeyanInflateFuzz inflate_fuzz.cpp)
target_link_libraries(ArkeyanInflateFuzz PRIVATE ArkeyanArtReader)

add_executable(ArkeyanRsoFuzz rso_fuzz.cpp ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/rso_link.cpp)
target_include_directories(ArkeyanRsoFuzz PRIVATE ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder)

arkeyan_add_fuzzers(ArkeyanPacketFuzz ArkeyanFigureFuzz ArkeyanSavesFuzz ArkeyanInflateFuzz ArkeyanRsoFuzz)
