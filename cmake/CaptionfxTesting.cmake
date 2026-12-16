include_guard(GLOBAL)

# Hardware-independent unit tests; nothing here needs a display or audio server.
if(CAPTIONFX_BUILD_TESTING)
  add_executable(captionfx_tests
    ${PROJECT_SOURCE_DIR}/tests/analyzer_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/classic_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/config_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/engine_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/geometry_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/mood_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/protocol_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/window_report_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/shader_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/status_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/surface_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/title_style_tests.cpp
    ${PROJECT_SOURCE_DIR}/tests/title_tests.cpp)
  target_link_libraries(captionfx_tests PRIVATE captionfx_core captionfx_shader GTest::gtest_main)
  captionfx_apply_project_options(captionfx_tests)
  include(GoogleTest)
  gtest_discover_tests(captionfx_tests DISCOVERY_MODE PRE_TEST
    PROPERTIES ENVIRONMENT "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/lsan.supp")

  if(CAPTIONFX_BUILD_TOOLS)
    # Smoke-test every draw mode through the offline renderer.
    foreach(_captionfx_draw bars peak fft scope squares sparkles flash_squares flash_gradient title_glow)
      add_test(NAME render_${_captionfx_draw}
        COMMAND captionfx-render --draw ${_captionfx_draw} --frames 2
                ${PROJECT_BINARY_DIR}/render_${_captionfx_draw}.png)
      set_tests_properties(render_${_captionfx_draw} PROPERTIES
        ENVIRONMENT "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/lsan.supp")
    endforeach()
    foreach(_captionfx_draw scope fft sparkles flash_squares flash_gradient squares peak bars)
      add_test(NAME render_classic_${_captionfx_draw}
        COMMAND captionfx-render --classic --draw ${_captionfx_draw} --frames 2
                ${PROJECT_BINARY_DIR}/render_classic_${_captionfx_draw}.png)
      set_tests_properties(render_classic_${_captionfx_draw} PROPERTIES
        ENVIRONMENT "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/lsan.supp")
    endforeach()
    unset(_captionfx_draw)
  endif()
endif()
