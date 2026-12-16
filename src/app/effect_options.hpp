#pragma once

// Controls generated from an effect's declared options (@param, @color, @toggle).

#include <captionfx/shader.hpp>

#include <QWidget>

#include <map>
#include <string>
#include <vector>

class QColor;
class QFormLayout;
class QLabel;
class QPushButton;

namespace captionfx {

/// Shows a colour on a push button: a framed swatch as its icon, so the button keeps the
/// platform's look (and greys out with it when disabled), unlike a stylesheet background.
void paint_swatch(QPushButton* button, const QColor& color);

class EffectOptionsPanel : public QWidget {
  Q_OBJECT

 public:
  explicit EffectOptionsPanel(QWidget* parent = nullptr);

  /// Rebuilds the controls; values holds overrides by option name (missing = default).
  void set_options(const std::vector<ShaderParam>& declared, const std::map<std::string, std::string>& values);
  /// Updates control values without rebuilding (same declarations).
  void set_values(const std::map<std::string, std::string>& values);
  [[nodiscard]] const std::vector<ShaderParam>& declared() const { return declared_; }

 signals:
  /// An option changed; value is in config format ("0.75", "#33e0a0", "1").
  void option_changed(const std::string& name, const std::string& value);

 private:
  void rebuild();

  std::vector<ShaderParam> declared_;
  std::vector<ShaderParam> current_;
  QFormLayout* form_ = nullptr;
  QLabel* empty_ = nullptr;
  bool updating_ = false;
  /// Counts rebuild()s: a modal dialog opened from a control checks it on return, since the
  /// controls (and the option at its index) may be gone by then.
  unsigned generation_ = 0;
};

}  // namespace captionfx
