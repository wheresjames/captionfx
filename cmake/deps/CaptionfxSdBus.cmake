include_guard(GLOBAL)

# sd-bus (libsystemd) is the session-bus client used for MPRIS.
find_package(PkgConfig REQUIRED)
pkg_check_modules(CAPTIONFX_SDBUS REQUIRED IMPORTED_TARGET libsystemd)
add_library(captionfx_dep_sdbus INTERFACE)
target_link_libraries(captionfx_dep_sdbus INTERFACE PkgConfig::CAPTIONFX_SDBUS)
