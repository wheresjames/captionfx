#include <captionfx/shader.hpp>

namespace captionfx {
std::unique_ptr<ShaderRenderer> make_shader_renderer(std::string* error) {
  if (error) *error = "this build has no shader support (CAPTIONFX_SHADERS=OFF)";
  return nullptr;
}
}  // namespace captionfx
