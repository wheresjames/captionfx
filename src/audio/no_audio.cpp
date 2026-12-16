#include <captionfx/audio.hpp>

namespace captionfx {
std::unique_ptr<AudioSource> make_audio_source(const std::string&) { return nullptr; }
}  // namespace captionfx
