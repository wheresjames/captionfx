include_guard(GLOBAL)

# The user-facing program: tray + settings with Qt, or headless without it.
set(_captionfx_app_sources ${PROJECT_SOURCE_DIR}/src/app/main.cpp)
if(CAPTIONFX_WITH_QT)
  list(APPEND _captionfx_app_sources
    ${PROJECT_SOURCE_DIR}/src/app/app.cpp
    ${PROJECT_SOURCE_DIR}/src/app/app.hpp
    ${PROJECT_SOURCE_DIR}/src/app/desktop_widget.cpp
    ${PROJECT_SOURCE_DIR}/src/app/desktop_widget.hpp
    ${PROJECT_SOURCE_DIR}/src/app/effect_options.cpp
    ${PROJECT_SOURCE_DIR}/src/app/effect_options.hpp
    ${PROJECT_SOURCE_DIR}/src/app/settings_dialog.cpp
    ${PROJECT_SOURCE_DIR}/src/app/settings_dialog.hpp
    ${PROJECT_SOURCE_DIR}/src/app/shader_editor.cpp
    ${PROJECT_SOURCE_DIR}/src/app/shader_editor.hpp
    ${PROJECT_SOURCE_DIR}/src/app/tray_display.cpp
    ${PROJECT_SOURCE_DIR}/src/app/tray_display.hpp
    ${PROJECT_SOURCE_DIR}/src/app/widget_win32.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widget_win32.hpp
    ${PROJECT_SOURCE_DIR}/src/app/widget_x11.cpp
    ${PROJECT_SOURCE_DIR}/src/app/widget_x11.hpp)
endif()
add_executable(captionfx ${_captionfx_app_sources})
target_link_libraries(captionfx PRIVATE captionfx_runtime)
if(CAPTIONFX_WITH_QT)
  # A Windows GUI program: no console window of its own. --status and --quit still print
  # to the console they were started from (main.cpp attaches to it).
  set_target_properties(captionfx PROPERTIES AUTOMOC ON WIN32_EXECUTABLE ON)
  target_link_libraries(captionfx PRIVATE Qt6::Widgets Qt6::Network)
  target_compile_definitions(captionfx PRIVATE CAPTIONFX_WITH_QT=1)
  if(APPLE)
    # The desktop widget's and the app's native window settings (widget_mac.mm), and an
    # Info.plist inside the binary: macOS reads the permission prompts' wording from it
    # (system audio recording, asking Music and Spotify) and keeps the app out of the Dock.
    target_sources(captionfx PRIVATE ${PROJECT_SOURCE_DIR}/src/app/widget_mac.mm
                                     ${PROJECT_SOURCE_DIR}/src/app/widget_mac.hpp)
    set_source_files_properties(${PROJECT_SOURCE_DIR}/src/app/widget_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    configure_file(${PROJECT_SOURCE_DIR}/resources/macos/Info.plist.in ${PROJECT_BINARY_DIR}/Info.plist @ONLY)
    target_link_options(captionfx PRIVATE "LINKER:-sectcreate,__TEXT,__info_plist,${PROJECT_BINARY_DIR}/Info.plist")
    set_property(TARGET captionfx APPEND PROPERTY LINK_DEPENDS ${PROJECT_BINARY_DIR}/Info.plist)
    target_link_libraries(captionfx PRIVATE "-framework AppKit")
  endif()
  if(WIN32)
    # The desktop widget's AppBar (widget_win32.cpp).
    target_link_libraries(captionfx PRIVATE shell32)
  endif()
  if(CAPTIONFX_BACKEND_X11)
    # The desktop widget's struts and work area (widget_x11.cpp).
    target_link_libraries(captionfx PRIVATE X11::X11)
  endif()
  if(CAPTIONFX_WIDGET_LAYERSHELL)
    # The desktop widget as a layer-shell surface on Wayland (desktop_widget.cpp).
    target_link_libraries(captionfx PRIVATE LayerShellQt::Interface PkgConfig::CAPTIONFX_WIDGET_WAYLAND)
    target_compile_definitions(captionfx PRIVATE CAPTIONFX_HAVE_LAYERSHELL=1)
  endif()
else()
  target_compile_definitions(captionfx PRIVATE CAPTIONFX_WITH_QT=0)
endif()
captionfx_apply_project_options(captionfx)

# Windows: each program's icon and version information (resources/windows/captionfx.rc.in).
function(captionfx_windows_resources target description)
  if(NOT WIN32)
    return()
  endif()
  set(CAPTIONFX_RC_NAME ${target})
  set(CAPTIONFX_RC_DESCRIPTION "${description}")
  set(CAPTIONFX_WINDOWS_ICON "${PROJECT_SOURCE_DIR}/resources/windows/captionfx.ico")
  file(TO_CMAKE_PATH "${CAPTIONFX_WINDOWS_ICON}" CAPTIONFX_WINDOWS_ICON)
  configure_file(${PROJECT_SOURCE_DIR}/resources/windows/captionfx.rc.in ${PROJECT_BINARY_DIR}/${target}.rc @ONLY)
  target_sources(${target} PRIVATE ${PROJECT_BINARY_DIR}/${target}.rc)
endfunction()
captionfx_windows_resources(captionfx "CaptionFX")
unset(_captionfx_app_sources)

# Offline renderer for tuning effects; needs no display or audio device.
if(CAPTIONFX_BUILD_TOOLS)
  add_executable(captionfx-render
    ${PROJECT_SOURCE_DIR}/src/tools/render_main.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/png_writer.cpp)
  target_link_libraries(captionfx-render PRIVATE captionfx_core captionfx_text captionfx_shader)
  captionfx_apply_project_options(captionfx-render)
  captionfx_windows_resources(captionfx-render "CaptionFX effect renderer")
endif()
