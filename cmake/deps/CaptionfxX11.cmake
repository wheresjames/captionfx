include_guard(GLOBAL)

# Xlib for the overlay window, Xext for the XShape input region (click-through).
find_package(X11 REQUIRED)
if(NOT X11_Xext_FOUND OR NOT X11_Xshape_INCLUDE_PATH)
  message(FATAL_ERROR "The X11 backend needs libXext with the XShape extension (libxext-dev)")
endif()
