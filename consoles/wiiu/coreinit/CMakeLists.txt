# The operating system's calls: threads, synchronisation, heaps, time, what the C library asks (coreinit.h).
add_library(ArkeyanWiiuCoreinit STATIC heap.cpp memory.cpp runtime_library.cpp sync.cpp thread.cpp time.cpp)
target_link_libraries(ArkeyanWiiuCoreinit PUBLIC ArkeyanWiiuGuest)
arkeyan_quality(ArkeyanWiiuCoreinit)

# The calls as the game makes them, on real threads and a real address space: ./ArkeyanWiiuCoreinitTest
set(COREINIT_TEST_PLATFORM ${CMAKE_SOURCE_DIR}/runtime/platform/platform_posix.cpp)
if(WIN32)
    set(COREINIT_TEST_PLATFORM ${CMAKE_SOURCE_DIR}/runtime/platform/platform_win32.cpp)
    set_source_files_properties(${COREINIT_TEST_PLATFORM} PROPERTIES COMPILE_DEFINITIONS _WIN32_WINNT=0x0A00)
endif()
add_executable(ArkeyanWiiuCoreinitTest coreinit_test.cpp ${COREINIT_TEST_PLATFORM}
    ${CMAKE_SOURCE_DIR}/runtime/host/pause.cpp
    ${CMAKE_SOURCE_DIR}/runtime/memory.cpp ${CMAKE_SOURCE_DIR}/runtime/kernel/guest_format.cpp)
target_link_libraries(ArkeyanWiiuCoreinitTest PRIVATE ArkeyanWiiuCoreinit $<$<BOOL:${WIN32}>:winmm>)
arkeyan_add_tests(ArkeyanWiiuCoreinitTest)
