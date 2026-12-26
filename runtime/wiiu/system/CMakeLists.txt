# The console's services: files and saves, settings, account, no network, the program's end.
add_library(ArkeyanWiiuSystem STATIC fs.cpp system.cpp exports_fs.cpp exports_system.cpp exports_network.cpp)
target_link_libraries(ArkeyanWiiuSystem PUBLIC ArkeyanWiiuGuest ArkeyanHostFiles)
arkeyan_quality(ArkeyanWiiuSystem)

# The files and saves on an invented title, with and without its update (scratch folders only): ./ArkeyanWiiuSystemTest <scratch dir>
add_executable(ArkeyanWiiuSystemTest system_test.cpp ${CMAKE_SOURCE_DIR}/runtime/gpu/frame_stats.cpp
    ${CMAKE_SOURCE_DIR}/runtime/memory.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp)
target_link_libraries(ArkeyanWiiuSystemTest PRIVATE ArkeyanWiiuSystem SDL3::SDL3-static)
arkeyan_quality(ArkeyanWiiuSystemTest)
add_test(NAME ArkeyanWiiuSystemTest COMMAND ArkeyanWiiuSystemTest ${CMAKE_CURRENT_BINARY_DIR}/test)
set_tests_properties(ArkeyanWiiuSystemTest PROPERTIES TIMEOUT 120)
