// Loopback capture through the PulseAudio protocol. Records the monitor of the
// default sink (or a named source) and follows default-sink changes. Works with
// PulseAudio and with PipeWire via pipewire-pulse.

#include <captionfx/audio.hpp>

#include <pulse/pulseaudio.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace captionfx {
namespace {

constexpr int kRate = 48000;
/// How long connecting and starting the capture may take before it is begun again: a request
/// pipewire-pulse can't serve yet (its session manager still setting up after a restart) is
/// held for 30 seconds before it fails.
constexpr int kStartSeconds = 5;

class PulseSource final : public AudioSource {
 public:
  explicit PulseSource(std::string device) : requested_(std::move(device)) {}
  ~PulseSource() override { stop(); }

  bool start(Sink sink, std::string* error) override {
    stop();
    sink_ = std::move(sink);
    loop_ = pa_threaded_mainloop_new();
    if (!loop_) return fail(error, "pa_threaded_mainloop_new failed");
    if (!connect_context(error)) return fail(error, error ? *error : std::string());
    if (pa_threaded_mainloop_start(loop_) < 0) return fail(error, "cannot start audio thread");
    return true;
  }

  void stop() override {
    if (loop_) pa_threaded_mainloop_stop(loop_);
    if (retry_) {
      pa_threaded_mainloop_get_api(loop_)->time_free(retry_);
      retry_ = nullptr;
    }
    disarm_start_timeout();
    drop_stream();
    drop_context();
    if (loop_) {
      pa_threaded_mainloop_free(loop_);
      loop_ = nullptr;
    }
  }

  [[nodiscard]] std::string status() const override {
    std::lock_guard lock(status_mutex_);
    return status_;
  }

 private:
  bool fail(std::string* error, const std::string& what) {
    if (error) *error = what;
    stop();
    return false;
  }

  void set_status(std::string s) {
    std::lock_guard lock(status_mutex_);
    status_ = std::move(s);
  }

  /// A new context, connecting. NOFAIL: a server that is not up yet (CaptionFX started at
  /// login before PipeWire) is waited for instead of failing.
  bool connect_context(std::string* error) {
    pa_proplist* props = pa_proplist_new();
    pa_proplist_sets(props, PA_PROP_APPLICATION_NAME, "CaptionFX");
    pa_proplist_sets(props, PA_PROP_APPLICATION_ID, "com.wheresjames.captionfx");
    pa_proplist_sets(props, PA_PROP_MEDIA_ROLE, "music");
    context_ = pa_context_new_with_proplist(pa_threaded_mainloop_get_api(loop_), "CaptionFX", props);
    pa_proplist_free(props);
    if (!context_) {
      if (error) *error = "pa_context_new failed";
      return false;
    }
    pa_context_set_state_callback(context_, &PulseSource::on_context_state, this);
    pa_context_set_subscribe_callback(context_, &PulseSource::on_subscribe, this);
    if (pa_context_connect(context_, nullptr, PA_CONTEXT_NOFAIL, nullptr) < 0) {
      if (error) *error = std::string("cannot connect to audio server: ") + pa_strerror(pa_context_errno(context_));
      return false;
    }
    set_status("connecting");
    arm_start_timeout();
    return true;
  }

  /// Until the capture starts (kStartSeconds); on the PulseAudio thread, or before it runs.
  void arm_start_timeout() {
    disarm_start_timeout();
    timeval when{};
    pa_gettimeofday(&when);
    pa_timeval_add(&when, kStartSeconds * PA_USEC_PER_SEC);
    start_timeout_ = pa_threaded_mainloop_get_api(loop_)->time_new(pa_threaded_mainloop_get_api(loop_), &when,
                                                                    &PulseSource::on_start_timeout, this);
  }

  void disarm_start_timeout() {
    if (!start_timeout_) return;
    pa_threaded_mainloop_get_api(loop_)->time_free(start_timeout_);
    start_timeout_ = nullptr;
  }

  /// Connecting or starting the capture got no answer in time: begun again on a new connection.
  static void on_start_timeout(pa_mainloop_api* api, pa_time_event* event, const timeval*, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    api->time_free(event);
    self->start_timeout_ = nullptr;
    self->set_status(self->status() + ": no answer (retrying)");
    self->schedule_retry(true);
  }

  /// Releases the stream without its callbacks firing (disconnecting reports a state change).
  void drop_stream() {
    if (!stream_) return;
    pa_stream_set_state_callback(stream_, nullptr, nullptr);
    pa_stream_set_read_callback(stream_, nullptr, nullptr);
    pa_stream_disconnect(stream_);
    pa_stream_unref(stream_);
    stream_ = nullptr;
    current_.clear();
  }

  void drop_context() {
    if (!context_) return;
    pa_context_set_state_callback(context_, nullptr, nullptr);
    pa_context_set_subscribe_callback(context_, nullptr, nullptr);
    pa_context_disconnect(context_);
    pa_context_unref(context_);
    context_ = nullptr;
  }

  /// Tries again in two seconds: a new connection (the server went away or restarted) or
  /// a new stream (the source failed or disappeared). On the PulseAudio thread.
  void schedule_retry(bool reconnect) {
    reconnect_ = reconnect_ || reconnect;
    if (retry_) return;
    timeval when{};
    pa_gettimeofday(&when);
    pa_timeval_add(&when, 2 * PA_USEC_PER_SEC);
    retry_ = pa_threaded_mainloop_get_api(loop_)->time_new(pa_threaded_mainloop_get_api(loop_), &when,
                                                            &PulseSource::on_retry, this);
  }

  static void on_retry(pa_mainloop_api* api, pa_time_event* event, const timeval*, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    api->time_free(event);
    self->retry_ = nullptr;
    self->drop_stream();
    if (self->reconnect_) {
      self->reconnect_ = false;
      self->drop_context();
      std::string error;
      if (!self->connect_context(&error)) {
        self->drop_context();
        self->set_status(error);
        self->schedule_retry(true);
      }
    } else if (self->context_ && pa_context_get_state(self->context_) == PA_CONTEXT_READY) {
      self->retarget();
    }
  }

  // ---- callbacks (run on the PulseAudio thread) ----

  static void on_context_state(pa_context* c, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    switch (pa_context_get_state(c)) {
      case PA_CONTEXT_READY:
        self->set_status("connected, asking for the default output");
        pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SERVER, nullptr, nullptr);
        self->retarget();
        break;
      case PA_CONTEXT_FAILED:
      case PA_CONTEXT_TERMINATED:
        self->set_status(std::string("audio server disconnected: ") + pa_strerror(pa_context_errno(c)) +
                         " (reconnecting)");
        self->schedule_retry(true);
        break;
      default: break;
    }
  }

  static void on_subscribe(pa_context*, pa_subscription_event_type_t type, uint32_t, void* self_ptr) {
    if ((type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_SERVER)
      static_cast<PulseSource*>(self_ptr)->retarget();  // default sink may have changed
  }

  void retarget() {
    if (!requested_.empty()) return connect_stream(requested_);
    pa_operation* op = pa_context_get_server_info(context_, &PulseSource::on_server_info, this);
    if (op) pa_operation_unref(op);
  }

  static void on_server_info(pa_context*, const pa_server_info* info, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    if (!info) return;
    // No output yet: pipewire-pulse names none ("@DEFAULT_SINK@") until its session manager
    // has set one up, as after a restart. Asked again shortly.
    const std::string sink = info->default_sink_name ? info->default_sink_name : "";
    if (sink.empty() || sink.front() == '@') {
      if (self->stream_) return;  // keeps what it records until that goes away (its own retry)
      self->set_status("waiting for an output device");
      self->schedule_retry(false);
      return;
    }
    self->connect_stream(sink + ".monitor");
  }

  void connect_stream(const std::string& source) {
    if (stream_ && source == current_) return;
    drop_stream();
    current_ = source;
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, kRate, 2};
    stream_ = pa_stream_new(context_, "CaptionFX visualizer", &spec, nullptr);
    if (!stream_) return set_status("cannot create capture stream");
    pa_stream_set_read_callback(stream_, &PulseSource::on_read, this);
    pa_stream_set_state_callback(stream_, &PulseSource::on_stream_state, this);
    // ~10 ms fragments keep latency low without waking up too often.
    const auto frame_bytes = static_cast<uint32_t>(pa_frame_size(&spec));
    pa_buffer_attr attr{};
    attr.maxlength = static_cast<uint32_t>(-1);
    attr.fragsize = frame_bytes * (kRate / 100);
    const auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_ADJUST_LATENCY | PA_STREAM_DONT_MOVE);
    if (pa_stream_connect_record(stream_, source.c_str(), &attr, flags) < 0)
      return set_status("cannot record from " + source);
    set_status("starting capture of " + source);
    arm_start_timeout();
  }

  static void on_stream_state(pa_stream* s, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    switch (pa_stream_get_state(s)) {
      case PA_STREAM_READY:
        self->disarm_start_timeout();
        self->set_status("capturing " + self->current_);
        break;
      case PA_STREAM_FAILED:
        self->set_status("capture failed for " + self->current_ + " (retrying)");
        self->schedule_retry(false);
        break;
      default: break;
    }
  }

  static void on_read(pa_stream* s, size_t, void* self_ptr) {
    auto* self = static_cast<PulseSource*>(self_ptr);
    const void* data = nullptr;
    size_t bytes = 0;
    while (pa_stream_readable_size(s) > 0) {
      if (pa_stream_peek(s, &data, &bytes) < 0) return;
      if (bytes == 0) return;
      if (data && self->sink_) {
        const auto* in = static_cast<const float*>(data);
        self->sink_(std::span<const float>(in, bytes / sizeof(float)), 2, kRate);
      }
      pa_stream_drop(s);
    }
  }

  std::string requested_;
  std::string current_;
  Sink sink_;
  pa_threaded_mainloop* loop_ = nullptr;
  pa_context* context_ = nullptr;
  pa_stream* stream_ = nullptr;
  pa_time_event* retry_ = nullptr;  ///< Pending schedule_retry().
  pa_time_event* start_timeout_ = nullptr;  ///< Until the capture starts (kStartSeconds).
  bool reconnect_ = false;          ///< The retry makes a new connection, not just a stream.
  mutable std::mutex status_mutex_;
  std::string status_ = "stopped";
};

}  // namespace

std::unique_ptr<AudioSource> make_audio_source(const std::string& device) {
  return std::make_unique<PulseSource>(device);
}

}  // namespace captionfx
