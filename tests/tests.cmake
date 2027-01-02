# Included by runtime/CMakeLists.txt (ARKEYAN_PARTS): a name without a folder is the runtime's.
# The text and voice language per disc edition, for each game that compiles engines/alchemy/language.cpp (synthetic guest
# calls, no game data): ./ArkeyanAlchemyLanguageTest_swapforce, _superchargers
foreach(game swapforce superchargers)
    set(test ArkeyanAlchemyLanguageTest_${game})
    arkeyan_game_dir(folder ${game})
    add_executable(${test} ${CMAKE_SOURCE_DIR}/tests/alchemy_language_test.cpp
        ${CMAKE_SOURCE_DIR}/engines/alchemy/language.cpp)
    target_include_directories(${test} PRIVATE ${CMAKE_SOURCE_DIR}/games/trap-team/trapteam/tests/include
        ${folder} .)
    target_include_directories(${test} SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
    target_link_libraries(${test} PRIVATE ArkeyanXenonUtils)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_options(${test} PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
    endif()
endforeach()

# Protocol test of the emulated Skylanders portal (no game data needed): ./ArkeyanPortalTest
add_executable(ArkeyanPortalTest host/portal_emulated.cpp host/portal_mixed.cpp host/portal_identity.cpp host/portal_prompt.cpp ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa/ssa_portal_prompt.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/shared/giants_portal_prompt.cpp ${CMAKE_SOURCE_DIR}/engines/alchemy/shared/swapforce_portal_prompt.cpp ${CMAKE_SOURCE_DIR}/games/superchargers/superchargers/superchargers_portal_prompt.cpp ${CMAKE_SOURCE_DIR}/tests/portal_test.cpp ${CMAKE_SOURCE_DIR}/common/host/figures/figure_data.cpp)
target_include_directories(ArkeyanPortalTest PRIVATE . ${CMAKE_SOURCE_DIR}/games/spyros-adventure/ssa
    ${CMAKE_SOURCE_DIR}/engines/alchemy/shared ${CMAKE_SOURCE_DIR}/games/superchargers/superchargers)
target_link_libraries(ArkeyanPortalTest PRIVATE SDL3::SDL3-static)
