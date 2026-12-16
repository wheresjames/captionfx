#include <captionfx/text.hpp>

namespace captionfx {
std::unique_ptr<TextRenderer> make_text_renderer(std::string_view) { return nullptr; }
}  // namespace captionfx
