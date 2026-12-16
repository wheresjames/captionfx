#include "effect_options.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QFontMetrics>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QSlider>

#include <cmath>

namespace captionfx {
namespace {

constexpr int kSteps = 1000;

QColor qcolor(Rgb c) { return QColor::fromRgbF(c.r, c.g, c.b); }

QString format(float v, float min, float max) {
  const float span = max - min;
  const int decimals = span >= 20.0f ? 0 : span >= 2.0f ? 1 : 2;
  return QString::number(v, 'f', decimals);
}

}  // namespace

void paint_swatch(QPushButton* button, const QColor& color) {
  const QSize size(36, 14);
  const qreal dpr = button->devicePixelRatioF();
  QPixmap pixmap(size * dpr);
  pixmap.setDevicePixelRatio(dpr);
  pixmap.fill(Qt::transparent);
  QPainter p(&pixmap);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(QColor(0, 0, 0, 90), 1));
  p.setBrush(color);
  p.drawRoundedRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1), 3, 3);
  p.end();
  button->setIcon(QIcon(pixmap));
  button->setIconSize(size);
}

EffectOptionsPanel::EffectOptionsPanel(QWidget* parent) : QWidget(parent) {
  form_ = new QFormLayout(this);
  // Left-aligned with growing fields everywhere: macOS's defaults centre the form and keep
  // sliders at their (very short) natural width.
  form_->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
  form_->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setRowWrapPolicy(QFormLayout::DontWrapRows);
  form_->setHorizontalSpacing(12);
  form_->setVerticalSpacing(8);
  form_->setContentsMargins(0, 4, 16, 4);  // clear of the scroll bar
  empty_ = new QLabel(tr("This effect has no options."));
  empty_->setEnabled(false);
  form_->addRow(empty_);
}

void EffectOptionsPanel::set_options(const std::vector<ShaderParam>& declared,
                                     const std::map<std::string, std::string>& values) {
  declared_ = declared;
  current_ = declared;
  for (auto& p : current_)
    if (auto it = values.find(p.name); it != values.end()) p.set_value(it->second);
  rebuild();
}

void EffectOptionsPanel::set_values(const std::map<std::string, std::string>& values) {
  current_ = declared_;
  for (auto& p : current_)
    if (auto it = values.find(p.name); it != values.end()) p.set_value(it->second);
  rebuild();
}

void EffectOptionsPanel::rebuild() {
  updating_ = true;
  ++generation_;
  while (form_->rowCount() > 0) form_->removeRow(0);  // deletes the old widgets
  empty_ = nullptr;
  if (current_.empty()) {
    empty_ = new QLabel(tr("This effect has no options."));
    empty_->setEnabled(false);
    form_->addRow(empty_);
  }
  for (size_t i = 0; i < current_.size(); ++i) {
    const ShaderParam& p = current_[i];
    const QString label = QString::fromStdString(p.label) + QStringLiteral(":");
    switch (p.type) {
      case ShaderParamType::Float: {
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, kSteps);
        const float span = std::max(1e-6f, p.max - p.min);
        slider->setValue(static_cast<int>(std::lround((p.value - p.min) / span * kSteps)));
        auto* readout = new QLabel(format(p.value, p.min, p.max));
        readout->setMinimumWidth(QFontMetrics(readout->font()).horizontalAdvance(QStringLiteral("-00.00")));
        readout->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        slider->setMinimumWidth(140);
        layout->addWidget(slider, 1);
        layout->addWidget(readout);
        connect(slider, &QSlider::valueChanged, this, [this, i, readout](int v) {
          ShaderParam& q = current_[i];
          q.value = q.min + (q.max - q.min) * static_cast<float>(v) / kSteps;
          readout->setText(format(q.value, q.min, q.max));
          if (!updating_) emit option_changed(q.name, q.value_string());
        });
        form_->addRow(label, row);
        break;
      }
      case ShaderParamType::Color: {
        auto* button = new QPushButton;
        button->setAutoDefault(false);
        paint_swatch(button, qcolor(p.color));
        connect(button, &QPushButton::clicked, this, [this, i, button] {
          const unsigned generation = generation_;
          const QPointer<QPushButton> alive(button);
          const QColor c = QColorDialog::getColor(qcolor(current_[i].color), this,
                                                  QString::fromStdString(current_[i].label));
          // The dialog ran an event loop of its own: the panel may have been rebuilt meanwhile
          // (the effect file or the settings changed), deleting this button and moving the options.
          if (!c.isValid() || generation != generation_ || !alive || i >= current_.size()) return;
          ShaderParam& q = current_[i];
          q.color = {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())};
          paint_swatch(button, qcolor(q.color));
          emit option_changed(q.name, q.value_string());
        });
        auto* row = new QHBoxLayout;
        row->addWidget(button);
        row->addStretch();
        form_->addRow(label, row);
        break;
      }
      case ShaderParamType::Choice: {
        auto* combo = new QComboBox;
        for (const auto& c : p.choices) combo->addItem(QString::fromStdString(c));
        combo->setCurrentIndex(static_cast<int>(p.value));
        connect(combo, &QComboBox::currentIndexChanged, this, [this, i](int index) {
          ShaderParam& q = current_[i];
          q.value = static_cast<float>(index);
          if (!updating_) emit option_changed(q.name, q.value_string());
        });
        auto* row = new QHBoxLayout;
        row->addWidget(combo);
        row->addStretch();
        form_->addRow(label, row);
        break;
      }
      case ShaderParamType::Toggle: {
        auto* check = new QCheckBox(QString::fromStdString(p.label));
        check->setChecked(p.value > 0.5f);
        connect(check, &QCheckBox::toggled, this, [this, i](bool on) {
          ShaderParam& q = current_[i];
          q.value = on ? 1.0f : 0.0f;
          if (!updating_) emit option_changed(q.name, q.value_string());
        });
        form_->addRow(QString(), check);
        break;
      }
    }
  }
  updating_ = false;
}

}  // namespace captionfx
