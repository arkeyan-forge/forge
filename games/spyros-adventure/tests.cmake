# Included by runtime/CMakeLists.txt (ARKEYAN_PARTS): a name without a folder is the runtime's.
# The spoken-line skip: which presses close a line, the cinematic played fast (games/spyros-adventure/lux/dialogue_skip.h; no game
# data): ./ArkeyanDialogueSkipTest
add_executable(ArkeyanDialogueSkipTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux/tests/dialogue_skip_test.cpp)
target_include_directories(ArkeyanDialogueSkipTest PRIVATE ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux)

# The test-only level end: which level trigger fires, and when (games/spyros-adventure/lux/level_complete.h; no game data):
# ./ArkeyanLevelCompleteTest
add_executable(ArkeyanLevelCompleteTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux/tests/level_complete_test.cpp)
target_include_directories(ArkeyanLevelCompleteTest PRIVATE ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux)

# The wait for a sent frame to be drawn, online and off [Lux] (games/spyros-adventure/lux/frame_drawn.h): no game needed.
# ./ArkeyanFrameDrawnTest
add_executable(ArkeyanFrameDrawnTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux/tests/frame_drawn_test.cpp)
target_link_libraries(ArkeyanFrameDrawnTest PRIVATE ArkeyanNetplay)

# The 100% save: the story levels it records and the slot's mark that keeps its achievements off
# (games/spyros-adventure/lux/complete_save.h, host/complete_save.h; no game data): ./ArkeyanCompleteSaveTest
add_executable(ArkeyanCompleteSaveTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux/tests/complete_save_test.cpp)
target_include_directories(ArkeyanCompleteSaveTest PRIVATE ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux .)

# A figure with every upgrade in Spyro's Adventure (games/spyros-adventure/ssa/upgrades.h; no game data): ./ArkeyanSsaUpgradesTest
add_executable(ArkeyanSsaUpgradesTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/upgrades_test.cpp)
arkeyan_add_tests(ArkeyanSsaUpgradesTest)

# The pointer in Spyro's Adventure's menus (games/spyros-adventure/ssa/menu_pointer.h; no game data): ./ArkeyanSsaMenuTest
add_executable(ArkeyanSsaMenuTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/menu_pointer_test.cpp ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/menu_pointer.cpp)

# Players 3 and 4's portal prompt in Spyro's Adventure (games/spyros-adventure/ssa/player_text.h; no game data): ./ArkeyanSsaPlayerTextTest
add_executable(ArkeyanSsaPlayerTextTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/player_text_test.cpp ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/player_text.cpp)
# Players 3 and 4's ring pictures in Spyro's Adventure (games/spyros-adventure/ssa/player_ring.h; no game data): ./ArkeyanSsaPlayerRingTest
add_executable(ArkeyanSsaPlayerRingTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/player_ring_test.cpp ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/player_ring.cpp)
# Which player a user's pad plays in Spyro's Adventure (games/spyros-adventure/ssa/player_pads.h; no game data): ./ArkeyanSsaPlayerPadsTest
add_executable(ArkeyanSsaPlayerPadsTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/player_pads_test.cpp)
arkeyan_add_tests(ArkeyanSsaPlayerPadsTest)
# When a trapped hero is put back in Spyro's Adventure (games/spyros-adventure/ssa/trapped_hero.h; no game data): ./ArkeyanSsaTrappedHeroTest
add_executable(ArkeyanSsaTrappedHeroTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/trapped_hero_test.cpp)
arkeyan_add_tests(ArkeyanSsaTrappedHeroTest)
# The tether of Players 3 and 4 in Spyro's Adventure (games/spyros-adventure/ssa/tether.h; no game data): ./ArkeyanSsaTetherTest
add_executable(ArkeyanSsaTetherTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/tether_test.cpp)
arkeyan_add_tests(ArkeyanSsaTetherTest)
# Dragon's Peak's area total in Spyro's Adventure (games/spyros-adventure/ssa/area_total.h; no game data): ./ArkeyanSsaAreaTotalTest
add_executable(ArkeyanSsaAreaTotalTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/area_total_test.cpp)
arkeyan_add_tests(ArkeyanSsaAreaTotalTest)
# The players' panels toward the corners in Spyro's Adventure (games/spyros-adventure/ssa/hud_edge.h; no game data): ./ArkeyanSsaHudEdgeTest
add_executable(ArkeyanSsaHudEdgeTest ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/hud_edge_test.cpp)
