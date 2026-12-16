// System audio capture on macOS through a Core Audio process tap (macOS 14.2+): a private,
// unmuted, global stereo tap of everything the system plays, read through a private
// aggregate device made of just that tap. The macOS counterpart of the PulseAudio monitor
// and WASAPI loopback captures.
//
// The first start asks the user for "System Audio Recording" permission (the app's
// Info.plist carries NSAudioCaptureUsageDescription); until they allow it the tap delivers
// silence, which status() can't tell apart from quiet.

#include <captionfx/audio.hpp>

#import <CoreAudio/AudioHardware.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <atomic>
#include <span>
#include <mutex>
#include <string>
#include <vector>

namespace captionfx {
namespace {

std::string os_error(const char* what, OSStatus status) {
  return std::string(what) + " failed (OSStatus " + std::to_string(static_cast<int>(status)) + ")";
}

class TapSource final : public AudioSource {
 public:
  ~TapSource() override { stop(); }

  bool start(Sink sink, std::string* error) override {
    stop();
    sink_ = std::move(sink);
    if (@available(macOS 14.2, *)) {
      @autoreleasepool {
        // Everything the system plays, from every process (none excluded), left playing.
        CATapDescription* desc = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:@[]];
        desc.name = @"CaptionFX";
        desc.privateTap = YES;
        desc.muteBehavior = CATapUnmuted;
        OSStatus s = AudioHardwareCreateProcessTap(desc, &tap_);
        if (s != noErr || tap_ == kAudioObjectUnknown) return fail(error, os_error("creating the audio tap", s));
        NSString* tap_uid = desc.UUID.UUIDString;

        AudioStreamBasicDescription format{};
        UInt32 size = sizeof format;
        AudioObjectPropertyAddress addr{kAudioTapPropertyFormat, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
        s = AudioObjectGetPropertyData(tap_, &addr, 0, nullptr, &size, &format);
        if (s != noErr) return fail(error, os_error("reading the tap's format", s));
        channels_ = static_cast<int>(format.mChannelsPerFrame);
        rate_ = static_cast<int>(format.mSampleRate);
        interleaved_ = !(format.mFormatFlags & kAudioFormatFlagIsNonInterleaved);
        if (format.mFormatID != kAudioFormatLinearPCM || !(format.mFormatFlags & kAudioFormatFlagIsFloat) ||
            format.mBitsPerChannel != 32 || channels_ <= 0)
          return fail(error, "the tap's format isn't 32-bit float PCM");

        NSString* uid = [NSString stringWithFormat:@"captionfx-tap-%@", tap_uid];
        NSDictionary* aggregate = @{
          @kAudioAggregateDeviceNameKey : @"CaptionFX tap",
          @kAudioAggregateDeviceUIDKey : uid,
          @kAudioAggregateDeviceIsPrivateKey : @YES,
          @kAudioAggregateDeviceTapAutoStartKey : @YES,
          @kAudioAggregateDeviceTapListKey : @[ @{@kAudioSubTapUIDKey : tap_uid, @kAudioSubTapDriftCompensationKey : @YES} ],
        };
        s = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)aggregate, &device_);
        if (s != noErr || device_ == kAudioObjectUnknown)
          return fail(error, os_error("creating the tap's aggregate device", s));

        queue_ = dispatch_queue_create("captionfx.audio", DISPATCH_QUEUE_SERIAL);
        s = AudioDeviceCreateIOProcIDWithBlock(
            &proc_, device_, queue_,
            ^(const AudioTimeStamp*, const AudioBufferList* in, const AudioTimeStamp*, AudioBufferList*,
              const AudioTimeStamp*) {
              deliver(in);
            });
        if (s != noErr || !proc_) return fail(error, os_error("adding the capture callback", s));
        s = AudioDeviceStart(device_, proc_);
        if (s != noErr) return fail(error, os_error("starting capture", s));
      }
      running_ = true;
      return true;
    }
    return fail(error, "system audio capture needs macOS 14.2 or later");
  }

  void stop() override {
    if (device_ != kAudioObjectUnknown && proc_) {
      AudioDeviceStop(device_, proc_);
      AudioDeviceDestroyIOProcID(device_, proc_);
    }
    proc_ = nullptr;
    // A block already queued when the device stopped may still run: let the serial queue
    // finish it now, before the sink (or this object) goes away.
    if (queue_) dispatch_sync(queue_, ^{});
    queue_ = nil;
    if (device_ != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(device_);
    device_ = kAudioObjectUnknown;
    if (@available(macOS 14.2, *)) {
      if (tap_ != kAudioObjectUnknown) AudioHardwareDestroyProcessTap(tap_);
    }
    tap_ = kAudioObjectUnknown;
    running_ = false;
  }

  [[nodiscard]] std::string status() const override {
    if (!running_) return "stopped";
    return "system audio (Core Audio tap, " + std::to_string(channels_) + " ch, " + std::to_string(rate_) + " Hz)";
  }

 private:
  void deliver(const AudioBufferList* in) {
    if (!in || in->mNumberBuffers == 0 || !sink_) return;
    if (interleaved_ || in->mNumberBuffers == 1) {
      const AudioBuffer& b = in->mBuffers[0];
      const auto* data = static_cast<const float*>(b.mData);
      if (!data) return;
      const int ch = static_cast<int>(b.mNumberChannels ? b.mNumberChannels : 1);
      sink_(std::span<const float>(data, b.mDataByteSize / sizeof(float)), ch, rate_);
      return;
    }
    // One buffer per channel: interleave them.
    const UInt32 ch = in->mNumberBuffers;
    const size_t frames = in->mBuffers[0].mDataByteSize / sizeof(float);
    scratch_.resize(frames * ch);
    for (UInt32 c = 0; c < ch; ++c) {
      const auto* data = static_cast<const float*>(in->mBuffers[c].mData);
      const size_t n = std::min<size_t>(frames, in->mBuffers[c].mDataByteSize / sizeof(float));
      for (size_t i = 0; i < frames; ++i) scratch_[i * ch + c] = data && i < n ? data[i] : 0.0f;
    }
    sink_(scratch_, static_cast<int>(ch), rate_);
  }

  bool fail(std::string* error, const std::string& what) {
    stop();
    if (error) *error = what;
    return false;
  }

  Sink sink_;
  AudioObjectID tap_ = kAudioObjectUnknown;
  AudioObjectID device_ = kAudioObjectUnknown;
  AudioDeviceIOProcID proc_ = nullptr;
  dispatch_queue_t queue_ = nil;  ///< Where deliver() runs (ARC releases it).
  int channels_ = 2;
  int rate_ = 48000;
  bool interleaved_ = true;
  std::atomic<bool> running_{false};
  std::vector<float> scratch_;  ///< Only the capture queue uses it.
};

}  // namespace

std::unique_ptr<AudioSource> make_audio_source(const std::string& /*device*/) {
  return std::make_unique<TapSource>();
}

}  // namespace captionfx
