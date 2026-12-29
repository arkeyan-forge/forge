# The console's controllers and portal on the host's devices (input.h).
add_library(ArkeyanWiiuInput STATIC controllers.cpp hid.cpp samples.cpp)
target_link_libraries(ArkeyanWiiuInput PUBLIC ArkeyanWiiuGuest ArkeyanConsoleInput)
# The game's id is the program's (ARKEYAN_GAME_ID): each program compiles the portal's functions.
target_sources(ArkeyanWiiuInput INTERFACE ${CMAKE_SOURCE_DIR}/runtime/host/local_portal.cpp)
arkeyan_quality(ArkeyanWiiuInput)

# The samples, the portal's transfers and the overlay with stand-ins for the guest's threads: ./ArkeyanWiiuInputTest
add_executable(ArkeyanWiiuInputTest input_test.cpp ${CMAKE_SOURCE_DIR}/runtime/host/pause.cpp ${CMAKE_SOURCE_DIR}/runtime/memory.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp)
target_compile_definitions(ArkeyanWiiuInputTest PRIVATE ARKEYAN_GAME_ID="superchargers_wiiu")
target_link_libraries(ArkeyanWiiuInputTest PRIVATE ArkeyanWiiuInput)
arkeyan_add_tests(ArkeyanWiiuInputTest)
