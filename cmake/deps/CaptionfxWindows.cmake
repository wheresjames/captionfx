include_guard(GLOBAL)

# The Windows backends use only the Windows SDK: Win32 and DWM for the overlay, GDI for
# text, WASAPI (COM) for audio, and C++/WinRT (its headers ship with the SDK) for the
# system media session.
if(NOT MSVC)
  message(FATAL_ERROR "The Windows backends are built with MSVC (Visual Studio or its Build Tools)")
endif()
add_library(captionfx_dep_win32 INTERFACE)
target_link_libraries(captionfx_dep_win32 INTERFACE user32 gdi32 dwmapi)
add_library(captionfx_dep_wasapi INTERFACE)
target_link_libraries(captionfx_dep_wasapi INTERFACE ole32 uuid)
add_library(captionfx_dep_winrt INTERFACE)
target_link_libraries(captionfx_dep_winrt INTERFACE windowsapp)
# C++/WinRT's headers are large: object files need more sections.
target_compile_options(captionfx_dep_winrt INTERFACE /bigobj)
