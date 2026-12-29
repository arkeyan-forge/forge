# The console's controllers and portal on the host's devices, with the Toy Box and the F3 menu (input.h).
add_library(ArkeyanWiiuInput STATIC controllers.cpp gamemenu.cpp hid.cpp input.cpp samples.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/input.cpp ${CMAKE_SOURCE_DIR}/runtime/host/mouse_input.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/player_devices.cpp ${CMAKE_SOURCE_DIR}/runtime/host/active_device.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/report.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/gamemenu_debug.cpp ${CMAKE_SOURCE_DIR}/runtime/host/machine_state.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/perf_log.cpp)
# The game's id is the program's (ARKEYAN_GAME_ID): each program compiles the portal's functions.
target_sources(ArkeyanWiiuInput INTERFACE ${CMAKE_SOURCE_DIR}/runtime/host/local_portal.cpp)
# The Toy Box, then its defaults for what this host does not have (online play, movies, a game without an adapter).
target_link_libraries(ArkeyanWiiuInput PUBLIC ArkeyanWiiuGuest ArkeyanWiiGlyphs ArkeyanToybox ArkeyanToyboxHost
    ArkeyanLocalPortal ArkeyanHostFiles SDL3::SDL3-static)
arkeyan_quality(ArkeyanWiiuInput)

# The samples, the portal's transfers and the overlay with stand-ins for the guest's threads: ./ArkeyanWiiuInputTest
add_executable(ArkeyanWiiuInputTest input_test.cpp ${CMAKE_SOURCE_DIR}/runtime/host/pause.cpp ${CMAKE_SOURCE_DIR}/runtime/memory.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp)
target_compile_definitions(ArkeyanWiiuInputTest PRIVATE ARKEYAN_GAME_ID="superchargers_wiiu")
target_link_libraries(ArkeyanWiiuInputTest PRIVATE ArkeyanWiiuInput)
arkeyan_add_tests(ArkeyanWiiuInputTest)
