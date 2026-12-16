#include <captionfx/protocol.hpp>

#include <cstdio>
#include <cstdlib>

namespace captionfx {
namespace {

std::string_view trim(std::string_view s) {
  auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!s.empty() && space(s.front())) s.remove_prefix(1);
  while (!s.empty() && space(s.back())) s.remove_suffix(1);
  return s;
}

/// The slot number after a prefix, or -1 when it is not a number.
int slot_of(std::string_view rest) {
  const std::string text(trim(rest));
  if (text.empty()) return -1;
  char* end = nullptr;
  const long v = std::strtol(text.c_str(), &end, 10);
  return *end || v < 0 || v > 1000 ? -1 : static_cast<int>(v);
}

}  // namespace

std::vector<ShellMessage> ShellMessages::feed(std::string_view bytes) {
  pending_.append(bytes);
  std::vector<ShellMessage> out;
  size_t start = 0;
  for (size_t nl; (nl = pending_.find('\n', start)) != std::string::npos; start = nl + 1)
    if (auto m = line(std::string_view(pending_).substr(start, nl - start))) out.push_back(std::move(*m));
  pending_.erase(0, start);
  return out;
}

void ShellMessages::reset() {
  pending_.clear();
  in_report_ = false;
  report_.clear();
}

std::optional<ShellMessage> ShellMessages::line(std::string_view text) {
  if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
  if (in_report_) {
    if (text != "end") {
      report_.append(text);
      report_ += '\n';
      return std::nullopt;
    }
    in_report_ = false;
    ShellMessage m;
    m.kind = ShellMessage::Kind::Report;
    m.text = std::move(report_);
    report_.clear();
    return m;
  }
  if (text == "report") {
    in_report_ = true;
    report_.clear();
    return std::nullopt;
  }
  auto after = [&](std::string_view prefix) -> std::optional<std::string_view> {
    if (text.substr(0, prefix.size()) != prefix) return std::nullopt;
    return text.substr(prefix.size());
  };
  ShellMessage m;
  if (auto rest = after("done ")) {
    m.kind = ShellMessage::Kind::Done;
    m.slot = slot_of(*rest);
    if (m.slot < 0) return std::nullopt;
  } else if (auto rest = after("widget-done ")) {
    m.kind = ShellMessage::Kind::WidgetDone;
    m.slot = slot_of(*rest);
    if (m.slot < 0) return std::nullopt;
  } else if (auto rest = after("widget-rect ")) {
    m.kind = ShellMessage::Kind::WidgetRect;
    const std::string numbers(*rest);
    char tail = 0;
    if (std::sscanf(numbers.c_str(), "%d %d %d %d %c", &m.rect.x, &m.rect.y, &m.rect.w, &m.rect.h, &tail) != 4)
      return std::nullopt;
  } else if (auto rest = after("caps")) {
    if (!rest->empty() && rest->front() != ' ') return std::nullopt;  // "capsule"
    m.kind = ShellMessage::Kind::Caps;
    m.text = std::string(trim(*rest));
  } else if (auto rest = after("command ")) {
    m.kind = ShellMessage::Kind::Command;
    m.text = std::string(trim(*rest));
    if (m.text.empty()) return std::nullopt;
  } else {
    return std::nullopt;
  }
  return m;
}

bool has_cap(std::string_view caps, std::string_view word) {
  while (!caps.empty()) {
    const size_t space = caps.find(' ');
    if (caps.substr(0, space) == word) return true;
    if (space == std::string_view::npos) break;
    caps.remove_prefix(space + 1);
  }
  return false;
}

std::optional<InstanceCommand> parse_instance_command(std::string_view line) {
  line = trim(line);
  if (line.empty()) return std::nullopt;
  const size_t space = line.find(' ');
  InstanceCommand c;
  c.name = std::string(line.substr(0, space));
  if (space != std::string_view::npos) c.argument = std::string(trim(line.substr(space + 1)));
  return c;
}

}  // namespace captionfx
