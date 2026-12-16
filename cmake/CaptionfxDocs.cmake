include_guard(GLOBAL)

if(CAPTIONFX_BUILD_DOCS)
  find_package(Doxygen REQUIRED)
  set(DOXYGEN_PROJECT_NAME "CaptionFX")
  set(DOXYGEN_PROJECT_NUMBER ${PROJECT_VERSION})
  set(DOXYGEN_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/docs)
  set(DOXYGEN_USE_MDFILE_AS_MAINPAGE ${PROJECT_SOURCE_DIR}/docs/captionfx.md)
  doxygen_add_docs(captionfx_docs
    ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/docs/captionfx.md
    COMMENT "Generating CaptionFX API documentation")
endif()
