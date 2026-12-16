// captionfx: audio-reactive effects over the active window's title bar.

#include "headless.hpp"

#include <captionfx/config.hpp>
#include <captionfx/version.hpp>

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

#if CAPTIONFX_WITH_QT
#include "app.hpp"

#include <QApplication>
#include <QMessageBox>
#endif

namespace {

void usage() {
  std::cout << "Usage: captionfx [options]\n\n"
               "  --headless        Run without tray icon or settings window\n"
               "  --config PATH     Use PATH instead of " << captionfx::default_config_path().string() << "\n"
               "  --settings[=PAGE] Open the settings window on start (or in the running instance),\n"
               "                    on PAGE if given: effect, displays/widget, displays/tray, general...\n"
               "                    (close: close it)\n"
               "  --quit            Ask the running instance (same --config) to quit, and wait for it\n"
               "  --status          Print the running instance's state (same --config) as JSON\n"
               "  --edit-effect ID  Open the effect code editor (ID from the effect library, or 'new')\n"
               "  --version         Print the version\n"
               "  --help            Show this help\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  // A GUI program has no console of its own: print (--status, --version, messages) to the
  // console it was started from, unless its output already goes to a pipe or a file.
  if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN && AttachConsole(ATTACH_PARENT_PROCESS)) {
    [[maybe_unused]] FILE* out = std::freopen("CONOUT$", "w", stdout);
    [[maybe_unused]] FILE* err = std::freopen("CONOUT$", "w", stderr);
  }
#endif
  [[maybe_unused]] bool headless = false;  // only read with Qt: without it, headless is all there is
  bool settings = false;
  std::string settings_page;
  bool quit = false;
  bool status = false;
  std::string edit_effect;
  std::filesystem::path config_path = captionfx::default_config_path();
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--headless") headless = true;
    else if (arg == "--settings") settings = true;
    else if (arg.rfind("--settings=", 0) == 0) {
      settings = true;
      settings_page = arg.substr(11);
    }
    else if (arg == "--quit") quit = true;
    else if (arg == "--status") status = true;
    else if (arg == "--config" && i + 1 < argc) config_path = argv[++i];
    else if (arg == "--edit-effect" && i + 1 < argc) edit_effect = argv[++i];
    else if (arg == "--version") {
      std::cout << "captionfx " << CAPTIONFX_VERSION_STRING << "\n";
      return 0;
    } else if (arg == "--help" || arg == "-h") {
      usage();
      return 0;
    } else {
      std::cerr << "captionfx: unknown option " << arg << "\n";
      usage();
      return 2;
    }
  }

  if (status) {
#if CAPTIONFX_WITH_QT
    QCoreApplication core(argc, argv);
    std::string json;
    if (captionfx::App::query_running_instance(config_path, 2000, &json)) {
      std::cout << json;
      return 0;
    }
    std::cerr << "captionfx: no running instance answered (a --headless one has no status)\n";
    return 1;
#else
    std::cerr << "captionfx: built without Qt; --status needs the Qt build\n";
    return 1;
#endif
  }

  if (quit) {
#if CAPTIONFX_WITH_QT
    // No display needed for this (QCoreApplication), so it also works over SSH.
    QCoreApplication core(argc, argv);
    if (captionfx::App::quit_running_instance(config_path, 5000)) {
      std::cerr << "captionfx: the running instance quit\n";
      return 0;
    }
    std::cerr << "captionfx: no running instance answered (a --headless one stops on SIGTERM)\n";
    return 1;
#else
    std::cerr << "captionfx: built without Qt; stop a running instance with SIGTERM\n";
    return 1;
#endif
  }

#if CAPTIONFX_WITH_QT
  if (!headless) {
    QApplication qapp(argc, argv);
    QApplication::setApplicationName(QStringLiteral("captionfx"));
    QApplication::setApplicationDisplayName(QStringLiteral("CaptionFX"));
    QApplication::setApplicationVersion(QStringLiteral(CAPTIONFX_VERSION_STRING));
    QApplication::setDesktopFileName(QStringLiteral("captionfx"));
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setWindowIcon(captionfx::app_icon());

    if (captionfx::App::signal_running_instance(config_path, settings_page)) {
      std::cerr << "captionfx: already running; asked it to open the settings window\n";
      return 0;
    }
    captionfx::App app(config_path);
    std::string error;
    if (!app.start(&error)) {
      QMessageBox::critical(nullptr, QStringLiteral("CaptionFX"),
                            QStringLiteral("CaptionFX cannot run on this desktop:\n%1")
                                .arg(QString::fromStdString(error)));
      return 1;
    }
    if (settings) app.show_settings(QString::fromStdString(settings_page));
    if (!edit_effect.empty()) app.show_editor(edit_effect == "new" ? std::string() : edit_effect);
    return QApplication::exec();
  }
#else
  if (settings) std::cerr << "captionfx: built without Qt; --settings ignored\n";
#endif
  return captionfx::run_headless(config_path);
}
