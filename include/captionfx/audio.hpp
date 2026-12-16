#pragma once

/**
 * @file audio.hpp
 * @brief System-output (loopback) audio capture interface.
 */

#include <functional>
#include <memory>
#include <span>
#include <string>

namespace captionfx {

class AudioSource {
 public:
  /// Called on the capture thread with interleaved float samples.
  using Sink = std::function<void(std::span<const float> samples, int channels, int sample_rate)>;

  virtual ~AudioSource() = default;
  /// Starts asynchronous capture. Returns false (with error) if the backend is unusable.
  virtual bool start(Sink sink, std::string* error) = 0;
  virtual void stop() = 0;
  /// Human-readable state, e.g. the monitored device.
  [[nodiscard]] virtual std::string status() const = 0;
};

/**
 * Default capture backend. device names a source to record; empty follows the
 * monitor of the default output and re-targets when the default changes.
 * Returns null when no backend is compiled in.
 */
std::unique_ptr<AudioSource> make_audio_source(const std::string& device);

}  // namespace captionfx
