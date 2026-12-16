include_guard(GLOBAL)

set(_captionfx_programs captionfx)
if(CAPTIONFX_BUILD_TOOLS)
  list(APPEND _captionfx_programs captionfx-render)
endif()
if(WIN32)
  # Every DLL the programs load, found the way Windows will find them next to the program:
  # Qt's and ANGLE's, and theirs in turn (ANGLE loads zlib). System DLLs stay out.
  set(_captionfx_dll_dirs)
  if(CAPTIONFX_EGL_INCLUDE_DIR)
    list(APPEND _captionfx_dll_dirs "${CAPTIONFX_EGL_INCLUDE_DIR}/../bin")
  endif()
  if(Qt6_DIR)
    list(APPEND _captionfx_dll_dirs "${Qt6_DIR}/../../../bin")
  endif()
  install(TARGETS ${_captionfx_programs}
          RUNTIME_DEPENDENCIES
            DIRECTORIES ${_captionfx_dll_dirs}
            PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
            POST_EXCLUDE_REGEXES "[Ss]ystem32/" "[Ss]ys[Ww][Oo][Ww]64/"
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  unset(_captionfx_dll_dirs)
else()
  install(TARGETS ${_captionfx_programs} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
unset(_captionfx_programs)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/resources/effects/
  DESTINATION ${CMAKE_INSTALL_DATADIR}/captionfx/effects FILES_MATCHING PATTERN "*.glsl")
if(CAPTIONFX_BACKEND_GNOME)
  # Where GNOME Shell looks for extensions: ~/.local/share/gnome-shell/extensions for the
  # default user install, $XDG_DATA_DIRS/gnome-shell/extensions for a system-wide one.
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/resources/gnome-shell/
          DESTINATION ${CMAKE_INSTALL_DATADIR}/gnome-shell/extensions)
endif()
if(WIN32)
  # The MSVC runtime DLLs, so CaptionFX runs where no Visual C++ redistributable is installed.
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
  include(InstallRequiredSystemLibraries)
  # Qt's plugins (platform, styles, image formats) through windeployqt.
  if(CAPTIONFX_WITH_QT)
    qt_generate_deploy_app_script(TARGET captionfx OUTPUT_SCRIPT _captionfx_qt_deploy
                                  NO_TRANSLATIONS NO_COMPILER_RUNTIME)
    install(SCRIPT ${_captionfx_qt_deploy})
    unset(_captionfx_qt_deploy)
  endif()
elseif(APPLE)
  # Qt's frameworks stay where Qt is (the installed program keeps the build's library
  # paths as its rpath); an .app bundle with them inside is a packaging step of its own
  # (macdeployqt).
  set_target_properties(captionfx PROPERTIES INSTALL_RPATH_USE_LINK_PATH ON)
  if(CAPTIONFX_MEDIA_MAC AND CAPTIONFX_MEDIAREMOTE)
    # MediaRemote's adapter, as built (copied, so its signature stays valid): <prefix>/lib/
    # captionfx/mediaremote-adapter, where mac_now_playing.mm looks for it.
    install(DIRECTORY ${CAPTIONFX_MEDIAREMOTE_DIR}/ DESTINATION lib/captionfx/mediaremote-adapter
            USE_SOURCE_PERMISSIONS)
  endif()
else()
  install(FILES ${PROJECT_SOURCE_DIR}/resources/captionfx.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES ${PROJECT_SOURCE_DIR}/resources/captionfx.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

# `cpack -G DEB` from the build tree produces an installable Debian package.
set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_PACKAGE_VENDOR "${CAPTIONFX_PROJECT_COMPANY}")
set(CPACK_PACKAGE_CONTACT "${CAPTIONFX_PROJECT_AUTHOR} <${CAPTIONFX_PROJECT_EMAIL}>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "${PROJECT_HOMEPAGE_URL}")
set(CPACK_RESOURCE_FILE_LICENSE ${PROJECT_SOURCE_DIR}/LICENSE)
if(WIN32)
  set(CPACK_GENERATOR ZIP)  # a ZIP of the install tree
else()
  set(CPACK_GENERATOR DEB)
endif()
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_SECTION x11)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
include(CPack)
