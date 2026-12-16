include_guard(GLOBAL)

# The version header is generated from PROJECT.txt (via project()) so every
# target agrees on the version.
set(CAPTIONFX_GENERATED_INCLUDE_DIR ${PROJECT_BINARY_DIR}/generated/include)
configure_file(${PROJECT_SOURCE_DIR}/cmake/version.hpp.in
  ${CAPTIONFX_GENERATED_INCLUDE_DIR}/captionfx/version.hpp @ONLY)

# Platform-free rendering, analysis, and configuration.
add_library(captionfx_core STATIC
  ${PROJECT_SOURCE_DIR}/src/core/analyzer.cpp
  ${PROJECT_SOURCE_DIR}/src/core/classic.cpp
  ${PROJECT_SOURCE_DIR}/src/core/config.cpp
  ${PROJECT_SOURCE_DIR}/src/core/effects.cpp
  ${PROJECT_SOURCE_DIR}/src/core/engine.cpp
  ${PROJECT_SOURCE_DIR}/src/core/geometry.cpp
  ${PROJECT_SOURCE_DIR}/src/core/mood.cpp
  ${PROJECT_SOURCE_DIR}/src/core/protocol.cpp
  ${PROJECT_SOURCE_DIR}/src/core/window_report.cpp
  ${PROJECT_SOURCE_DIR}/src/core/shader_common.cpp
  ${PROJECT_SOURCE_DIR}/src/core/status.cpp
  ${PROJECT_SOURCE_DIR}/src/core/surface.cpp
  ${PROJECT_SOURCE_DIR}/src/core/test_signals.cpp
  ${PROJECT_SOURCE_DIR}/src/core/title_picker.cpp
  ${PROJECT_SOURCE_DIR}/src/core/title_style.cpp
  ${PROJECT_SOURCE_DIR}/src/core/title_transition.cpp
  ${PROJECT_SOURCE_DIR}/src/core/wav.cpp)
add_library(captionfx::core ALIAS captionfx_core)
target_compile_features(captionfx_core PUBLIC cxx_std_20)
target_include_directories(captionfx_core PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CAPTIONFX_GENERATED_INCLUDE_DIR}>)
target_link_libraries(captionfx_core PUBLIC Threads::Threads)
# Lets a build tree find the bundled example effects before they are installed.
target_compile_definitions(captionfx_core PRIVATE
  CAPTIONFX_SOURCE_EFFECTS_DIR="${PROJECT_SOURCE_DIR}/resources/effects"
  CAPTIONFX_BUILD_DIR="${PROJECT_BINARY_DIR}")
captionfx_apply_project_options(captionfx_core)

# GLSL shader effects behind captionfx::ShaderRenderer.
if(CAPTIONFX_SHADERS)
  add_library(captionfx_shader STATIC ${PROJECT_SOURCE_DIR}/src/shader/gl_shader_renderer.cpp)
  if(APPLE)
    target_link_libraries(captionfx_shader PUBLIC captionfx_core PRIVATE "-framework OpenGL")
  else()
    target_link_libraries(captionfx_shader PUBLIC captionfx_core PRIVATE captionfx_dep_egl)
  endif()
else()
  add_library(captionfx_shader STATIC ${PROJECT_SOURCE_DIR}/src/shader/no_shader.cpp)
  target_link_libraries(captionfx_shader PUBLIC captionfx_core)
endif()
add_library(captionfx::shader ALIAS captionfx_shader)
captionfx_apply_project_options(captionfx_shader)

# Text rasterization behind captionfx::TextRenderer.
if(CAPTIONFX_TEXT_FREETYPE)
  add_library(captionfx_text STATIC ${PROJECT_SOURCE_DIR}/src/text/freetype_text.cpp)
  target_link_libraries(captionfx_text PUBLIC captionfx_core PRIVATE captionfx_dep_fonts)
elseif(CAPTIONFX_TEXT_GDI)
  add_library(captionfx_text STATIC ${PROJECT_SOURCE_DIR}/src/text/gdi_text.cpp)
  target_link_libraries(captionfx_text PUBLIC captionfx_core PRIVATE captionfx_dep_win32)
elseif(CAPTIONFX_TEXT_CORETEXT)
  add_library(captionfx_text STATIC ${PROJECT_SOURCE_DIR}/src/text/coretext_text.cpp)
  target_link_libraries(captionfx_text PUBLIC captionfx_core
                        PRIVATE "-framework CoreText" "-framework CoreGraphics" "-framework CoreFoundation")
else()
  add_library(captionfx_text STATIC ${PROJECT_SOURCE_DIR}/src/text/no_text.cpp)
  target_link_libraries(captionfx_text PUBLIC captionfx_core)
endif()
add_library(captionfx::text ALIAS captionfx_text)
captionfx_apply_project_options(captionfx_text)

# System-output capture behind captionfx::AudioSource.
if(CAPTIONFX_AUDIO_PULSE)
  add_library(captionfx_audio STATIC ${PROJECT_SOURCE_DIR}/src/audio/pulse_source.cpp)
  target_link_libraries(captionfx_audio PUBLIC captionfx_core PRIVATE captionfx_dep_pulse)
elseif(CAPTIONFX_AUDIO_WASAPI)
  add_library(captionfx_audio STATIC ${PROJECT_SOURCE_DIR}/src/audio/wasapi_source.cpp)
  target_link_libraries(captionfx_audio PUBLIC captionfx_core PRIVATE captionfx_dep_wasapi)
elseif(CAPTIONFX_AUDIO_COREAUDIO)
  add_library(captionfx_audio STATIC ${PROJECT_SOURCE_DIR}/src/audio/coreaudio_tap_source.mm)
  target_compile_options(captionfx_audio PRIVATE -fobjc-arc)
  target_link_libraries(captionfx_audio PUBLIC captionfx_core
                        PRIVATE "-framework CoreAudio" "-framework Foundation")
else()
  add_library(captionfx_audio STATIC ${PROJECT_SOURCE_DIR}/src/audio/no_audio.cpp)
  target_link_libraries(captionfx_audio PUBLIC captionfx_core)
endif()
add_library(captionfx::audio ALIAS captionfx_audio)
captionfx_apply_project_options(captionfx_audio)

# Now-playing metadata behind captionfx::NowPlaying.
if(CAPTIONFX_MEDIA_MPRIS)
  add_library(captionfx_media STATIC ${PROJECT_SOURCE_DIR}/src/media/mpris_now_playing.cpp)
  target_link_libraries(captionfx_media PUBLIC captionfx_core PRIVATE captionfx_dep_sdbus)
elseif(CAPTIONFX_MEDIA_WINRT)
  add_library(captionfx_media STATIC ${PROJECT_SOURCE_DIR}/src/media/winrt_now_playing.cpp)
  target_link_libraries(captionfx_media PUBLIC captionfx_core PRIVATE captionfx_dep_winrt)
elseif(CAPTIONFX_MEDIA_MAC)
  add_library(captionfx_media STATIC ${PROJECT_SOURCE_DIR}/src/media/mac_now_playing.mm)
  target_compile_options(captionfx_media PRIVATE -fobjc-arc)
  target_link_libraries(captionfx_media PUBLIC captionfx_core PRIVATE "-framework AppKit" "-framework Foundation")
  if(CAPTIONFX_MEDIAREMOTE)
    # MediaRemote's "now playing", any player's (third_party/mediaremote-adapter/CAPTIONFX.md):
    # its framework, built (not its test client), and the scripts that run it, together in
    # one folder that mac_now_playing.mm finds next to the program or here in the build tree.
    add_subdirectory(${PROJECT_SOURCE_DIR}/third_party/mediaremote-adapter
                     ${PROJECT_BINARY_DIR}/third_party/mediaremote-adapter EXCLUDE_FROM_ALL)
    set(CAPTIONFX_MEDIAREMOTE_DIR ${PROJECT_BINARY_DIR}/mediaremote-adapter)
    set_target_properties(MediaRemoteAdapter PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CAPTIONFX_MEDIAREMOTE_DIR})
    foreach(_captionfx_file ${PROJECT_SOURCE_DIR}/resources/macos/captionfx-now-playing.pl
                            ${PROJECT_SOURCE_DIR}/third_party/mediaremote-adapter/bin/mediaremote-adapter.pl
                            ${PROJECT_SOURCE_DIR}/third_party/mediaremote-adapter/LICENSE)
      get_filename_component(_captionfx_name ${_captionfx_file} NAME)
      configure_file(${_captionfx_file} ${CAPTIONFX_MEDIAREMOTE_DIR}/${_captionfx_name} COPYONLY)
    endforeach()
    unset(_captionfx_file)
    unset(_captionfx_name)
    add_dependencies(captionfx_media MediaRemoteAdapter)
    target_compile_definitions(captionfx_media PRIVATE CAPTIONFX_MEDIAREMOTE_BUILD_DIR="${CAPTIONFX_MEDIAREMOTE_DIR}")
  endif()
else()
  add_library(captionfx_media STATIC ${PROJECT_SOURCE_DIR}/src/media/no_media.cpp)
  target_link_libraries(captionfx_media PUBLIC captionfx_core)
endif()
add_library(captionfx::media ALIAS captionfx_media)
captionfx_apply_project_options(captionfx_media)

# Title-bar overlay behind captionfx::OverlayBackend.
# The session picks one at run time (overlay.cpp): KWin on Plasma Wayland, GNOME Shell on
# GNOME Wayland, else X11; on Windows the Win32 one.
add_library(captionfx_overlay STATIC ${PROJECT_SOURCE_DIR}/src/overlay/overlay.cpp)
add_library(captionfx::overlay ALIAS captionfx_overlay)
target_link_libraries(captionfx_overlay PUBLIC captionfx_core)
if(CAPTIONFX_BACKEND_X11)
  target_sources(captionfx_overlay PRIVATE ${PROJECT_SOURCE_DIR}/src/overlay/x11_overlay.cpp)
  target_link_libraries(captionfx_overlay PRIVATE X11::X11 X11::Xext)
  target_compile_definitions(captionfx_overlay PRIVATE CAPTIONFX_HAVE_X11=1)
endif()
if(CAPTIONFX_BACKEND_WIN32)
  target_sources(captionfx_overlay PRIVATE ${PROJECT_SOURCE_DIR}/src/overlay/win32_overlay.cpp)
  target_link_libraries(captionfx_overlay PRIVATE captionfx_dep_win32)
  target_compile_definitions(captionfx_overlay PRIVATE CAPTIONFX_HAVE_WIN32=1)
endif()
if(CAPTIONFX_BACKEND_GNOME)
  target_sources(captionfx_overlay PRIVATE ${PROJECT_SOURCE_DIR}/src/overlay/gnome_overlay.cpp)
  target_link_libraries(captionfx_overlay PRIVATE PkgConfig::CAPTIONFX_GNOME_SDBUS)
  target_compile_definitions(captionfx_overlay PRIVATE CAPTIONFX_HAVE_GNOME=1)
endif()
if(CAPTIONFX_BACKEND_KWIN)
  target_sources(captionfx_overlay PRIVATE
    ${PROJECT_SOURCE_DIR}/src/overlay/kwin_overlay.cpp ${CAPTIONFX_WAYLAND_PROTOCOL_SOURCES})
  target_include_directories(captionfx_overlay PRIVATE ${CAPTIONFX_WAYLAND_PROTOCOL_INCLUDE_DIR})
  target_link_libraries(captionfx_overlay PRIVATE captionfx_dep_kwin)
  target_compile_definitions(captionfx_overlay PRIVATE CAPTIONFX_HAVE_KWIN=1)
  # wayland-scanner's generated C: no warnings for generated code.
  set_source_files_properties(${CAPTIONFX_WAYLAND_PROTOCOL_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
endif()
captionfx_apply_project_options(captionfx_overlay)

# Toolkit-free runtime shared by the headless daemon and the Qt frontend.
add_library(captionfx_runtime STATIC
  ${PROJECT_SOURCE_DIR}/src/app/autostart.cpp
  ${PROJECT_SOURCE_DIR}/src/app/controller.cpp
  ${PROJECT_SOURCE_DIR}/src/app/headless.cpp)
add_library(captionfx::runtime ALIAS captionfx_runtime)
target_include_directories(captionfx_runtime PUBLIC ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(captionfx_runtime PUBLIC
  captionfx_core captionfx_text captionfx_audio captionfx_media captionfx_overlay captionfx_shader)
target_compile_definitions(captionfx_runtime PUBLIC ${CAPTIONFX_BACKEND_DEFINITIONS})
if(WIN32)
  target_link_libraries(captionfx_runtime PRIVATE advapi32)  # the autostart entry (registry)
endif()
captionfx_apply_project_options(captionfx_runtime)
