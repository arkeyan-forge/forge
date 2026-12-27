# snd_core and snd_user (docs/runtime/wiiu/sound.md): AX's voices mixed on the host, on the Xbox 360 host's audio
# output.
add_library(ArkeyanWiiuSnd STATIC mixer.cpp snd.cpp ${CMAKE_SOURCE_DIR}/runtime/host/audio.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/pause.cpp ${CMAKE_SOURCE_DIR}/runtime/host/portal_adpcm.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/portal_identity.cpp ${CMAKE_SOURCE_DIR}/runtime/host/portal_speaker.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/windows_devices.cpp)
target_link_libraries(ArkeyanWiiuSnd PUBLIC ArkeyanWiiuGuest PRIVATE SDL3::SDL3-static)
if(WIN32)
    target_link_libraries(ArkeyanWiiuSnd PRIVATE cfgmgr32)
endif()
arkeyan_quality(ArkeyanWiiuSnd)

# The voices and the calls of a made-up game down to the host's samples (no game data, no audio device):
# ./ArkeyanWiiuSndTest
add_executable(ArkeyanWiiuSndTest snd_test.cpp ${CMAKE_SOURCE_DIR}/runtime/gpu/frame_stats.cpp)
target_link_libraries(ArkeyanWiiuSndTest PRIVATE ArkeyanWiiuSnd SDL3::SDL3-static)
arkeyan_add_tests(ArkeyanWiiuSndTest)
