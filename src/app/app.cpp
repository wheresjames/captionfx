#include "app.hpp"

#include "autostart.hpp"
#include "desktop_widget.hpp"
#include "settings_dialog.hpp"
#ifdef __APPLE__
#include "widget_mac.hpp"
#endif
#include "tray_display.hpp"
#include "shader_editor.hpp"

#include <captionfx/protocol.hpp>
#include <captionfx/version.hpp>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QDesktopServices>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QLinearGradient>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QSocketNotifier>
#include <QSystemTrayIcon>
#include <QUrl>

#include <fstream>
#include <iostream>
#include <sstream>
#include <csignal>
#include <cstdio>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace captionfx {
namespace {

/// One instance per user and config file: the default config uses the plain name; other
/// configs (test setups, for one) get their own.
QString server_name(const std::filesystem::path& config) {
#ifdef _WIN32
  // A named pipe (\\.\pipe\captionfx-<user>), shared by the user's logon sessions, so
  // --status and --quit also reach an instance from an SSH session.
  const QString base = QStringLiteral("captionfx-%1").arg(qEnvironmentVariable("USERNAME").toLower());
#else
  const QString base = QStringLiteral("captionfx-%1").arg(getuid());
#endif
  std::error_code ec;
  const auto absolute = std::filesystem::absolute(config, ec);
  if (ec || absolute == std::filesystem::absolute(default_config_path(), ec)) return base;
  return base + QStringLiteral("-%1").arg(qHash(QString::fromStdString(absolute.string())), 0, 16);
}

Rgb to_rgb(const QColor& c) {
  return {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())};
}

std::string read_file(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

QIcon app_icon() {
  QIcon icon;
  for (int size : {16, 22, 24, 32, 48, 64, 128}) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal r = size * 0.18;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(24, 26, 38));
    p.drawRoundedRect(QRectF(0, 0, size, size), r, r);
    // Title-bar strip with spectrum bars.
    QLinearGradient g(0, 0, size, 0);
    g.setColorAt(0.0, QColor(255, 0, 200));
    g.setColorAt(0.5, QColor(0, 220, 255));
    g.setColorAt(1.0, QColor(120, 255, 0));
    p.setBrush(g);
    const qreal heights[] = {0.35, 0.6, 0.85, 0.5, 0.7, 0.4};
    const qreal slot = size * 0.8 / 6;
    for (int i = 0; i < 6; ++i) {
      const qreal h = size * 0.62 * heights[i];
      p.drawRect(QRectF(size * 0.1 + i * slot + slot * 0.12, size * 0.82 - h, slot * 0.76, h));
    }
    p.setBrush(QColor(255, 255, 255, 200));
    p.drawRect(QRectF(size * 0.1, size * 0.1, size * 0.8, std::max(1.0, size * 0.08)));
    icon.addPixmap(pm);
  }
  return icon;
}

App::App(std::filesystem::path config_path) : config_path_(std::move(config_path)) {
#ifdef __APPLE__
  mac::run_as_accessory();  // its menu bar item is the app: no Dock icon
#endif
  std::vector<std::string> warnings;
  if (!load_config(config_path_, config_, &warnings))
    std::cerr << "captionfx: cannot read " << config_path_ << ", using defaults\n";
  for (const auto& w : warnings) std::cerr << "captionfx: config: " << w << "\n";
  // The autostart file is the source of truth for "start at login".
  config_.start_at_login = autostart_enabled();
  last_saved_ = read_file(config_path_);

  save_timer_.setSingleShot(true);
  save_timer_.setInterval(400);
  connect(&save_timer_, &QTimer::timeout, this, &App::save_now);

  frame_timer_.setTimerType(Qt::PreciseTimer);
  connect(&frame_timer_, &QTimer::timeout, this, [this] { controller_.tick(); });
}

App::~App() {
  if (save_timer_.isActive()) save_now();
  if (widget_) controller_.remove_display(&widget_->display());
  if (tray_display_) controller_.remove_display(tray_display_.get());
}

namespace {

bool send_to_instance(const std::filesystem::path& config_path, const char* message) {
  QLocalSocket socket;
  socket.connectToServer(server_name(config_path));
  if (!socket.waitForConnected(300)) return false;
  socket.write(message);
  socket.waitForBytesWritten(300);
  return true;
}

#ifndef _WIN32
/// SIGTERM / SIGINT end the event loop normally (so pending settings are saved) via a
/// self-pipe: the handler only writes a byte, a socket notifier does the rest. (Windows
/// has no SIGTERM; `captionfx --quit` is the way to stop it there.)
int g_signal_pipe[2] = {-1, -1};
void on_quit_signal(int) {
  const char byte = 1;
  [[maybe_unused]] const auto n = ::write(g_signal_pipe[1], &byte, 1);
}
#endif

}  // namespace

bool App::signal_running_instance(const std::filesystem::path& config_path, const std::string& page) {
  return send_to_instance(config_path, ("show-settings " + page + "\n").c_str());
}

bool App::quit_running_instance(const std::filesystem::path& config_path, int timeout_ms) {
  if (!send_to_instance(config_path, "quit\n")) return false;
  // It closes its server as it exits (after saving): wait until nobody answers.
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < timeout_ms) {
    QThread::msleep(50);
    QLocalSocket probe;
    probe.connectToServer(server_name(config_path));
    if (!probe.waitForConnected(100)) return true;
    probe.disconnectFromServer();
  }
  return false;
}

bool App::query_running_instance(const std::filesystem::path& config_path, int timeout_ms, std::string* json) {
  QLocalSocket socket;
  socket.connectToServer(server_name(config_path));
  if (!socket.waitForConnected(std::min(timeout_ms, 1000))) return false;
  socket.write("status\n");
  socket.waitForBytesWritten(300);
  // The instance answers with one JSON object and closes the connection.
  QByteArray reply;
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < timeout_ms) {
    if (socket.bytesAvailable() > 0 || socket.waitForReadyRead(50)) reply += socket.readAll();
    if (socket.state() != QLocalSocket::ConnectedState) {
      reply += socket.readAll();
      break;
    }
  }
  if (reply.isEmpty()) return false;
  if (json) *json = reply.toStdString();
  return true;
}

std::string App::status_json() const {
  Status s = controller_.status();
  s.version = CAPTIONFX_VERSION_STRING;
  s.pid = static_cast<long>(QCoreApplication::applicationPid());
  std::error_code ec;
  const auto absolute = std::filesystem::absolute(config_path_, ec);
  s.config_path = (ec ? config_path_ : absolute).string();
  if (settings_ && settings_->isVisible()) settings_->describe(s.settings_window.emplace());
  return captionfx::status_json(s);
}

bool App::start(std::string* error) {
  controller_.set_accent(to_rgb(QApplication::palette().color(QPalette::Highlight)));
  // Without a title bar overlay for this desktop the widget and the tray still work.
  if (!controller_.start(config_, error, false)) return false;
  if (!controller_.has_overlay())
    std::cerr << "captionfx: no title bar effect here (" << controller_.stats().overlay_status
              << "); the desktop widget and the tray icon still work\n";

  // Backends with a connection to watch (X11, Wayland, D-Bus) hand out its descriptor; the
  // Win32 one has none: its window's messages arrive through Qt's own message loop.
  if (controller_.event_fd() >= 0) {
    x_notifier_ = new QSocketNotifier(controller_.event_fd(), QSocketNotifier::Read, this);
    connect(x_notifier_, &QSocketNotifier::activated, this, [this] {
      controller_.process_events();
      // The GNOME Shell extension's top-bar menu (GNOME has no tray).
      for (const std::string& command : controller_.take_commands()) {
        if (command == "toggle") {
          Config c = config_;
          c.enabled = !c.enabled;
          update_config(c);
        } else if (command == "settings") {
          show_settings();
        } else if (command == "quit") {  // the GNOME menu: someone to ask
          request_quit(true);
        } else if (command == "widget-off") {  // the shell-drawn widget's menu
          Config c = config_;
          c.widget.enabled = false;
          update_config(c);
        } else if (command.rfind("widget-placed ", 0) == 0) {  // dragged in the shell
          int x = 0, y = 0, w = 0, h = 0;
          if (widget_ && std::sscanf(command.c_str() + 14, "%d %d %d %d", &x, &y, &w, &h) == 4)
            widget_->placed_by_shell(QRect(x, y, w, h));
        }
      }
    });
  }
  restart_frame_timer();

#ifndef _WIN32
  if (g_signal_pipe[0] < 0 && ::pipe(g_signal_pipe) == 0) {
    auto* notifier = new QSocketNotifier(g_signal_pipe[0], QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, [this] {
      char byte = 0;
      [[maybe_unused]] const auto n = ::read(g_signal_pipe[0], &byte, 1);
      request_quit(false);  // SIGTERM / SIGINT: nobody to ask
    });
    struct sigaction sa {};
    sa.sa_handler = on_quit_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
  }
#endif

  QLocalServer::removeServer(server_name(config_path_));  // clear a stale socket from a crash
  server_ = new QLocalServer(this);
  server_->setSocketOptions(QLocalServer::UserAccessOption);
  server_->listen(server_name(config_path_));
  connect(server_, &QLocalServer::newConnection, this, [this] {
    while (QLocalSocket* s = server_->nextPendingConnection()) {
      // One command per line, named by its first word: "status", "quit" or
      // "show-settings [page]" (a page name never counts as a command). A line that has not
      // fully arrived waits for the rest.
      connect(s, &QLocalSocket::readyRead, this, [this, s] {
        bool handled = false;
        while (s->canReadLine()) {
          const auto c = parse_instance_command(s->readLine().toStdString());
          handled = true;
          if (!c) continue;
          if (c->name == "status") {
            s->write(QByteArray::fromStdString(status_json()));
            s->flush();
          } else if (c->name == "show-settings") {
            show_settings(QString::fromStdString(c->argument));
          } else if (c->name == "quit") {
            request_quit(false);  // captionfx --quit: nobody to ask, and it should be quick
          }
        }
        if (handled) s->disconnectFromServer();
      });
      connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
    }
  });

  watcher_ = new QFileSystemWatcher(this);
  watcher_->addPath(QString::fromStdString(config_path_.parent_path().string()));
  if (std::filesystem::exists(config_path_)) watcher_->addPath(QString::fromStdString(config_path_.string()));
  connect(watcher_, &QFileSystemWatcher::fileChanged, this, &App::reload_from_disk);
  connect(watcher_, &QFileSystemWatcher::directoryChanged, this, &App::reload_from_disk);

  build_tray();
  if (controller_.overlay_provides_menu()) {
    tray_->hide();  // the GNOME Shell extension's top-bar menu takes its place
  } else if (!QSystemTrayIcon::isSystemTrayAvailable()) {
    std::cerr << "captionfx: no system tray found; opening the settings window instead\n";
    show_settings();
  }
  start_displays();
  return true;
}

void App::start_displays() {
  tray_display_ = std::make_unique<TrayDisplay>(tray_, app_icon());
  controller_.add_display(tray_display_.get());
  widget_ = std::make_unique<DesktopWidget>(menu_.get());
  widget_->set_shell(controller_.overlay());  // GNOME: the shell draws it when it can
  widget_->on_placed = [this](const WidgetSettings& placed) {
    Config c = config_;
    c.widget = placed;
    c.widget.enabled = config_.widget.enabled;
    update_config(c);
  };
  controller_.add_display(&widget_->display());
  apply_displays();
}

void App::apply_displays() {
  if (widget_) {
    WidgetSettings w = config_.widget;
    w.enabled = config_.enabled && w.enabled;  // the master switch hides it outright
    widget_->apply(w);
  }
  if (tray_display_) {
    std::string unavailable;
    if (controller_.overlay_provides_menu()) unavailable = "no tray here: CaptionFX's menu is in GNOME's top bar";
    else if (!QSystemTrayIcon::isSystemTrayAvailable()) unavailable = "no system tray found";
    tray_display_->apply(config_.tray, config_.enabled, std::move(unavailable));
  }
}

void App::restart_frame_timer() {
  frame_timer_.start(std::max(1, 1000 / std::max(1, config_.fps)));
}

void App::update_config(const Config& requested) {
  Config config = requested;
  normalize_effect_ids(config.effect);  // e.g. "burst" has no Title Toy equivalent
  if (config == config_) return;
  if (config.start_at_login != config_.start_at_login) {
    std::string error;
    const std::string exe = QCoreApplication::applicationFilePath().toStdString();
    if (!set_autostart(config.start_at_login, exe, &error))
      std::cerr << "captionfx: autostart: " << error << "\n";
  }
  const bool fps_changed = config.fps != config_.fps;
  config_ = config;
  controller_.apply(config_);
  apply_displays();
  if (fps_changed) restart_frame_timer();
  sync_tray();
  save_timer_.start();
  emit config_changed();
}

void App::save_now() {
  save_timer_.stop();
  std::string error;
  last_saved_ = serialize_config(config_);
  if (!save_config(config_path_, config_, &error)) std::cerr << "captionfx: save failed: " << error << "\n";
  if (watcher_ && !watcher_->files().contains(QString::fromStdString(config_path_.string())))
    watcher_->addPath(QString::fromStdString(config_path_.string()));
}

void App::reload_from_disk() {
  const std::string text = read_file(config_path_);
  if (text.empty() || text == last_saved_) return;  // CaptionFX's own write, or a partial one
  last_saved_ = text;
  std::vector<std::string> warnings;
  Config c = parse_config(text, &warnings);
  for (const auto& w : warnings) std::cerr << "captionfx: config: " << w << "\n";
  c.start_at_login = config_.start_at_login;
  if (watcher_ && !watcher_->files().contains(QString::fromStdString(config_path_.string())))
    watcher_->addPath(QString::fromStdString(config_path_.string()));
  // Apply without scheduling a save of what was just read.
  const bool fps_changed = c.fps != config_.fps;
  config_ = c;
  controller_.apply(config_);
  apply_displays();
  if (fps_changed) restart_frame_timer();
  sync_tray();
  emit config_changed();
}

void App::build_tray() {
  menu_ = std::make_unique<QMenu>();
  enable_action_ = menu_->addAction(tr("&Enable CaptionFX"));
  enable_action_->setCheckable(true);
  connect(enable_action_, &QAction::toggled, this, [this](bool on) {
    Config c = config_;
    c.enabled = on;
    update_config(c);
  });
  widget_action_ = menu_->addAction(tr("Desktop &widget"));
  widget_action_->setCheckable(true);
  connect(widget_action_, &QAction::toggled, this, [this](bool on) {
    Config c = config_;
    c.widget.enabled = on;
    update_config(c);
  });
  menu_->addSeparator();

  // One Effect menu (rebuilt on open, so new effects appear); the Title Toy
  // originals bring their own Colors / Fade / Draw menus while selected.
  effect_menu_ = menu_->addMenu(tr("&Effect"));
  connect(effect_menu_, &QMenu::aboutToShow, this, &App::rebuild_effect_list);
  colors_menu_ = menu_->addMenu(tr("&Colors"));
  fade_menu_ = menu_->addMenu(tr("&Fade"));
  draw_menu_ = menu_->addMenu(tr("&Draw"));
  rebuild_effect_list();
  rebuild_effect_menus();

  title_action_ = menu_->addAction(tr("Show &title text"));
  title_action_->setCheckable(true);
  connect(title_action_, &QAction::toggled, this, [this](bool on) {
    Config c = config_;
    c.effect.show_title = on;
    update_config(c);
  });
  background_action_ = menu_->addAction(tr("Draw &background"));
  background_action_->setCheckable(true);
  connect(background_action_, &QAction::toggled, this, [this](bool on) {
    Config c = config_;
    c.effect.draw_background = on;
    update_config(c);
  });
  menu_->addSeparator();
  connect(menu_->addAction(tr("&Settings...")), &QAction::triggered, this, [this] { show_settings(); });
  connect(menu_->addAction(tr("&About CaptionFX")), &QAction::triggered, this, &App::show_about);
  menu_->addSeparator();
  connect(menu_->addAction(tr("E&xit")), &QAction::triggered, this, [this] { request_quit(true); });

  tray_ = new QSystemTrayIcon(app_icon(), this);
  tray_->setToolTip(QStringLiteral("CaptionFX"));
  tray_->setContextMenu(menu_.get());
  connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
    if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) show_settings();
  });
  sync_tray();
  tray_->show();
}

void App::rebuild_effect_list() {
  effect_menu_->clear();
  auto* group = new QActionGroup(effect_menu_);
  for (const auto& info : list_shader_infos()) {
    QAction* a = effect_menu_->addAction(QString::fromStdString(info.title));
    a->setCheckable(true);
    a->setData(QString::fromStdString(info.id));
    a->setChecked(!config_.effect.classic && info.id == config_.effect.shader);
    group->addAction(a);
  }
  effect_menu_->addSeparator();
  QAction* classic = effect_menu_->addAction(tr("Title Toy (2002) originals"));
  classic->setCheckable(true);
  classic->setData(QString());
  classic->setChecked(config_.effect.classic);
  group->addAction(classic);
  connect(group, &QActionGroup::triggered, this, [this](QAction* a) {
    Config c = config_;
    const std::string id = a->data().toString().toStdString();
    c.effect.classic = id.empty();
    if (!id.empty()) c.effect.shader = id;
    update_config(c);
  });
}

void App::rebuild_effect_menus() {
  const EffectCatalogs cat = catalogs_for(true);  // only the Title Toy originals use these
  auto fill = [this](QMenu* sub, std::span<const EffectInfo> catalog, std::string EffectSettings::*field) {
    sub->clear();
    auto* group = new QActionGroup(sub);
    for (const auto& info : catalog) {
      QAction* a = sub->addAction(QString::fromUtf8(info.name.data(), static_cast<int>(info.name.size())));
      a->setCheckable(true);
      a->setData(QString::fromUtf8(info.id.data(), static_cast<int>(info.id.size())));
      group->addAction(a);
    }
    connect(group, &QActionGroup::triggered, this, [this, field](QAction* a) {
      Config c = config_;
      c.effect.*field = a->data().toString().toStdString();
      update_config(c);
    });
    return group;
  };
  colors_group_ = fill(colors_menu_, cat.colors, &EffectSettings::colors);
  fade_group_ = fill(fade_menu_, cat.fade, &EffectSettings::fade);
  draw_group_ = fill(draw_menu_, cat.draw, &EffectSettings::draw);
}

void App::sync_tray() {
  if (!menu_) return;
  const QSignalBlocker b1(enable_action_), b2(title_action_), b3(background_action_), b4(widget_action_);
  enable_action_->setChecked(config_.enabled);
  widget_action_->setChecked(config_.widget.enabled);
  title_action_->setChecked(config_.effect.show_title);
  background_action_->setChecked(config_.effect.draw_background);
  for (QMenu* m : {colors_menu_, fade_menu_, draw_menu_}) m->menuAction()->setVisible(config_.effect.classic);
  rebuild_effect_list();
  auto check = [](QActionGroup* group, const std::string& id) {
    const QSignalBlocker block(group);
    for (QAction* a : group->actions()) a->setChecked(a->data().toString().toStdString() == id);
  };
  check(colors_group_, config_.effect.colors);
  check(fade_group_, config_.effect.fade);
  check(draw_group_, config_.effect.draw);
}

void App::show_settings(const QString& page) {
  if (page == QLatin1String("close")) {  // --settings=close: tests put it away again
    if (settings_) settings_->hide();
    return;
  }
  if (!settings_) settings_ = new SettingsDialog(*this);
  if (!page.isEmpty() && !settings_->show_page(page))
    std::cerr << "captionfx: no settings page " << page.toStdString() << "\n";
  settings_->show();
  settings_->raise();
  settings_->activateWindow();
}

bool App::widget_can_place() const { return !widget_ || widget_->can_place(); }

void App::request_quit(bool interactive) {
  // Open effect editors with unsaved changes: asked (and the quit cancelled if the user says
  // so), or with nobody to ask, kept as drafts the editor offers back next time.
  for (QWidget* w : QApplication::topLevelWidgets()) {
    auto* editor = qobject_cast<ShaderEditor*>(w);
    if (!editor || !editor->dirty()) continue;
    if (!interactive) {
      editor->save_draft();
      continue;
    }
    editor->show();
    editor->raise();
    editor->activateWindow();
    if (!editor->confirm_discard()) return;
  }
  QCoreApplication::quit();
}

void App::show_editor(const std::string& id) {
  auto* editor = new ShaderEditor(*this, id);
  editor->show();
}

void App::show_about() {
  QMessageBox box;
  box.setWindowTitle(tr("About CaptionFX"));
  box.setIconPixmap(app_icon().pixmap(64, 64));
  box.setText(QStringLiteral("<b>CaptionFX %1</b><br>%2<br><br>Programmer: %3<br>"
                             "<a href=\"%4\">%4</a><br><br>Successor to Title Toy (2002) and "
                             "CaptionFX 2.0 (2003).")
                  .arg(QStringLiteral(CAPTIONFX_VERSION_STRING), QStringLiteral(CAPTIONFX_PROJECT_DESCRIPTION),
                       QStringLiteral(CAPTIONFX_PROJECT_AUTHOR), QStringLiteral(CAPTIONFX_PROJECT_URL)));
  box.setTextFormat(Qt::RichText);
  box.exec();
}

}  // namespace captionfx
