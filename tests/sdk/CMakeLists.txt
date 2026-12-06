# Builds the public API test against an installed SDK, the way a client project would:
#   cmake -S tests/sdk -B build-sdk -DCMAKE_PREFIX_PATH=<sdk prefix>
cmake_minimum_required(VERSION 3.24)
project(hem_sdk_client LANGUAGES C)

find_package(hem REQUIRED CONFIG)
message(STATUS "hem SDK ${hem_VERSION} from ${hem_DIR}")

add_executable(test_api ${CMAKE_CURRENT_SOURCE_DIR}/../api/test_api.c)
target_link_libraries(test_api PRIVATE hem::hem)
if(UNIX)
  target_link_libraries(test_api PRIVATE m)
endif()
if(WIN32)
  add_custom_command(TARGET test_api POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_RUNTIME_DLLS:test_api> $<TARGET_FILE_DIR:test_api>
    COMMAND_EXPAND_LISTS)
endif()
