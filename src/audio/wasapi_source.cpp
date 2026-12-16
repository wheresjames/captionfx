// Loopback capture through WASAPI: records what the default output device plays (or a
// named render device), and follows changes of the default device. The Windows counterpart
// of the PulseAudio monitor capture.

#include <captionfx/audio.hpp>

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ksmedia.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace captionfx {
namespace {

template <class T>
void release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

std::string narrow(const wchar_t* s) {
  if (!s || !*s) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(std::max(0, n - 1)), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
  return out;
}

// PKEY_Device_FriendlyName, here so no GUID library has to define it.
constexpr PROPERTYKEY kFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

std::string device_name(IMMDevice* device) {
  std::string name;
  IPropertyStore* props = nullptr;
  if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR) name = narrow(v.pwszVal);
    PropVariantClear(&v);
    props->Release();
  }
  return name;
}

std::wstring device_id(IMMDevice* device) {
  LPWSTR id = nullptr;
  std::wstring out;
  if (SUCCEEDED(device->GetId(&id)) && id) {
    out = id;
    CoTaskMemFree(id);
  }
  return out;
}

class WasapiSource final : public AudioSource {
 public:
  explicit WasapiSource(std::string device) : requested_(std::move(device)) {}
  ~WasapiSource() override { stop(); }

  bool start(Sink sink, std::string* /*error*/) override {
    stop();
    sink_ = std::move(sink);
    running_ = true;
    set_status("starting");
    thread_ = std::thread([this] { run(); });
    return true;
  }

  void stop() override {
    running_ = false;
    if (thread_.joinable()) thread_.join();
  }

  [[nodiscard]] std::string status() const override {
    std::lock_guard lock(mutex_);
    return status_;
  }

 private:
  void set_status(std::string s) {
    std::lock_guard lock(mutex_);
    status_ = std::move(s);
  }

  /// The capture thread: (re)opens the device, captures until it goes away or the default
  /// changes, then tries again.
  void run() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator)))) {
      set_status("unavailable: no audio device enumerator");
    } else {
      while (running_) {
        if (!capture(enumerator)) {
          // No device (or it failed): look again in a moment.
          for (int i = 0; i < 20 && running_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
      }
      enumerator->Release();
    }
    if (com) CoUninitialize();
  }

  IMMDevice* open_device(IMMDeviceEnumerator* enumerator) {
    IMMDevice* device = nullptr;
    if (!requested_.empty()) {
      // A named output device: its friendly name or its endpoint id.
      IMMDeviceCollection* all = nullptr;
      if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all))) {
        UINT n = 0;
        all->GetCount(&n);
        for (UINT i = 0; i < n && !device; ++i) {
          IMMDevice* d = nullptr;
          if (FAILED(all->Item(i, &d))) continue;
          if (device_name(d) == requested_ || narrow(device_id(d).c_str()) == requested_) device = d;
          else d->Release();
        }
        all->Release();
      }
      if (!device) set_status("unavailable: no output device '" + requested_ + "'");
      return device;
    }
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
      set_status("unavailable: no default output device");
      return nullptr;
    }
    return device;
  }

  /// Captures from one device until stopped, the device fails, or the default output
  /// changes (when following it). False when the device could not be opened or its format
  /// is not a supported one.
  bool capture(IMMDeviceEnumerator* enumerator) {
    IMMDevice* device = open_device(enumerator);
    if (!device) return false;
    const std::wstring id = device_id(device);
    const std::string name = device_name(device);
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    WAVEFORMATEX* format = nullptr;
    bool opened = false;
    do {
      if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))))
        break;
      if (FAILED(client->GetMixFormat(&format))) break;
      // Loopback of a render device: shared mode, the device's own mix format, 100 ms buffer.
      if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, format, nullptr)))
        break;
      if (FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture)))) break;
      if (FAILED(client->Start())) break;
      opened = true;
    } while (false);

    bool captured = false;
    if (opened) {
      const Format f = describe(format);
      if (!f.supported) {
        // Not a capture: run() waits before trying again rather than reopening at once.
        set_status("unavailable: unsupported mix format on " + name);
      } else {
        set_status("loopback of " + name + " (WASAPI, " + std::to_string(format->nSamplesPerSec) + " Hz)");
        const auto began = std::chrono::steady_clock::now();
        loop(client, capture, f, format->nSamplesPerSec, format->nChannels, id, enumerator);
        // A device failing right away (or stopped) counts as not captured: run() waits before
        // opening it again, rather than reopening it in a tight loop. A default-device change
        // after a while of capturing reopens at once.
        captured = running_ && std::chrono::steady_clock::now() - began >= std::chrono::seconds(1);
      }
      client->Stop();
    } else {
      set_status("unavailable: cannot open " + (name.empty() ? std::string("the output device") : name));
    }
    if (format) CoTaskMemFree(format);
    release(capture);
    release(client);
    device->Release();
    return captured;
  }

  struct Format {
    bool supported = false;
    bool is_float = false;
    int bits = 0;
  };

  static Format describe(const WAVEFORMATEX* wf) {
    Format f;
    WORD tag = wf->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
      const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
      if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) tag = WAVE_FORMAT_IEEE_FLOAT;
      else if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) tag = WAVE_FORMAT_PCM;
    }
    f.bits = wf->wBitsPerSample;
    f.is_float = tag == WAVE_FORMAT_IEEE_FLOAT && f.bits == 32;
    f.supported = f.is_float || (tag == WAVE_FORMAT_PCM && (f.bits == 16 || f.bits == 24 || f.bits == 32));
    return f;
  }

  void loop(IAudioClient* client, IAudioCaptureClient* capture, const Format& f, DWORD rate, WORD channels,
            const std::wstring& id, IMMDeviceEnumerator* enumerator) {
    (void)client;
    using clock = std::chrono::steady_clock;
    auto last_data = clock::now();
    auto next_default_check = clock::now() + std::chrono::seconds(2);
    std::vector<float> buffer;
    while (running_) {
      UINT32 packet = 0;
      if (FAILED(capture->GetNextPacketSize(&packet))) return;  // device gone: reopen
      bool got = false;
      while (packet > 0 && running_) {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) return;
        buffer.resize(static_cast<size_t>(frames) * channels);
        if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
          std::fill(buffer.begin(), buffer.end(), 0.0f);
        } else {
          convert(data, frames * channels, f, buffer.data());
        }
        capture->ReleaseBuffer(frames);
        if (sink_ && !buffer.empty()) sink_(buffer, channels, static_cast<int>(rate));
        got = true;
        if (FAILED(capture->GetNextPacketSize(&packet))) return;
      }
      const auto now = clock::now();
      if (got) {
        last_data = now;
      } else if (now - last_data > std::chrono::milliseconds(30)) {
        // Loopback delivers nothing while nothing plays: feed silence so the analyser
        // calms down as it does on a monitor source.
        // At most half a second of it: after a long stall (a suspend, a debugger) the
        // analyser only needs to settle, not gigabytes of zeros.
        const auto gap = std::min(0.5, std::chrono::duration<double>(now - last_data).count());
        const auto frames = static_cast<size_t>(gap * rate);
        buffer.assign(frames * channels, 0.0f);
        if (sink_ && !buffer.empty()) sink_(buffer, channels, static_cast<int>(rate));
        last_data = now;
      }
      if (requested_.empty() && now >= next_default_check) {
        // Following the default output: start over on the new one when it changes.
        next_default_check = now + std::chrono::seconds(2);
        IMMDevice* current = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &current))) {
          const bool changed = device_id(current) != id;
          current->Release();
          if (changed) return;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }

  static void convert(const BYTE* data, size_t samples, const Format& f, float* out) {
    if (f.is_float) {
      std::memcpy(out, data, samples * sizeof(float));
    } else if (f.bits == 16) {
      const auto* s = reinterpret_cast<const std::int16_t*>(data);
      for (size_t i = 0; i < samples; ++i) out[i] = static_cast<float>(s[i]) / 32768.0f;
    } else if (f.bits == 24) {
      for (size_t i = 0; i < samples; ++i) {
        const BYTE* p = data + i * 3;
        const std::int32_t v = static_cast<std::int32_t>((p[0] << 8) | (p[1] << 16) | (p[2] << 24)) >> 8;
        out[i] = static_cast<float>(v) / 8388608.0f;
      }
    } else {
      const auto* s = reinterpret_cast<const std::int32_t*>(data);
      for (size_t i = 0; i < samples; ++i) out[i] = static_cast<float>(s[i]) / 2147483648.0f;
    }
  }

  std::string requested_;
  Sink sink_;
  std::atomic<bool> running_{false};
  std::thread thread_;
  mutable std::mutex mutex_;
  std::string status_ = "stopped";
};

}  // namespace

std::unique_ptr<AudioSource> make_audio_source(const std::string& device) {
  return std::make_unique<WasapiSource>(device);
}

}  // namespace captionfx
