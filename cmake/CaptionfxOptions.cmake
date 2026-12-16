include_guard(GLOBAL)

# Public build switches are centralized here so presets and parent projects see one surface.
option(CAPTIONFX_BUILD_EVERYTHING "Build all supported components, tests, and documentation" OFF)
option(CAPTIONFX_BUILD_TESTING "Build tests" ${PROJECT_IS_TOP_LEVEL})
option(CAPTIONFX_BUILD_TOOLS "Build developer tools (captionfx-render)" ON)
option(CAPTIONFX_BUILD_DOCS "Build Doxygen API documentation" OFF)
option(CAPTIONFX_WITH_QT "Build the Qt 6 tray icon and settings window" ON)
option(CAPTIONFX_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(CAPTIONFX_ENABLE_THREAD_SANITIZER "Enable ThreadSanitizer" OFF)
option(CAPTIONFX_ENABLE_HARDENING "Enable compiler and linker hardening" ON)
option(CAPTIONFX_WARNINGS_AS_ERRORS "Treat project warnings as errors" OFF)

# Platform backends; the defaults follow the platform and are resolved in
# CaptionfxPlatform.cmake. Linux: X11, KWin, GNOME, PulseAudio protocol, MPRIS, FreeType.
# Windows: Win32 overlay, WASAPI, the system media session (WinRT), GDI text.
# macOS: no title bar overlay; a Core Audio tap, MediaRemote (Music/Spotify through AppleScript
# where it doesn't answer), Core Text.
option(CAPTIONFX_BACKEND_X11 "X11 title-bar overlay" ${UNIX})
option(CAPTIONFX_BACKEND_KWIN "KDE Plasma (Wayland) overlay through a KWin script and layer-shell" ${UNIX})
option(CAPTIONFX_BACKEND_GNOME "GNOME (Wayland) overlay through CaptionFX's GNOME Shell extension" ${UNIX})
option(CAPTIONFX_AUDIO_PULSE "Audio capture through the PulseAudio protocol (PulseAudio or pipewire-pulse)" ${UNIX})
option(CAPTIONFX_MEDIA_MPRIS "Now-playing titles through MPRIS (sd-bus)" ${UNIX})
option(CAPTIONFX_SHADERS "GLSL shader effects through EGL and OpenGL ES 3" ON)
option(CAPTIONFX_SHADERS_ANGLE "Shader effects through ANGLE's EGL and OpenGL ES (vcpkg's angle port) instead of the system's"
       ${WIN32})
option(CAPTIONFX_WIDGET_LAYERSHELL
       "Desktop widget as a wlr-layer-shell surface on Wayland compositors that offer it (KDE Plasma): no focus, placeable (LayerShellQt 6)"
       ${UNIX})
option(CAPTIONFX_TEXT_FREETYPE "Title text through FreeType, HarfBuzz and Fontconfig" ${UNIX})
option(CAPTIONFX_BACKEND_WIN32 "Windows title-bar overlay (layered window over the DWM frame)" ${WIN32})
option(CAPTIONFX_AUDIO_WASAPI "Audio capture through WASAPI loopback (Windows)" ${WIN32})
option(CAPTIONFX_MEDIA_WINRT "Now-playing titles through the system media session (Windows, C++/WinRT)" ${WIN32})
option(CAPTIONFX_TEXT_GDI "Title text through GDI (Windows)" ${WIN32})
option(CAPTIONFX_AUDIO_COREAUDIO "System audio through a Core Audio process tap (macOS 14.2+)" ${APPLE})
option(CAPTIONFX_MEDIA_MAC "Now-playing titles from Music and Spotify through AppleScript (macOS)" ${APPLE})
option(CAPTIONFX_MEDIAREMOTE "With CAPTIONFX_MEDIA_MAC: any player's titles through MediaRemote (mediaremote-adapter, a private API)"
       ${APPLE})
option(CAPTIONFX_TEXT_CORETEXT "Title text through Core Text (macOS)" ${APPLE})

if(CAPTIONFX_BUILD_EVERYTHING)
  set(CAPTIONFX_BUILD_TESTING ON CACHE BOOL "Build tests" FORCE)
  set(CAPTIONFX_BUILD_TOOLS ON CACHE BOOL "Build developer tools (captionfx-render)" FORCE)
  set(CAPTIONFX_BUILD_DOCS ON CACHE BOOL "Build Doxygen API documentation" FORCE)
endif()
