#pragma once

/**
 * @file triple_buffer.hpp
 * @brief Wait-free single-producer / single-consumer latest-value exchange.
 */

#include <atomic>
#include <cstdint>

namespace captionfx {

template <typename T>
class TripleBuffer {
 public:
  /// Producer: publish a new value.
  void write(const T& value) {
    slots_[back_] = value;
    const std::uint8_t prev = state_.exchange(static_cast<std::uint8_t>(back_ | kDirty),
                                              std::memory_order_acq_rel);
    back_ = prev & kIndex;
  }

  /// Consumer: latest value (unchanged if nothing new was published).
  T read() {
    if (state_.load(std::memory_order_acquire) & kDirty) {
      const std::uint8_t prev = state_.exchange(front_, std::memory_order_acq_rel);
      front_ = prev & kIndex;
    }
    return slots_[front_];
  }

 private:
  static constexpr std::uint8_t kIndex = 0x3;
  static constexpr std::uint8_t kDirty = 0x4;

  T slots_[3]{};
  std::atomic<std::uint8_t> state_{1};  // middle slot index, dirty flag
  std::uint8_t back_ = 0;
  std::uint8_t front_ = 2;
};

}  // namespace captionfx
