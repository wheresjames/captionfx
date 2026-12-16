include_guard(GLOBAL)

# Qt is confined to the application frontend; libraries never link it.
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network)

# The desktop widget as a layer-shell surface (desktop_widget.cpp): optional, KDE's LayerShellQt
# for the surface and wayland-client to ask the compositor whether it offers layer-shell.
if(CAPTIONFX_WIDGET_LAYERSHELL AND NOT APPLE)
  find_package(LayerShellQt 6 CONFIG QUIET)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CAPTIONFX_WIDGET_WAYLAND IMPORTED_TARGET wayland-client)
  endif()
  if(NOT LayerShellQt_FOUND OR NOT CAPTIONFX_WIDGET_WAYLAND_FOUND)
    message(STATUS "Desktop widget without layer-shell: needs LayerShellQt 6 and wayland-client "
                   "(liblayershellqtinterface-dev libwayland-dev, or layer-shell-qt-devel wayland-devel); "
                   "on Wayland it is then placed by the compositor")
    set(CAPTIONFX_WIDGET_LAYERSHELL OFF CACHE BOOL "Desktop widget as a wlr-layer-shell surface (LayerShellQt 6)" FORCE)
  endif()
elseif(APPLE)
  set(CAPTIONFX_WIDGET_LAYERSHELL OFF CACHE BOOL "Desktop widget as a wlr-layer-shell surface (LayerShellQt 6)" FORCE)
endif()
