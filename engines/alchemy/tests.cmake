# Included by runtime/CMakeLists.txt (ARKEYAN_PARTS): a name without a folder is the runtime's.
# The 100% save in the Alchemy games: the story zones, bonus missions and collectibles it completes, found by their
# reflection names (engines/alchemy/complete_save.h; no game data): ./ArkeyanAlchemyCompleteSaveTest
add_executable(ArkeyanAlchemyCompleteSaveTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/complete_save_test.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/complete_save.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/class_meta.cpp)
target_include_directories(ArkeyanAlchemyCompleteSaveTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The Alchemy games' spoken-line skip: which presses skip a line, the game's own skip, the fast run's end
# (engines/alchemy/dialogue_skip.h; no game data): ./ArkeyanAlchemyDialogueSkipTest
add_executable(ArkeyanAlchemyDialogueSkipTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/dialogue_skip_test.cpp)
target_include_directories(ArkeyanAlchemyDialogueSkipTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# Which collectible tracker a toy marks, the game's own pick (engines/alchemy/toy_trackers.h; no game data):
# ./ArkeyanToyTrackersTest
add_executable(ArkeyanToyTrackersTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/toy_trackers_test.cpp)
target_include_directories(ArkeyanToyTrackersTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The texts that name the Start button, shown as its picture (engines/alchemy/prompt_text.h; no game data): ./ArkeyanPromptTextTest
add_executable(ArkeyanPromptTextTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/prompt_text_test.cpp)
target_include_directories(ArkeyanPromptTextTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# ARKEYAN_LEVEL's zone name for the zone-request games, a map or a full zone path (engines/alchemy/zone_name.h): ./ArkeyanZoneNameTest
add_executable(ArkeyanZoneNameTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/zone_name_test.cpp)
target_include_directories(ArkeyanZoneNameTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The difficulty menu's Nightmare answer for a lock kept in a script variable, the save left alone
# (engines/alchemy/nightmare_gate.h; no game data): ./ArkeyanNightmareGateTest
add_executable(ArkeyanNightmareGateTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/nightmare_gate_test.cpp)
target_include_directories(ArkeyanNightmareGateTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# Which stat changes "Infinite gold" zeroes or fills (engines/alchemy/cheat_rules.h; no game data): ./ArkeyanCheatRulesTest
add_executable(ArkeyanCheatRulesTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/cheat_rules_test.cpp)
target_include_directories(ArkeyanCheatRulesTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# Which TLSF blocks belong to their pool as it is now, the stale free of SuperChargers' race start dropped
# (engines/alchemy/live_blocks.h; no game data): ./ArkeyanLiveBlocksTest
add_executable(ArkeyanLiveBlocksTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/live_blocks_test.cpp)
target_include_directories(ArkeyanLiveBlocksTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The pointer in the Alchemy games' menus (engines/alchemy/menu_pointer.h; no game data): ./ArkeyanAlchemyMenuTest
add_executable(ArkeyanAlchemyMenuTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/menu_pointer_test.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/menu_pointer.cpp)
target_include_directories(ArkeyanAlchemyMenuTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The Juice menus as the pointer reads them (engines/alchemy/juice_menu.h; no game data): ./ArkeyanJuiceMenuTest
add_executable(ArkeyanJuiceMenuTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/juice_menu_test.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/juice_menu.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/class_meta.cpp)
target_include_directories(ArkeyanJuiceMenuTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)

# The Gui menus (SuperChargers, Imaginators) as the pointer reads them (engines/alchemy/gui_menu.h; no game data): ./ArkeyanGuiMenuTest
add_executable(ArkeyanGuiMenuTest ${CMAKE_SOURCE_DIR}/engines/alchemy/tests/gui_menu_test.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/gui_menu.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/class_meta.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/menu_pointer.cpp)
target_include_directories(ArkeyanGuiMenuTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)
