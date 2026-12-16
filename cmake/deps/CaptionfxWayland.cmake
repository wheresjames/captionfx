include_guard(GLOBAL)

# KDE Plasma (Wayland) overlay: a wlr-layer-shell surface (libwayland-client) placed by a
# KWin script that reports the active window over D-Bus (sd-bus). Turned off, with a
# note, when a piece is missing: CaptionFX then runs through XWayland there.
enable_language(C)  # wayland-scanner generates C
find_package(PkgConfig REQUIRED)
pkg_check_modules(CAPTIONFX_WAYLAND IMPORTED_TARGET wayland-client)
pkg_check_modules(CAPTIONFX_KWIN_SDBUS IMPORTED_TARGET libsystemd)
pkg_get_variable(CAPTIONFX_WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(CAPTIONFX_WAYLAND_SCANNER wayland-scanner)

if(NOT CAPTIONFX_WAYLAND_FOUND OR NOT CAPTIONFX_KWIN_SDBUS_FOUND OR NOT CAPTIONFX_WAYLAND_PROTOCOLS_DIR
   OR NOT CAPTIONFX_WAYLAND_SCANNER)
  message(STATUS "KDE Plasma Wayland overlay disabled: needs wayland-client, wayland-protocols, "
                 "wayland-scanner and libsystemd (libwayland-dev wayland-protocols libsystemd-dev)")
  set(CAPTIONFX_BACKEND_KWIN OFF CACHE BOOL "KDE Plasma (Wayland) overlay through a KWin script and layer-shell" FORCE)
  return()
endif()

set(_captionfx_proto_out ${PROJECT_BINARY_DIR}/generated/wayland)
file(MAKE_DIRECTORY ${_captionfx_proto_out})
set(CAPTIONFX_WAYLAND_PROTOCOL_SOURCES)
foreach(_xml
    ${CAPTIONFX_WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml
    ${CAPTIONFX_WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml
    ${PROJECT_SOURCE_DIR}/src/overlay/protocols/wlr-layer-shell-unstable-v1.xml)
  get_filename_component(_name ${_xml} NAME_WE)
  add_custom_command(
    OUTPUT ${_captionfx_proto_out}/${_name}-client-protocol.h ${_captionfx_proto_out}/${_name}-protocol.c
    COMMAND ${CAPTIONFX_WAYLAND_SCANNER} client-header ${_xml} ${_captionfx_proto_out}/${_name}-client-protocol.h
    COMMAND ${CAPTIONFX_WAYLAND_SCANNER} private-code ${_xml} ${_captionfx_proto_out}/${_name}-protocol.c
    DEPENDS ${_xml}
    VERBATIM)
  list(APPEND CAPTIONFX_WAYLAND_PROTOCOL_SOURCES
    ${_captionfx_proto_out}/${_name}-client-protocol.h ${_captionfx_proto_out}/${_name}-protocol.c)
endforeach()
set(CAPTIONFX_WAYLAND_PROTOCOL_INCLUDE_DIR ${_captionfx_proto_out})

add_library(captionfx_dep_kwin INTERFACE)
target_link_libraries(captionfx_dep_kwin INTERFACE PkgConfig::CAPTIONFX_WAYLAND PkgConfig::CAPTIONFX_KWIN_SDBUS)
unset(_captionfx_proto_out)
unset(_xml)
unset(_name)
