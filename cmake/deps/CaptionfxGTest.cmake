include_guard(GLOBAL)

# The system's GoogleTest (a distribution package, vcpkg); where there is none (macOS, with
# no package manager), the pinned release is fetched and built with the tests.
find_package(GTest QUIET)
if(NOT GTest_FOUND)
  include(FetchContent)
  message(STATUS "GoogleTest not installed: fetching v1.17.0")
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
  if(NOT TARGET GTest::gtest_main)
    add_library(GTest::gtest ALIAS gtest)
    add_library(GTest::gtest_main ALIAS gtest_main)
  endif()
endif()
