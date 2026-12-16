include_guard(GLOBAL)

# Offscreen OpenGL ES 3 for shader effects. Optional: without it, shader
# settings fall back to the built-in effects.
#
# The system's EGL and GLESv2 (Mesa, vendor drivers) on Linux; ANGLE where there is no
# EGL (Windows: on Direct3D 11) or when CAPTIONFX_SHADERS_ANGLE asks for it, from vcpkg's
# angle port (unofficial-angle). The renderer is the same code either way.
if(CAPTIONFX_SHADERS_ANGLE)
  find_package(unofficial-angle CONFIG)
  if(NOT unofficial-angle_FOUND)
    message(WARNING "ANGLE not found (vcpkg port 'angle'; configure with vcpkg's toolchain file): "
                    "building without shader effects")
    set(CAPTIONFX_SHADERS OFF CACHE BOOL "GLSL shader effects through EGL and OpenGL ES 3" FORCE)
    return()
  endif()
  # The Khronos headers come with the port (egl-registry, opengl-registry), not with its targets.
  find_path(CAPTIONFX_EGL_INCLUDE_DIR EGL/egl.h REQUIRED)
  add_library(captionfx_dep_egl INTERFACE)
  target_link_libraries(captionfx_dep_egl INTERFACE unofficial::angle::libEGL unofficial::angle::libGLESv2)
  target_include_directories(captionfx_dep_egl INTERFACE ${CAPTIONFX_EGL_INCLUDE_DIR})
  # The renderer names ANGLE in its description (--status, the settings window).
  target_compile_definitions(captionfx_dep_egl INTERFACE CAPTIONFX_ANGLE=1)
  set(CAPTIONFX_ANGLE_TARGETS unofficial::angle::libEGL unofficial::angle::libGLESv2)
  return()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(CAPTIONFX_EGL IMPORTED_TARGET egl glesv2)
if(NOT CAPTIONFX_EGL_FOUND)
  message(WARNING "EGL/GLESv2 not found (libegl-dev, libgles-dev): building without shader effects")
  set(CAPTIONFX_SHADERS OFF CACHE BOOL "Shader effects (EGL + OpenGL ES 3)" FORCE)
else()
  add_library(captionfx_dep_egl INTERFACE)
  target_link_libraries(captionfx_dep_egl INTERFACE PkgConfig::CAPTIONFX_EGL)
endif()
