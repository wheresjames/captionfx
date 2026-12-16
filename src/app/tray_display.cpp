#include "tray_display.hpp"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QSystemTrayIcon>

#include <algorithm>

namespace captionfx {

TrayDisplay::TrayDisplay(QSystemTrayIcon* tray, QIcon idle_icon) : tray_(tray), idle_icon_(std::move(idle_icon)) {}

void TrayDisplay::apply(const TraySettings& settings, bool enabled, std::string unavailable) {
  settings_ = settings;
  enabled_ = enabled;
  unavailable_ = std::move(unavailable);
  if (!enabled_ && animated_) hide();
}

std::optional<DisplayRequest> TrayDisplay::request() {
  if (!enabled_ || !settings_.animate || !unavailable_.empty() || !tray_ || !tray_->isVisible()) return std::nullopt;
  // The panel's icon size when Qt knows it (XEmbed); StatusNotifierItem panels scale what
  // they get, so draw at a size that stays sharp on a 2x panel.
  const qreal dpr = qApp->primaryScreen() ? qApp->primaryScreen()->devicePixelRatio() : 1.0;
  const QRect g = tray_->geometry();
  size_ = g.isValid() && g.height() >= 16 ? static_cast<int>(std::max(g.width(), g.height()) * dpr) : 32;
  size_ = std::clamp(size_, 16, 64);
  DisplayRequest r;
  r.width = r.height = size_;
  r.scale = static_cast<float>(size_ / 22.0);  // effects size their details for a ~22 px bar
  r.song = false;  // too small for text: the song is in the tooltip
  return r;
}

void TrayDisplay::present(const Surface& frame, float opacity) {
  const int w = frame.width(), h = frame.height();
  pixels_.resize(static_cast<size_t>(w) * h);
  frame.to_argb32(pixels_, opacity);
  const QImage image(reinterpret_cast<const uchar*>(pixels_.data()), w, h, w * 4, QImage::Format_ARGB32_Premultiplied);
  QPixmap pm(w, h);
  pm.fill(Qt::transparent);
  {
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    const qreal r = w * 0.18;  // as the app icon
    shape.addRoundedRect(QRectF(0, 0, w, h), r, r);
    p.fillPath(shape, QColor(24, 26, 38));
    p.setClipPath(shape);
    p.drawImage(QPoint(0, 0), image);
  }
  tray_->setIcon(QIcon(pm));
  animated_ = true;
}

void TrayDisplay::hide() {
  if (tray_ && animated_) tray_->setIcon(idle_icon_);
  animated_ = false;
}

void TrayDisplay::describe(StatusDisplay& out) const {
  out.enabled = enabled_ && settings_.animate && unavailable_.empty();
  if (animated_) out.rect = {0, 0, size_, size_};
  out.reason = !unavailable_.empty() ? unavailable_ : !settings_.animate ? "switched off" : "";
}

}  // namespace captionfx
