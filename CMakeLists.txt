cmake_minimum_required(VERSION 3.24)
# Name, version, description, and homepage all come from PROJECT.txt.
include(cmake/CaptionfxVersion.cmake)
# macOS: runs on 14.4 and later (what Qt 6.12 is built for; the system audio tap needs 14.2 and checks).
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "14.4" CACHE STRING "Oldest macOS CaptionFX runs on")
endif()
project(captionfx
  VERSION ${CAPTIONFX_PROJECT_VERSION}
  DESCRIPTION "${CAPTIONFX_PROJECT_DESCRIPTION}"
  HOMEPAGE_URL "${CAPTIONFX_PROJECT_URL}"
  LANGUAGES CXX)

# Keep this file as the readable build map. Implementation details live in
# purpose-specific modules; dependency discovery lives under cmake/deps.
include(GNUInstallDirs)
include(CTest)

include(cmake/CaptionfxOptions.cmake)
include(cmake/CaptionfxProjectOptions.cmake)
include(cmake/CaptionfxPlatform.cmake)
include(cmake/CaptionfxDependencies.cmake)
include(cmake/CaptionfxLibraries.cmake)
include(cmake/CaptionfxApps.cmake)
include(cmake/CaptionfxTesting.cmake)
include(cmake/CaptionfxDocs.cmake)
include(cmake/CaptionfxPackaging.cmake)
