# Unit tests (CPU only)
add_executable(test_core unit/test_core.c)
target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_core PRIVATE hem_core)
hem_set_warnings(test_core)
add_test(NAME unit.core COMMAND test_core)
set_tests_properties(unit.core PROPERTIES LABELS "unit")

# GPU tests (need an adapter; CI uses software Vulkan / WARP)
add_test(NAME gpu.selftest COMMAND hem-cli --gpu-selftest)
add_test(NAME gpu.info COMMAND hem-cli --gpu-info)
set_tests_properties(gpu.selftest gpu.info PROPERTIES LABELS "gpu")

# GUI smoke test (needs a display; CI uses xvfb)
if(HEM_BUILD_APP)
  add_test(NAME gui.smoke
           COMMAND hem --smoke-test 30 --size 1280x720 --screenshot ${CMAKE_BINARY_DIR}/smoke.png)
  set_tests_properties(gui.smoke PROPERTIES LABELS "gui")
endif()
