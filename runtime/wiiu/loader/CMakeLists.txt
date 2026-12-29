# Reads and links a Wii U executable (RPX): the translation's tool, the builder and the host share it. No guest header.
add_library(ArkeyanWiiuLink STATIC rpx.cpp link.cpp)
target_include_directories(ArkeyanWiiuLink PUBLIC ${CMAKE_SOURCE_DIR}/runtime)
target_link_libraries(ArkeyanWiiuLink PRIVATE ArkeyanMiniz)
arkeyan_quality(ArkeyanWiiuLink)

add_executable(ArkeyanRpxLink ${CMAKE_SOURCE_DIR}/tools/wiiu/rpx_link.cpp)
target_link_libraries(ArkeyanRpxLink PRIVATE ArkeyanWiiuLink)
arkeyan_quality(ArkeyanRpxLink)

add_executable(ArkeyanWiiuLinkTest link_test.cpp)
target_link_libraries(ArkeyanWiiuLinkTest PRIVATE ArkeyanWiiuLink ArkeyanMiniz)
arkeyan_add_tests(ArkeyanWiiuLinkTest)
