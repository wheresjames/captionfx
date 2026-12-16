#pragma once

// Advanced editor for shader effects: highlighted GLSL, live recompile and
// preview, compile errors marked in the code, and generated option controls.

#include <captionfx/shader.hpp>

#include <QDialog>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTimer>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QLabel;
class QPushButton;
class QTextBrowser;

namespace captionfx {

class App;
class EffectOptionsPanel;

/// GLSL ES highlighting, aware of the Shadertoy and CaptionFX inputs.
class GlslHighlighter : public QSyntaxHighlighter {
 public:
  explicit GlslHighlighter(QTextDocument* doc, bool dark);

 protected:
  void highlightBlock(const QString& text) override;

 private:
  struct Rule {
    QRegularExpression pattern;
    QTextCharFormat format;
  };
  std::vector<Rule> rules_;
  QTextCharFormat comment_;
  QTextCharFormat directive_;
};

/// Plain-text code view with a line-number margin and compile-error markers.
class CodeView : public QPlainTextEdit {
  Q_OBJECT

 public:
  explicit CodeView(QWidget* parent = nullptr);
  /// Marks lines (1-based) with messages; an empty map clears the markers.
  void set_errors(std::map<int, QString> errors);

  int margin_width() const;
  void paint_margin(QPaintEvent* event);

 protected:
  void resizeEvent(QResizeEvent* event) override;
  bool event(QEvent* event) override;

 private:
  void update_margin_width();
  void update_margin(const QRect& rect, int dy);
  void refresh_selections();

  QWidget* margin_ = nullptr;
  std::map<int, QString> errors_;
};

/// Renders the editor's current shader with live audio over a mock title bar.
class EditorPreview : public QWidget {
  Q_OBJECT

 public:
  EditorPreview(App& app, QWidget* parent = nullptr);
  /// Compiles source; returns false with the log in error (the last good shader keeps running).
  bool compile(const std::string& source, std::string* error);
  void set_values(std::map<std::string, std::string> values) { values_ = std::move(values); }
  [[nodiscard]] bool available() const { return renderer_ != nullptr; }
  [[nodiscard]] const std::string& unavailable_reason() const { return unavailable_; }

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  App& app_;
  std::unique_ptr<ShaderRenderer> renderer_;
  std::string unavailable_;
  bool compiled_ = false;
  QTimer timer_;
  double time_ = 0.0;
  int frame_ = 0;
  float beat_ = 0.0f;
  std::uint64_t beats_seen_ = 0;
  std::map<std::string, std::string> values_;
  Surface surface_;
  std::vector<std::uint32_t> pixels_;
  AlphaMask title_mask_;
};

class ShaderEditor : public QDialog {
  Q_OBJECT

 public:
  /// Opens an effect by id, or a new one from the template when id is empty.
  ShaderEditor(App& app, const std::string& id, QWidget* parent = nullptr);

  /// The text differs from what was saved.
  [[nodiscard]] bool dirty() const;
  /// Asks what to do with unsaved changes (save, discard, cancel); false when cancelled.
  bool confirm_discard();
  /// Quitting with nobody to ask (--quit, SIGTERM): keeps unsaved changes as a draft, offered
  /// back the next time this effect is opened.
  void save_draft();

 signals:
  /// A file in the user's effects folder was written.
  void saved(const std::string& id);

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  void open_effect(const std::string& id);
  void new_effect();
  void recompile();
  bool save();
  bool save_as_copy();
  void revert();
  void use_effect();
  void update_title();
  /// Where this effect's draft goes: drafts/ beside the config file (not an effects folder).
  [[nodiscard]] std::filesystem::path draft_path() const;
  /// A draft left from last time: offered, then removed.
  void offer_draft();
  bool write_file(const std::filesystem::path& path);

  App& app_;
  CodeView* code_ = nullptr;
  GlslHighlighter* highlighter_ = nullptr;
  EditorPreview* preview_ = nullptr;
  EffectOptionsPanel* options_ = nullptr;
  QLabel* status_ = nullptr;
  QLabel* location_ = nullptr;
  QPushButton* save_ = nullptr;
  QTextBrowser* help_ = nullptr;
  QTimer compile_timer_;

  std::string id_;                 ///< Empty for a new, unsaved effect.
  std::filesystem::path path_;     ///< File the text came from (may be read-only).
  bool user_file_ = false;         ///< path_ is in the user's effects folder.
  std::string saved_text_;
  std::string title_;  ///< The saved effect's name (`@name`), for the window title.
  std::vector<ShaderParam> declared_;
  std::map<std::string, std::string> values_;
};

}  // namespace captionfx
