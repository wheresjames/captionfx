// CaptionFX for GNOME Shell (Wayland).
//
// On Wayland, apps cannot see other windows or draw over them, so this extension does
// that part for CaptionFX:
//   - it reports the focused window (geometry, title, app, state) to CaptionFX;
//   - it shows CaptionFX's frames in a non-reactive actor stacked right above that window,
//     moved by the shell itself whenever the window moves (no lag behind the window);
//   - it gives CaptionFX a menu in the top bar, since GNOME has no tray of its own;
//   - it draws CaptionFX's desktop widget, so the widget is no window (a new window may take
//     keyboard focus from the one being decorated, and windows can't place themselves).
//
// CaptionFX connects to $XDG_RUNTIME_DIR/captionfx-shell.sock. Its first three messages
// pass one shared-memory file per frame slot (frames are written there and mapped here,
// so pixels never pass through JavaScript); then both sides exchange text lines:
//
//   CaptionFX -> shell                         shell -> CaptionFX
//   hello <version>                            report / <key>\t<value>... / end
//   frame <slot> <w> <h> <stride> <window-id>  done <slot>
//         <dx> <dy> <lw> <lh>                  command toggle|settings|quit
//   hide                                       caps widget
//   enabled 0|1                                widget-done <slot>
//   widget <slot> <w> <h> <stride> <x> <y>     widget-rect <x> <y> <w> <h>
//          <lw> <lh> <dock> <reserve> <ontop>  command widget-placed <x> <y> <w> <h>
//          <clickthrough> <hidefullscreen>     command widget-off
//   widget-hide
//
// <dx> <dy> place the strip relative to the window's frame, <lw> <lh> its logical size.
// "caps" answers hello with what this extension can do: an app that sees no "widget" there
// (an older extension, still loaded until the next login) shows the widget itself. The
// widget's pixels are in the same slot files, at WIDGET_OFFSET; <x> <y> <lw> <lh> are
// logical stage coordinates (docked: its size and monitor), <dock> none|top|bottom.
// The report has the format of include/captionfx/window_report.hpp.

import Clutter from 'gi://Clutter';
import Cogl from 'gi://Cogl';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Meta from 'gi://Meta';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import {PACKAGE_VERSION} from 'resource:///org/gnome/shell/misc/config.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PanelMenu from 'resource:///org/gnome/shell/ui/panelMenu.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';

const SOCKET_NAME = 'captionfx-shell.sock';
// GLib.unix_fd_add_full moved to GLibUnix (GLib 2.80): that where it exists, so newer GJS doesn't
// warn (and won't break when the old name goes), the old name before. A dynamic import, since a
// static one of a missing module would keep the extension from loading on older GNOME.
let fdAddFull = (...args) => GLib.unix_fd_add_full(...args);
import('gi://GLibUnix').then(m => {
    if (m.default?.fd_add_full)
        fdAddFull = (...args) => m.default.fd_add_full(...args);
}).catch(() => {});

const SLOT_COUNT = 3;
const WIDGET_OFFSET = 8192 * 256 * 4;  // after the title bar's frame in each slot file
const WIDGET_GRIP = 8;                 // px at its right and bottom edges that resize it

function esc(s) {
    return String(s ?? '').replace(/\\/g, '\\\\').replace(/\n/g, '\\n').replace(/\t/g, '\\t');
}

function rect(r) {
    return r ? `${r.x},${r.y},${r.width},${r.height}` : '0,0,0,0';
}

/** Uploads premultiplied BGRA pixels into an St.ImageContent (the upload copies them). */
function setBytes(content, data, w, h, stride) {
    // Mutter 47+ takes the Cogl context first.
    if (content.set_bytes.length >= 6) {
        const ctx = global.stage.context.get_backend().get_cogl_context();
        content.set_bytes(ctx, data, Cogl.PixelFormat.BGRA_8888_PRE, w, h, stride);
    } else {
        content.set_bytes(data, Cogl.PixelFormat.BGRA_8888_PRE, w, h, stride);
    }
}

/**
 * CaptionFX's desktop widget, drawn here: floating where it was put (dragged here, saved by
 * the app), or docked across the top or bottom of a monitor (below the top bar), its strip
 * reserved through the shell's struts when asked. Above the windows as chrome, or just above
 * the desktop background.
 *
 * Two actors: the outer one is placed, takes the pointer and is the layout manager's to hide
 * (over fullscreen windows); the inner one shows the frames and is hidden when the app says
 * so. A strut counts only where it touches the monitor's edge, and the top bar keeps the
 * widget from that edge: a separate invisible actor reaching from the edge reserves the strip.
 */
class ShellWidget {
    constructor(client) {
        this._client = client;
        this._actor = new St.Widget({reactive: false});
        this._view = new Clutter.Actor({visible: false});
        this._content = St.ImageContent.new_with_preferred_size(1, 1);
        this._view.set_content(this._content);
        this._view.set_content_gravity(Clutter.ContentGravity.RESIZE_FILL);
        this._view.add_constraint(new Clutter.BindConstraint({source: this._actor, coordinate: Clutter.BindCoordinate.SIZE}));
        this._actor.add_child(this._view);
        this._strut = new St.Widget({reactive: false, opacity: 0});
        this._strutTracked = false;
        this._place = null;      // as the app last asked
        this._layer = null;      // how it is attached (see _attach)
        this._drag = null;
        this._sentRect = '';
        this._actor.connect('motion-event', (_a, event) => this._motion(event));
        this._actor.connect('button-release-event', (_a, event) => this._release(event));
        this._signals = [
            // Presses are taken on the stage, where the pointer is: Clutter hands a press to the
            // actor it last saw under the pointer, which is not the widget when the pointer got
            // there without moving over it first (a jump, a touch, a tablet).
            [global.stage, global.stage.connect('captured-event', (_s, e) => this._stagePress(e))],
            [Main.layoutManager, Main.layoutManager.connect('monitors-changed', () => this._layout())],
            [global.display, global.display.connect('workareas-changed', () => this._layout())],
        ];
    }

    show(data, w, h, stride, place) {
        setBytes(this._content, data, w, h, stride);
        const changed = JSON.stringify(place) !== JSON.stringify(this._place);
        this._place = place;
        this._attach();
        this._actor.reactive = !place.clickThrough;
        if (changed && !this._drag)
            this._layout();
        this._view.show();  // the outer actor's visibility is the layout manager's (fullscreen)
    }

    hide() {
        this._view.hide();
        this._actor.reactive = false;
        this._menu?.close();
    }

    destroy() {
        this._endDrag();
        for (const [obj, id] of this._signals)
            obj.disconnect(id);
        this._signals = [];
        this._menu?.destroy();
        this._menu = null;
        this._detach();
        this._actor.destroy();
        this._strut.destroy();
    }

    /** Chrome above the windows (docked or "always on top"), else just above the desktop. */
    _attach() {
        const p = this._place;
        const docked = p.dock !== 'none';
        const layer = `${docked || p.onTop}|${docked && p.reserve}|${p.hideFullscreen}`;
        if (layer === this._layer)
            return;
        this._detach();
        this._layer = layer;
        const background = Main.layoutManager._backgroundGroup;
        if (!docked && !p.onTop && background?.get_parent() === global.window_group) {
            global.window_group.add_child(this._actor);
            global.window_group.set_child_above_sibling(this._actor, background);
            this._chrome = false;
        } else {
            Main.layoutManager.addChrome(this._actor, {trackFullscreen: p.hideFullscreen});
            this._chrome = true;
        }
        if (docked && p.reserve) {
            Main.layoutManager.addChrome(this._strut, {affectsStruts: true, affectsInputRegion: false,
                trackFullscreen: p.hideFullscreen});
            this._strutTracked = true;
        }
    }

    _detach() {
        if (this._strutTracked)
            Main.layoutManager.removeChrome(this._strut);
        this._strutTracked = false;
        if (this._chrome)
            Main.layoutManager.removeChrome(this._actor);
        else
            this._actor.get_parent()?.remove_child(this._actor);
        this._chrome = false;
        this._layer = null;
    }

    /** The monitor containing the middle of the app's rect (or the primary one). */
    _monitor() {
        const p = this._place;
        const cx = p.x + p.w / 2, cy = p.y + p.h / 2;
        const monitors = Main.layoutManager.monitors;
        return monitors.find(m => cx >= m.x && cx < m.x + m.width && cy >= m.y && cy < m.y + m.height) ??
            Main.layoutManager.primaryMonitor ?? monitors[0];
    }

    _layout() {
        const p = this._place;
        if (!p)
            return;
        let {x, y, w, h} = p;
        if (p.dock !== 'none') {
            // Across the monitor, clear of the top bar. Not the work area: with its strut
            // reserved that already leaves the widget's own strip out.
            const m = this._monitor();
            if (!m)
                return;
            const panel = Main.layoutManager.panelBox;
            const top = m.index === Main.layoutManager.primaryIndex && panel?.visible ? panel.height : 0;
            x = m.x;
            w = m.width;
            y = p.dock === 'top' ? m.y + top : m.y + m.height - h;
            // The strut: from the monitor's edge to the widget's far side (over the top bar,
            // which reserves its own part anyway).
            const sy = p.dock === 'top' ? m.y : y;
            this._strut.set_position(m.x, sy);
            this._strut.set_size(m.width, Math.round(p.dock === 'top' ? top + h : h));
        }
        this._actor.set_position(Math.round(x), Math.round(y));
        this._actor.set_size(Math.round(w), Math.round(h));
        this._report();
    }

    _report() {
        const [x, y] = this._actor.get_position();
        const [w, h] = this._actor.get_size();
        const rect = `${Math.round(x)} ${Math.round(y)} ${Math.round(w)} ${Math.round(h)}`;
        if (rect === this._sentRect)
            return;
        this._sentRect = rect;
        this._client.send(`widget-rect ${rect}`);
    }

    _stagePress(event) {
        if (event.type() !== Clutter.EventType.BUTTON_PRESS || this._drag || !this._actor.reactive ||
            !this._actor.visible || !this._view.visible)
            return Clutter.EVENT_PROPAGATE;
        const [x, y] = event.get_coords();
        if (global.stage.get_actor_at_pos(Clutter.PickMode.REACTIVE, x, y) !== this._actor)
            return Clutter.EVENT_PROPAGATE;
        return this._press(event);
    }

    _press(event) {
        const button = event.get_button();
        if (button === Clutter.BUTTON_SECONDARY) {
            this._openMenu();
            return Clutter.EVENT_STOP;
        }
        if (button !== Clutter.BUTTON_PRIMARY || !this._place || this._place.dock !== 'none')
            return Clutter.EVENT_PROPAGATE;
        const [px, py] = event.get_coords();
        const [x, y] = this._actor.get_position();
        const [w, h] = this._actor.get_size();
        this._drag = {
            px, py, x, y, w, h,
            right: px >= x + w - WIDGET_GRIP,
            bottom: py >= y + h - WIDGET_GRIP,
            grab: global.stage.grab(this._actor),
        };
        return Clutter.EVENT_STOP;
    }

    _motion(event) {
        const d = this._drag;
        if (!d)
            return Clutter.EVENT_PROPAGATE;
        const [px, py] = event.get_coords();
        const dx = px - d.px, dy = py - d.py;
        if (d.right || d.bottom) {
            this._actor.set_size(Math.round(d.right ? Math.max(48, d.w + dx) : d.w),
                Math.round(d.bottom ? Math.min(400, Math.max(16, d.h + dy)) : d.h));
        } else {
            this._actor.set_position(Math.round(d.x + dx), Math.round(d.y + dy));
        }
        return Clutter.EVENT_STOP;
    }

    _release(event) {
        if (!this._drag || event.get_button() !== Clutter.BUTTON_PRIMARY)
            return Clutter.EVENT_PROPAGATE;
        this._endDrag();
        const [x, y] = this._actor.get_position();
        const [w, h] = this._actor.get_size();
        // The app saves it, then asks for this place in its next frames.
        this._client.send(`command widget-placed ${Math.round(x)} ${Math.round(y)} ${Math.round(w)} ${Math.round(h)}`);
        this._report();
        return Clutter.EVENT_STOP;
    }

    _endDrag() {
        this._drag?.grab?.dismiss();
        this._drag = null;
    }

    _openMenu() {
        if (!this._menu) {
            this._menu = new PopupMenu.PopupMenu(this._actor, 0.5, St.Side.TOP);
            this._menu.addAction('Settings…', () => this._client.send('command settings'));
            this._menu.addAction('Hide the desktop widget', () => this._client.send('command widget-off'));
            this._menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());
            this._menu.addAction('Quit CaptionFX', () => this._client.send('command quit'));
            Main.uiGroup.add_child(this._menu.actor);
            this._menu.actor.hide();
            this._menuManager = new PopupMenu.PopupMenuManager(this._actor);
            this._menuManager.addMenu(this._menu);
        }
        this._menu.toggle();
    }
}

const NORMAL_TYPES = [Meta.WindowType.NORMAL, Meta.WindowType.DIALOG, Meta.WindowType.MODAL_DIALOG];
const SHELL_MAJOR = parseInt(PACKAGE_VERSION, 10) || 0;

/** Maximized both ways (square corners); the API changed in GNOME 49. */
function isMaximized(win) {
    if (typeof win.is_maximized === 'function')
        return win.is_maximized();
    return win.get_maximized() === Meta.MaximizeFlags.BOTH;
}

/** The top-bar menu, shown while CaptionFX is connected. */
const Indicator = GObject.registerClass(
class CaptionFXIndicator extends PanelMenu.Button {
    _init(extension, send) {
        super._init(0.0, 'CaptionFX');
        const icon = Gio.icon_new_for_string(`${extension.path}/captionfx-symbolic.svg`);
        this.add_child(new St.Icon({gicon: icon, style_class: 'system-status-icon'}));
        this._appState = true;  // what CaptionFX last said
        this._toggle = new PopupMenu.PopupSwitchMenuItem('Title effects', true);
        // setToggleState() emits 'toggled' too: only a change the user made goes to the app,
        // or the app's own update would bounce back as a toggle (and around again).
        this._toggle.connect('toggled', (item, state) => {
            if (state !== this._appState)
                send('command toggle');
        });
        this.menu.addMenuItem(this._toggle);
        this.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());
        this.menu.addAction('Settings…', () => send('command settings'));
        this.menu.addAction('Quit CaptionFX', () => send('command quit'));
    }

    setEnabled(on) {
        this._appState = on;
        this._toggle.setToggleState(on);
    }
});

/** One connected CaptionFX instance. */
class Client {
    constructor(owner, connection) {
        this._owner = owner;
        this._connection = connection;
        this._cancel = new Gio.Cancellable();
        this._out = connection.get_output_stream();
        this._queue = [];
        this._writing = false;
        this._window = null;
        this._windowSignals = [];
        this._offset = null;  // strip relative to the window's frame: {dx, dy, w, h}
        this._shown = false;

        this._slots = [];
        this._actor = null;
        this._displaySignals = [];
        this._settingsSignals = [];
        this._started = false;
        this._receiveSlots();
    }

    /**
     * The frame slots' shared-memory files come first, each as ancillary data with one byte.
     * receive_fd() blocks, and this is the shell's main thread: it is only called once the
     * socket is readable (one byte is waiting, so it returns at once). A client that never
     * sends them is dropped after a few seconds rather than freezing the desktop.
     */
    _receiveSlots() {
        const fd = this._connection.get_socket().get_fd();
        this._fdWatch = fdAddFull(GLib.PRIORITY_DEFAULT, fd,
            GLib.IOCondition.IN | GLib.IOCondition.HUP | GLib.IOCondition.ERR, (_fd, condition) => {
                try {
                    if (!(condition & GLib.IOCondition.IN))
                        throw new Error('connection closed before the frame buffers arrived');
                    const slot = this._connection.receive_fd(null);
                    try {
                        this._slots.push(GLib.MappedFile.new_from_fd(slot, false));
                    } finally {
                        GLib.close(slot);
                    }
                } catch (e) {
                    logError(e, 'CaptionFX: connection');
                    this._fdWatch = 0;
                    this._owner.dropClient(this);
                    return GLib.SOURCE_REMOVE;
                }
                if (this._slots.length < SLOT_COUNT)
                    return GLib.SOURCE_CONTINUE;
                this._fdWatch = 0;
                this._start();
                return GLib.SOURCE_REMOVE;
            });
        this._fdTimeout = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 5, () => {
            this._fdTimeout = 0;
            if (!this._started) {
                console.log('CaptionFX: the app did not send its frame buffers; disconnecting');
                this._owner.dropClient(this);
            }
            return GLib.SOURCE_REMOVE;
        });
    }

    _start() {
        this._started = true;
        if (this._fdTimeout) {
            GLib.source_remove(this._fdTimeout);
            this._fdTimeout = 0;
        }
        this._actor = new Clutter.Actor({reactive: false, visible: false});
        this._content = St.ImageContent.new_with_preferred_size(1, 1);
        this._actor.set_content(this._content);
        this._actor.set_content_gravity(Clutter.ContentGravity.RESIZE_FILL);
        global.window_group.add_child(this._actor);

        this._in = new Gio.DataInputStream({base_stream: this._connection.get_input_stream(), close_base_stream: false});
        this._displaySignals = [
            global.display.connect('notify::focus-window', () => this._track()),
            global.display.connect('restacked', () => this._restack()),
        ];
        this._settings = new Gio.Settings({schema_id: 'org.gnome.desktop.wm.preferences'});
        this._interface = new Gio.Settings({schema_id: 'org.gnome.desktop.interface'});
        this._settingsSignals = [
            [this._settings, this._settings.connect('changed', () => this._report())],
            [this._interface, this._interface.connect('changed', () => this._report())],
        ];
        this._readLine();
        this._track();
        console.log('CaptionFX: app connected');
    }

    destroy() {
        this._cancel.cancel();
        if (this._fdWatch) {
            GLib.source_remove(this._fdWatch);
            this._fdWatch = 0;
        }
        if (this._fdTimeout) {
            GLib.source_remove(this._fdTimeout);
            this._fdTimeout = 0;
        }
        this._untrack();
        for (const id of this._displaySignals)
            global.display.disconnect(id);
        this._displaySignals = [];
        for (const [obj, id] of this._settingsSignals)
            obj.disconnect(id);
        this._settingsSignals = [];
        this._actor?.destroy();
        this._actor = null;
        this._widget?.destroy();
        this._widget = null;
        try {
            this._connection.close(null);
        } catch (e) {}
        this._slots = null;
    }

    send(line) {
        this._queue.push(line + '\n');
        this._flush();
    }

    _flush() {
        if (this._writing || this._queue.length === 0)
            return;
        this._writing = true;
        const bytes = new GLib.Bytes(new TextEncoder().encode(this._queue.join('')));
        this._queue = [];
        this._out.write_bytes_async(bytes, GLib.PRIORITY_DEFAULT, this._cancel, (stream, res) => {
            try {
                stream.write_bytes_finish(res);
            } catch (e) {
                this._owner.dropClient(this);
                return;
            }
            this._writing = false;
            this._flush();
        });
    }

    _readLine() {
        this._in.read_line_async(GLib.PRIORITY_DEFAULT, this._cancel, (stream, res) => {
            let line;
            try {
                [line] = stream.read_line_finish_utf8(res);
            } catch (e) {
                line = null;
            }
            if (line === null) {
                this._owner.dropClient(this);
                return;
            }
            try {
                this._handle(line.split(' '));
            } catch (e) {
                logError(e, 'CaptionFX');
            }
            this._readLine();
        });
    }

    _handle(words) {
        switch (words[0]) {
        case 'hello':
            this.send('caps widget');
            this._report();
            break;
        case 'widget':
            this._showWidget(words);
            break;
        case 'widget-hide':
            this._widget?.hide();
            break;
        case 'frame':
            this._showFrame(words);
            break;
        case 'hide':
            this._shown = false;
            this._actor.hide();
            break;
        case 'enabled':
            this._owner.setEnabled(words[1] === '1');
            break;
        }
    }

    _showFrame(words) {
        const [slot, w, h, stride] = words.slice(1, 5).map(Number);
        const id = words[5];
        const [dx, dy, lw, lh] = words.slice(6, 10).map(Number);
        const win = this._window;
        const mapped = this._slots?.[slot];
        // The app writes at most the slot's size; never let a bad message read past it.
        const fits = mapped && w > 0 && h > 0 && stride >= w * 4 && stride * h <= mapped.get_length();
        if (win && String(win.get_id()) === id && fits) {
            // The mapped slot itself: no copy until the texture upload.
            this._setBytes(this._slots[slot].get_bytes(), w, h, stride);
            this._offset = {dx, dy, w: lw, h: lh};
            this._place();
            if (!this._shown) {
                this._shown = true;
                this._actor.show();
                this._restack();
            }
        }
        this.send(`done ${slot}`);
    }

    _setBytes(data, w, h, stride) {
        setBytes(this._content, data, w, h, stride);
    }

    _showWidget(words) {
        const [slot, w, h, stride, x, y, lw, lh] = words.slice(1, 9).map(Number);
        const [dock, reserve, onTop, clickThrough, hideFullscreen] = words.slice(9, 14);
        const mapped = this._slots?.[slot];
        const size = stride * h;
        const fits = mapped && w > 0 && h > 0 && stride >= w * 4 && WIDGET_OFFSET + size <= mapped.get_length() &&
            [x, y, lw, lh].every(Number.isFinite) && lw > 0 && lh > 0;
        if (fits) {
            // A view into the mapped slot: no copy until the texture upload.
            const data = mapped.get_bytes().new_from_bytes(WIDGET_OFFSET, size);
            this._widget ??= new ShellWidget(this);
            this._widget.show(data, w, h, stride, {
                x, y, w: lw, h: lh,
                dock: ['top', 'bottom'].includes(dock) ? dock : 'none',
                reserve: reserve === '1',
                onTop: onTop === '1',
                clickThrough: clickThrough === '1',
                hideFullscreen: hideFullscreen === '1',
            });
        }
        this.send(`widget-done ${slot}`);
    }

    /** Puts the actor over the tracked window's frame at the strip offset. */
    _place() {
        if (!this._window || !this._offset)
            return;
        const f = this._window.get_frame_rect();
        this._actor.set_position(f.x + this._offset.dx, f.y + this._offset.dy);
        this._actor.set_size(this._offset.w, this._offset.h);
    }

    _restack() {
        const actor = this._window?.get_compositor_private();
        if (actor && actor.get_parent() === global.window_group)
            global.window_group.set_child_above_sibling(this._actor, actor);
    }

    _untrack() {
        if (this._window) {
            for (const id of this._windowSignals)
                this._window.disconnect(id);
        }
        this._windowSignals = [];
        this._window = null;
    }

    _track() {
        if (!this._started)
            return;
        const win = global.display.focus_window;
        if (win === this._window)
            return;
        this._untrack();
        this._window = win;
        this._offset = null;
        this._shown = false;
        this._actor.hide();
        if (win) {
            this._windowSignals = [
                win.connect('position-changed', () => {
                    this._place();  // in the same frame as the window: no lag
                    this._report();
                }),
                win.connect('size-changed', () => this._report()),
                win.connect('notify::title', () => this._report()),
                win.connect('notify::fullscreen', () => this._report()),
                win.connect('notify::minimized', () => this._report()),
                win.connect('notify::maximized-horizontally', () => this._report()),
                win.connect('notify::maximized-vertically', () => this._report()),
                win.connect('unmanaged', () => this._track()),
            ];
        }
        this._report();
    }

    _report() {
        if (!this._started)
            return;
        const win = this._window;
        const lines = ['report'];
        if (win) {
            const frame = win.get_frame_rect();
            const client = win.frame_rect_to_client_rect(frame);
            const monitor = win.get_monitor();
            const geometry = monitor >= 0 ? global.display.get_monitor_geometry(monitor) : null;
            const scale = monitor >= 0 ? global.display.get_monitor_scale(monitor) : 1;
            lines.push(
                `id\t${win.get_id()}`,
                `caption\t${esc(win.get_title())}`,
                `app\t${esc(win.get_wm_class() ?? win.get_gtk_application_id() ?? '')}`,
                `frame\t${rect(frame)}`,
                `client\t${rect(client)}`,
                `fullscreen\t${win.is_fullscreen() ? 1 : 0}`,
                `maximized\t${isMaximized(win) ? 1 : 0}`,
                `minimized\t${win.minimized ? 1 : 0}`,
                `normal\t${NORMAL_TYPES.includes(win.get_window_type()) && !win.skip_taskbar ? 1 : 0}`,
                `decorated\t${win.decorated ? 1 : 0}`,
                `output\t${monitor}`,
                `output_geometry\t${rect(geometry)}`,
                `scale\t${scale}`);
        }
        // How Mutter draws title bars (X11 apps; GTK 4 frames following these settings).
        lines.push(
            `button_layout\t${esc(this._settings.get_string('button-layout'))}`,
            `titlebar_font\t${esc(this._settings.get_boolean('titlebar-uses-system-font')
                ? this._interface.get_string('font-name') : this._settings.get_string('titlebar-font'))}`,
            `color_scheme\t${esc(this._interface.get_string('color-scheme'))}`,
            `shell_version\t${SHELL_MAJOR}`,
            'end');
        this.send(lines.join('\n'));
    }
}

export default class CaptionFXExtension extends Extension {
    enable() {
        this._clients = new Set();
        this._indicator = null;
        this._enabled = true;
        const path = GLib.build_filenamev([GLib.get_user_runtime_dir(), SOCKET_NAME]);
        GLib.unlink(path);
        this._service = new Gio.SocketService();
        this._service.add_address(Gio.UnixSocketAddress.new(path), Gio.SocketType.STREAM,
            Gio.SocketProtocol.DEFAULT, null);
        this._service.connect('incoming', (service, connection) => {
            try {
                this._addClient(connection);
            } catch (e) {
                logError(e, 'CaptionFX: connection');
            }
            return true;
        });
        this._service.start();
        this._path = path;
    }

    disable() {
        for (const c of this._clients)
            c.destroy();
        this._clients.clear();
        this._service?.stop();
        this._service?.close();
        this._service = null;
        if (this._path)
            GLib.unlink(this._path);
        this._indicator?.destroy();
        this._indicator = null;
    }

    _addClient(connection) {
        // One CaptionFX at a time: a new one (e.g. after an update) replaces the old.
        for (const c of this._clients)
            c.destroy();
        this._clients.clear();
        const client = new Client(this, connection);
        this._clients.add(client);
        if (!this._indicator) {
            this._indicator = new Indicator(this, line => {
                for (const c of this._clients)
                    c.send(line);
            });
            Main.panel.addToStatusArea(this.uuid, this._indicator);
        }
        this._indicator.setEnabled(this._enabled);
    }

    dropClient(client) {
        if (!this._clients.has(client))
            return;
        this._clients.delete(client);
        client.destroy();
        if (this._clients.size === 0) {
            this._indicator?.destroy();
            this._indicator = null;
        }
    }

    setEnabled(on) {
        this._enabled = on;
        this._indicator?.setEnabled(on);
    }
}
