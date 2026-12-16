include_guard(GLOBAL)

# Resolve which platform backends are compiled in. Each backend contributes a
# CAPTIONFX_HAVE_* compile definition so the application can pick a default at runtime.
if(APPLE)
  # No title bar overlay on macOS (the desktop widget and the menu bar item show the effect);
  # the Linux and Windows backends can't build here, whatever the cache says.
  foreach(_captionfx_other BACKEND_X11 BACKEND_KWIN BACKEND_GNOME AUDIO_PULSE MEDIA_MPRIS TEXT_FREETYPE
                           BACKEND_WIN32 AUDIO_WASAPI MEDIA_WINRT TEXT_GDI SHADERS_ANGLE)
    if(CAPTIONFX_${_captionfx_other})
      set(CAPTIONFX_${_captionfx_other} OFF CACHE BOOL "" FORCE)
    endif()
  endforeach()
  unset(_captionfx_other)
  # The Core Audio tap, the AppleScript players and the widget's window settings are
  # Objective-C++ (.mm).
  enable_language(OBJCXX)
elseif(WIN32)
  # The Linux backends cannot build here, whatever the cache says.
  foreach(_captionfx_linux BACKEND_X11 BACKEND_KWIN BACKEND_GNOME AUDIO_PULSE MEDIA_MPRIS TEXT_FREETYPE)
    if(CAPTIONFX_${_captionfx_linux})
      message(STATUS "CAPTIONFX_${_captionfx_linux} is Linux-only; turned off on Windows")
      set(CAPTIONFX_${_captionfx_linux} OFF CACHE BOOL "" FORCE)
    endif()
  endforeach()
  unset(_captionfx_linux)
  if(NOT CAPTIONFX_BACKEND_WIN32)
    message(FATAL_ERROR "No overlay backend selected; enable CAPTIONFX_BACKEND_WIN32")
  endif()
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "captionfx needs a 64-bit Windows build")
  endif()
else()
  foreach(_captionfx_windows BACKEND_WIN32 AUDIO_WASAPI MEDIA_WINRT TEXT_GDI AUDIO_COREAUDIO MEDIA_MAC TEXT_CORETEXT)
    if(CAPTIONFX_${_captionfx_windows})
      set(CAPTIONFX_${_captionfx_windows} OFF CACHE BOOL "" FORCE)
    endif()
  endforeach()
  unset(_captionfx_windows)
  if(NOT CAPTIONFX_BACKEND_X11)
    message(FATAL_ERROR "No overlay backend selected; enable CAPTIONFX_BACKEND_X11")
  endif()
endif()

set(CAPTIONFX_BACKEND_DEFINITIONS)
foreach(_captionfx_backend X11 WIN32 AUDIO_PULSE AUDIO_WASAPI AUDIO_COREAUDIO MEDIA_MPRIS MEDIA_WINRT MEDIA_MAC
                           TEXT_FREETYPE TEXT_GDI TEXT_CORETEXT SHADERS)
  if(_captionfx_backend STREQUAL "X11" OR _captionfx_backend STREQUAL "WIN32")
    set(_captionfx_enabled ${CAPTIONFX_BACKEND_${_captionfx_backend}})
  else()
    set(_captionfx_enabled ${CAPTIONFX_${_captionfx_backend}})
  endif()
  if(_captionfx_enabled)
    list(APPEND CAPTIONFX_BACKEND_DEFINITIONS CAPTIONFX_HAVE_${_captionfx_backend}=1)
  endif()
endforeach()
unset(_captionfx_backend)
unset(_captionfx_enabled)
message(STATUS "captionfx backends: ${CAPTIONFX_BACKEND_DEFINITIONS}")
