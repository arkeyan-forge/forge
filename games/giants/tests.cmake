# Included by runtime/CMakeLists.txt (ARKEYAN_PARTS): a name without a folder is the runtime's.
# Levelling a Skylander in flight in Giants (games/giants/giants/flight_level.h; no game data): ./ArkeyanGiantsFlightLevelTest
add_executable(ArkeyanGiantsFlightLevelTest ${CMAKE_SOURCE_DIR}/games/giants/giants/flight_level_test.cpp)
arkeyan_add_tests(ArkeyanGiantsFlightLevelTest)

# Giants' 100% save: the slot's chapter flags and which save opens are a slot's (games/giants/giants/complete_save.h; no game
# data): ./ArkeyanGiantsCompleteSaveTest
add_executable(ArkeyanGiantsCompleteSaveTest ${CMAKE_SOURCE_DIR}/games/giants/giants/complete_save_test.cpp)
arkeyan_add_tests(ArkeyanGiantsCompleteSaveTest)
