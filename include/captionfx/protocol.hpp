#pragma once

/**
 * @file protocol.hpp
 * @brief The text lines CaptionFX exchanges with other processes, parsed apart from the
 *        sockets they come over so they can be tested: its GNOME Shell extension's messages
 *        and the commands a second `captionfx` sends the running one.
 */

#include <captionfx/rect.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {

/// One message from the GNOME Shell extension (its protocol: the extension's header comment).
struct ShellMessage {
  enum class Kind {
    Report,      ///< The focused window: text, in window_report.hpp's format.
    Done,        ///< The title bar frame in slot has been taken.
    WidgetDone,  ///< The desktop widget's frame in slot has been taken.
    WidgetRect,  ///< Where the shell put the widget: rect (logical px).
    Caps,        ///< What the extension can do: text, words ("widget").
    Command,     ///< Chosen in the shell's menus or done there: text ("settings", "widget-placed 1 2 3 4").
  };
  Kind kind = Kind::Command;
  std::string text;
  int slot = -1;
  Rect rect;
};

/**
 * Splits what arrives from the extension into messages. Bytes may arrive in any pieces: a line
 * is used once its newline is there, and a report once its "end" is.
 */
class ShellMessages {
 public:
  /// Appends received bytes; returns the messages they complete (unknown lines are skipped).
  std::vector<ShellMessage> feed(std::string_view bytes);
  /// Forgets a partial line or report: the connection was lost (the next starts afresh).
  void reset();

 private:
  std::optional<ShellMessage> line(std::string_view text);

  std::string pending_;
  bool in_report_ = false;
  std::string report_;
};

/// True when caps (the words of a Caps message) include word.
bool has_cap(std::string_view caps, std::string_view word);

/// A command to the running instance: "status", "quit" or "show-settings [page]".
struct InstanceCommand {
  std::string name;      ///< Its first word.
  std::string argument;  ///< The rest, trimmed ("" when there is none).
};

/// One line of what a second `captionfx` sent; nullopt for a blank line. The name is only the
/// first word: a page name never counts as a command.
std::optional<InstanceCommand> parse_instance_command(std::string_view line);

}  // namespace captionfx
