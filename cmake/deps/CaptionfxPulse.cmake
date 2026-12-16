include_guard(GLOBAL)

# libpulse talks to PulseAudio directly or to PipeWire through pipewire-pulse.
find_package(PkgConfig REQUIRED)
pkg_check_modules(CAPTIONFX_PULSE REQUIRED IMPORTED_TARGET libpulse)
add_library(captionfx_dep_pulse INTERFACE)
target_link_libraries(captionfx_dep_pulse INTERFACE PkgConfig::CAPTIONFX_PULSE)
