include_guard(GLOBAL)

# PROJECT.txt is the single source of truth for project metadata, including the
# version. Every CMake module in this tree reads it through this file.
#
# Each "key   value" line becomes CAPTIONFX_PROJECT_<KEY> in the caller's scope.
set(CAPTIONFX_PROJECT_FILE "${CMAKE_CURRENT_LIST_DIR}/../PROJECT.txt")
get_filename_component(CAPTIONFX_PROJECT_FILE "${CAPTIONFX_PROJECT_FILE}" ABSOLUTE)
if(NOT EXISTS "${CAPTIONFX_PROJECT_FILE}")
  message(FATAL_ERROR "Project metadata file not found: ${CAPTIONFX_PROJECT_FILE}")
endif()

# Re-run configuration whenever the metadata changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CAPTIONFX_PROJECT_FILE}")

file(STRINGS "${CAPTIONFX_PROJECT_FILE}" _captionfx_project_lines)
foreach(_captionfx_line IN LISTS _captionfx_project_lines)
  if(_captionfx_line MATCHES "^([A-Za-z_]+)[ \t]+(.+)$")
    string(TOUPPER "${CMAKE_MATCH_1}" _captionfx_key)
    string(STRIP "${CMAKE_MATCH_2}" _captionfx_value)
    set(CAPTIONFX_PROJECT_${_captionfx_key} "${_captionfx_value}")
  endif()
endforeach()
unset(_captionfx_project_lines)
unset(_captionfx_line)
unset(_captionfx_key)
unset(_captionfx_value)

if(NOT CAPTIONFX_PROJECT_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR
    "PROJECT.txt version must be MAJOR.MINOR.PATCH, got '${CAPTIONFX_PROJECT_VERSION}'")
endif()
set(CAPTIONFX_PROJECT_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(CAPTIONFX_PROJECT_VERSION_MINOR "${CMAKE_MATCH_2}")
set(CAPTIONFX_PROJECT_VERSION_PATCH "${CMAKE_MATCH_3}")
