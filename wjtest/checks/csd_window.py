"""A GTK 3 window with a header bar: a title bar the application draws itself, with no window
manager frame (C5). Its program name, so its application id (WM_CLASS, Wayland app id), is
CSD_APP.

    python3 csd_window.py "<title>" [text]
"""

import sys

CSD_APP = "tb-csd"


def main() -> None:
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import GLib
    GLib.set_prgname(CSD_APP)  # before Gtk: importing it initializes GTK, which reads the name
    from gi.repository import Gtk
    title = sys.argv[1]
    win = Gtk.Window()
    win.set_titlebar(Gtk.HeaderBar(title=title, subtitle="drawn by the app", show_close_button=True))
    win.set_default_size(640, 300)
    win.add(Gtk.Label(label=sys.argv[2] if len(sys.argv) > 2 else title))
    win.connect("destroy", Gtk.main_quit)
    win.show_all()
    Gtk.main()


if __name__ == "__main__":
    main()
