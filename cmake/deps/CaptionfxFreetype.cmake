include_guard(GLOBAL)

# Font discovery (Fontconfig), shaping (HarfBuzz), and rasterization (FreeType).
find_package(PkgConfig REQUIRED)
pkg_check_modules(CAPTIONFX_FONTS REQUIRED IMPORTED_TARGET freetype2 harfbuzz fontconfig)
add_library(captionfx_dep_fonts INTERFACE)
target_link_libraries(captionfx_dep_fonts INTERFACE PkgConfig::CAPTIONFX_FONTS)
