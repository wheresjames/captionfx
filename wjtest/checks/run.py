#!/usr/bin/env python3
"""CaptionFX's checks C1-C19 against a running CaptionFX (wjtest.toml [checks]).

Runs inside the session it checks (a container or a VM guest) and drives CaptionFX only
from outside: window-system tools, screenshots, `captionfx --status`, `captionfx --quit`,
the config file and the install script. Opens its own test windows (wjtest's testwindows),
and writes results.json (wjtest's results format), screenshots and logs into --out; wjtest
makes the report from them. wjtest starts CaptionFX ([check.<os>] app) before the checks.

Stdlib only (python3 >= 3.8), so it runs in any guest without installing anything."""

from __future__ import annotations

import argparse
import contextlib
import json
import os
import re
import socket
import subprocess
import sys
import time
from typing import Callable, Optional

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

# wjtest's agent, beside this file: the session's driver, images, processes, test windows,
# CaptionFX as wjtest starts it ([check.<os>] app), results in wjtest's format (each check's
# progress in wjtest's UI, and its own network use), and the network as wjtest watches it from
# outside (which process made each connection: a Linux guest with bpftrace, Windows, containers).
import app as wjapp  # noqa: E402
import drivers  # noqa: E402
import proc  # noqa: E402
import testwindows  # noqa: E402
from image import Image, Rect, changed_fraction, diff  # noqa: E402
import net  # noqa: E402
from report import Check, Results, Skip  # noqa: E402

CHECKS = {
    "C1": "Decorates the focused window",
    "C2": "Draws, and reacts to audio",
    "C3": "Buttons stay usable",
    "C4": "Follows focus",
    "C5": "App-drawn title bars",
    "C6": "Fullscreen",
    "C7": "Song titles",
    "C8": "Install and restart",
    "C9": "Resources",
    "C10": "Clean quit",
    "C11": "Stays off the network",
    "C12": "Desktop widget",
    "C13": "Widget docking",
    "C14": "Tray icon animates",
    "C15": "Displays settings pages",
    "C16": "Widget returns without focus",
    "C17": "Recovers from restarts",
    "C18": "Widget by mouse",
    "C19": "Widget over fullscreen",
}
# C9 before C8: the restarted copy logs to /dev/null, and C9 reads the log. C11 last: it
# judges what CaptionFX's sockets did while all the others ran.
# C12-C14 (the other displays) before C9, which measures the title bar alone.
# C17 after C9: it restarts the audio server and the shell extension, which C9 should not see.
ORDER = ["C1", "C2", "C3", "C4", "C5", "C6", "C7", "C12", "C13", "C16", "C18", "C19", "C14", "C15", "C9", "C17",
         "C8", "C10", "C11"]

WINDOWS = sys.platform == "win32"
# macOS: no title bar effect (its windows have none to fill), so no test windows to decorate:
# the checks there are the other displays', the resources, install, quit and the network.
MAC = sys.platform == "darwin"
MAC_SKIPS = {"C1": "no title bar effect on macOS", "C2": "no title bar effect on macOS (C12 checks the widget)",
             "C3": "no title bar effect on macOS", "C4": "no title bar effect on macOS",
             "C5": "no title bar effect on macOS", "C6": "no title bar effect on macOS",
             "C7": "song titles come from Music and Spotify on macOS; the test player is neither"}

# The test windows: other programs' title bars for CaptionFX to decorate, focus and move; the
# first is the main one. (kind, title, where: x, y, width, height, when the screen has room.)
TEST_WINDOWS = [("notepad", "TB Notepad", None), ("cmd", "TB cmd", None), ("winforms", "TB WinForms", None)] \
    if WINDOWS else [] if MAC else [("xterm", "TB xterm", (120, 140, 900, 420)), ("gtk3", "TB GTK3", (1100, 140, 640, 360)),
                     ("qt", "TB Qt", (220, 660, 640, 320))]
# The Windows guest's music player (its session hook), controlled through this port.
WINDOWS_PLAYER = "tcp:47811"


class Context:
    def __init__(self, args: argparse.Namespace, driver):
        self.args = args
        self.d = driver
        self.out = args.out
        os.makedirs(os.path.join(self.out, "logs"), exist_ok=True)
        self.windows: list[str] = []                       # the test windows' titles, as shown
        self.sockets: Optional[proc.SocketWatch] = None    # C11: CaptionFX's own sockets, all run long
        self.net = None                                    # C11: wjtest's watch of the network
        self.network: Optional[dict] = None                # what it saw (C11)

    # ---- CaptionFX from outside -----------------------------------------------------

    def status(self) -> Optional[dict]:
        try:
            r = subprocess.run([self.args.captionfx, "--config", self.args.config, "--status"],
                               capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=5)
        except subprocess.TimeoutExpired:
            return None
        if r.returncode != 0:
            return None
        try:
            return json.loads(r.stdout)
        except json.JSONDecodeError:
            return None

    def wait_status(self, pred: Callable[[dict], bool], timeout: float, interval: float = 0.02):
        """(status, seconds) once pred(status) holds, else (last status, None)."""
        t0 = time.monotonic()
        last = None
        while True:
            s = self.status()
            if s is not None:
                last = s
                if pred(s):
                    return s, time.monotonic() - t0
            if time.monotonic() - t0 > timeout:
                return last, None
            time.sleep(interval)

    def set_enabled(self, on: bool) -> None:
        """Turns the effect on or off through the config file (CaptionFX watches it)."""
        with open(self.args.config, encoding="utf-8") as f:
            text = f.read()
        new = re.sub(r"(\[general\][^\[]*?\benabled\s*=\s*)(true|false)",
                     lambda m: m.group(1) + ("true" if on else "false"), text, count=1, flags=re.S)
        if new != text:
            self.write_config(new)

    def write_config(self, text: str) -> None:
        tmp = self.args.config + ".tb"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(text)
        # Windows refuses the rename while CaptionFX has the file open (reading the
        # previous change); a moment later it works, as editors' atomic saves retry.
        for attempt in range(50):
            try:
                os.replace(tmp, self.args.config)
                break
            except PermissionError:
                if attempt == 49:
                    raise
                time.sleep(0.02)

    @contextlib.contextmanager
    def settings(self, changes: dict[str, dict[str, object]]):
        """The config with changes ({table: {key: value}}) for the block, then as it was."""
        with open(self.args.config, encoding="utf-8") as f:
            before = f.read()
        text = before
        for table, values in changes.items():
            for key, value in values.items():
                text = toml_set(text, table, key, value)
        self.write_config(text)
        try:
            yield
        finally:
            self.write_config(before)

    def display(self, s: Optional[dict], name: str) -> Optional[dict]:
        """One of --status's displays (titlebar, widget, tray)."""
        for d in (s or {}).get("displays") or []:
            if d.get("name") == name:
                return d
        return None

    def config_value(self, key: str, default: str) -> str:
        try:
            with open(self.args.config, encoding="utf-8") as f:
                m = re.search(rf"^\s*{re.escape(key)}\s*=\s*([^#\n]+)", f.read(), re.M)
            return m.group(1).strip().strip('"') if m else default
        except OSError:
            return default

    # ---- the music player --------------------------------------------------------------
    # mpv's IPC socket in the containers and Linux guests (--player mpv:<socket>), the
    # Windows guest's player through its control port (--player tcp:<port>).

    @property
    def has_player(self) -> bool:
        return bool(self.args.player)

    def pause(self, on: bool) -> bool:
        if self.args.player.startswith("tcp:"):
            return self.tcp_player("pause" if on else "play") == "ok"
        reply = self.mpv("set_property", "pause", on)
        return bool(reply) and reply.get("error") == "success"

    def next_track(self) -> tuple[bool, str]:
        """Skips to the next track: (worked, what the player said)."""
        if self.args.player.startswith("tcp:"):
            reply = self.tcp_player("next") or "no reply"
            return reply == "ok", reply
        reply = self.mpv("playlist-next", "force")
        return bool(reply) and reply.get("error") == "success", (reply or {}).get("error", "no reply")

    def track_position(self) -> Optional[int]:
        """The 0-based playlist position, or None."""
        if self.args.player.startswith("tcp:"):
            reply = self.tcp_player("pos")
            return int(reply) if reply and reply.isdigit() else None
        pos = (self.mpv("get_property", "playlist-pos") or {}).get("data", -1)
        return pos if isinstance(pos, int) and pos >= 0 else None

    def tcp_player(self, command: str) -> Optional[str]:
        try:
            with socket.create_connection(("127.0.0.1", int(self.args.player[4:])), timeout=2) as s:
                s.sendall((command + "\n").encode())
                buf = b""
                while b"\n" not in buf:
                    chunk = s.recv(1024)
                    if not chunk:
                        break
                    buf += chunk
            return buf.decode(errors="replace").strip()
        except (OSError, ValueError):
            return None

    def mpv(self, *command) -> Optional[dict]:
        """Sends a command to mpv's IPC socket; its reply, or None without a player."""
        path = self.args.player[4:] if self.args.player.startswith("mpv:") else ""
        if not path or not os.path.exists(path):
            return None
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(2)
        try:
            s.connect(path)
            s.sendall((json.dumps({"command": list(command)}) + "\n").encode())
            buf = b""
            while b"\n" not in buf:
                chunk = s.recv(4096)
                if not chunk:
                    break
                buf += chunk
            for line in buf.splitlines():
                msg = json.loads(line)
                if "error" in msg:  # the reply (events have no "error"); "success" when it worked
                    return msg
            return None
        except OSError:
            return None
        finally:
            s.close()

    # ---- evidence -------------------------------------------------------------------

    def shot(self, res: Check, name: str, label: str, region: Optional[Rect] = None, pad: int = 12) -> Image:
        if region is not None and pad:
            region = Rect(max(0, region.x - pad), max(0, region.y - pad), region.w + 2 * pad, region.h + 2 * pad)
        img = self.d.screenshot(region)
        res.shot(label, img, f"{res.id}-{name}")
        return img

    def frames(self, region: Rect, n: int, interval: float) -> list[Image]:
        out = []
        for _ in range(n):
            out.append(self.d.screenshot(region))
            time.sleep(interval)
        return out

    # ---- helpers --------------------------------------------------------------------

    def focus(self, title: Optional[str], timeout: float = 3.0):
        """Activates the test window titled title; (window id, status) once decorated.
        None (macOS, no test windows): (0, the status)."""
        if title is None:
            return 0, self.status()
        # Looked for again for a moment: xdotool's search fails, finding nothing, when a window
        # goes away while it walks the tree (a test window just closed).
        wid, t0 = 0, time.monotonic()
        while not wid:
            wid = self.d.find_window(title)
            if not wid and time.monotonic() - t0 > 2:
                raise RuntimeError(f"test window '{title}' not found")
            if not wid:
                time.sleep(0.1)
        self.d.activate(wid)
        s, _ = self.wait_status(lambda s: bool(s.get("target")) and s["target"]["id"] == wid and s["visible"],
                                timeout)
        return wid, s

    @property
    def has_sound(self) -> bool:
        """An audio output to play the music through. Not in a macOS VM whose machine has no
        `sound = true`: the music is silent and CaptionFX's tap hears nothing, so pausing it
        changes nothing."""
        if not MAC:
            return True
        if not hasattr(self, "_sound"):
            r = subprocess.run(["system_profiler", "SPAudioDataType"], capture_output=True, text=True, timeout=30)
            self._sound = "Output Channels" in r.stdout or "Default Output Device" in r.stdout
        return self._sound

    @property
    def main_window(self) -> Optional[str]:
        """The main test window's title; None where there are none (macOS)."""
        return self.windows[0] if self.windows else None

    @contextlib.contextmanager
    def effect_off(self, settle: float = 0.4):
        """CaptionFX turned off (the window manager's own drawing) for the block, then on again."""
        self.set_enabled(False)
        self.wait_status(lambda s: not s["visible"], 3)
        time.sleep(settle)  # let the compositor repaint
        try:
            yield
        finally:
            self.set_enabled(True)
            self.wait_status(lambda s: s["visible"], 3)
            time.sleep(0.3)

    def bare(self, region: Rect) -> Image:
        """The region with CaptionFX turned off."""
        with self.effect_off():
            return self.d.screenshot(region)


def target_strip(s: dict) -> Rect:
    return Rect.of(s["target"]["strip"])


def toml_set(text: str, table: str, key: str, value: object) -> str:
    """text with [table] key set to value (added where missing)."""
    literal = ("true" if value else "false") if isinstance(value, bool) else \
        json.dumps(value) if isinstance(value, str) else str(value)
    header = re.search(rf"^\[{re.escape(table)}\][ \t]*$", text, re.M)
    if not header:
        return text.rstrip("\n") + f"\n\n[{table}]\n{key} = {literal}\n"
    end = re.search(r"^\[", text[header.end():], re.M)
    section_end = header.end() + (end.start() if end else len(text) - header.end())
    section = text[header.end():section_end]
    line = re.compile(rf"^([ \t]*{re.escape(key)}[ \t]*=)[^\n]*$", re.M)
    if line.search(section):
        section = line.sub(lambda m: f"{m.group(1)} {literal}", section, count=1)
    else:
        section = f"\n{key} = {literal}" + section
    return text[:header.end()] + section + text[section_end:]


def maximize(ctx: "Context", wid: int, on: bool) -> bool:
    """Maximizes (or restores) a window; False where it can't, or the window manager didn't.
    The driver's own set_maximized (X11, KWin, GNOME, labwc), confirmed through its states();
    Windows through ShowWindow."""
    if WINDOWS:
        import ctypes
        user32 = ctypes.windll.user32
        user32.ShowWindow(ctypes.c_void_p(wid), 3 if on else 9)  # SW_MAXIMIZE, SW_RESTORE
        return bool(user32.IsZoomed(ctypes.c_void_p(wid))) == on
    if not hasattr(ctx.d, "set_maximized"):
        return False
    try:
        ctx.d.set_maximized(wid, on)
    except Exception:  # noqa: BLE001 - a driver (or its shell extension) without it
        return False
    t0 = time.monotonic()
    while time.monotonic() - t0 < 3:
        try:
            if ("MAXIMIZED_VERT" in ctx.d.states(wid)) == on:
                return True
        except Exception:  # noqa: BLE001
            return False
        time.sleep(0.1)
    return False


# ---- the checks -----------------------------------------------------------------------

def c1(ctx: Context, res: Check) -> None:
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s and s.get("target")) and s["target"]["id"] == wid,
                      f"--status reports window {hex(wid)} ('{ctx.windows[0]}') as the target"):
        res.note(f"status target: {json.dumps(s.get('target') if s else None)}")
        return
    t = s["target"]
    bar = ctx.d.title_bar(wid)
    strip = Rect.of(t["strip"])
    res.note(f"title bar (window system): {bar}; strip (--status): {strip}; recreated: {t['recreated']}")
    res.expect(t["title"] == ctx.d.title(wid), f"title matches: '{t['title']}'")
    res.expect(bar.h > 0, f"the window has a WM title bar ({bar.h} px)")
    inside = strip.intersect(Rect(bar.x - 2, bar.y - 2, bar.w + 4, bar.h + 4))
    res.expect(inside == strip, "the strip lies within the title bar (±2 px)")
    res.expect(strip.h >= 0.6 * bar.h, f"the strip covers the title bar's height ({strip.h} of {bar.h} px)")
    res.expect(strip.w >= 0.5 * bar.w, f"the strip covers most of its width ({strip.w} of {bar.w} px)")
    if ctx.config_value("recreate_title_bar", "true") == "true":
        res.expect(t["recreated"], "the title bar is recreated (recreate_title_bar = true)"
                   + ("" if t["recreated"] else ": CaptionFX fell back to the plain overlay"))
    time.sleep(0.5)  # the first frames after a focus change
    ctx.shot(res, "titlebar", "Focused window's title bar", bar)


def c2(ctx: Context, res: Check) -> None:
    ctx.d.park_pointer()
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s and s.get("target")), "a window is decorated"):
        return
    strip = target_strip(s)
    ctx.pause(False)
    time.sleep(0.5)
    bare = ctx.bare(strip)
    res.shot("Without CaptionFX", bare, "C2-bare")
    playing = ctx.frames(strip, 8, 0.12)
    res.shot("With CaptionFX, music playing", playing[0], "C2-playing")

    vs_bare = min(changed_fraction(f, bare) for f in playing)
    res.expect(vs_bare > 0.05, f"the strip differs from the bare title bar ({vs_bare:.0%} of pixels changed)")
    motion = sum(diff(a, b) for a, b in zip(playing, playing[1:])) / (len(playing) - 1)
    res.expect(motion > 0.3, f"the strip changes over time (mean frame difference {motion:.2f})")
    if not ctx.has_player:
        res.note("no music player control (--player); the 'calmer while paused' part is not checked")
        return
    ctx.pause(True)
    time.sleep(2.5)  # the analyser decays, and the song title gives way to the window title
    paused = ctx.frames(strip, 8, 0.12)
    ctx.pause(False)
    res.shot("With CaptionFX, music paused", paused[0], "C2-paused")
    calm = sum(diff(a, b) for a, b in zip(paused, paused[1:])) / (len(paused) - 1)
    res.expect(calm < motion * 0.7, f"calmer while the music is paused (frame difference {calm:.2f} vs {motion:.2f})")
    st = ctx.status() or {}
    res.note(f"audio: {st.get('audio', '?')}; effect: {st.get('effect')} "
             f"({'fallback' if st.get('fallback') else 'shader'}), {st.get('fps')} fps")


def c3(ctx: Context, res: Check) -> None:
    ctx.d.park_pointer()
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s and s.get("target")), "a window is decorated"):
        return
    t = s["target"]
    strip = Rect.of(t["strip"])
    bar = ctx.d.title_bar(wid)
    # Where the buttons are: the holes CaptionFX leaves (recreated title bar), else the
    # parts of the title bar the strip leaves out.
    if t["recreated"] and t["holes"]:
        regions = [Rect.of(h).offset(strip.x, strip.y) for h in t["holes"]]
        res.note(f"buttons: {len(regions)} holes reported by --status")
    else:
        regions = [r for r in (Rect(bar.x, bar.y, strip.x - bar.x, bar.h),
                               Rect(strip.x + strip.w, bar.y, bar.x + bar.w - strip.x - strip.w, bar.h)) if r.area > 0]
        res.note("buttons: the title bar outside the strip")
    if regions:
        with ctx.effect_off():
            bare = [ctx.d.screenshot(r) for r in regions]
        time.sleep(0.1)
        worst = 0.0
        for _ in range(3):
            worst = max(worst, max(diff(ctx.d.screenshot(r), b) for r, b in zip(regions, bare)))
            time.sleep(0.15)
        res.expect(worst < 12, f"the buttons look as without CaptionFX (largest mean difference {worst:.1f})")
    ctx.shot(res, "buttons", "Title bar with the buttons", bar)
    if t["recreated"]:
        corner_check(ctx, res, strip, t.get("corner_radius", 0))

    # A drag on the effect must reach the window manager: the window moves.
    if t["recreated"] and Rect.of(t["title_area"]).area > 0:
        ta = Rect.of(t["title_area"])
        px, py = strip.x + ta.x + ta.w // 2, strip.y + strip.h // 2
    else:
        px, py = strip.x + strip.w // 2, strip.y + strip.h // 2
    before = ctx.d.client_rect(wid)
    # Towards where there's room: on a small screen (a Raspberry Pi's 800x480 display) a window
    # dragged into the screen's edge stops there (Openbox's edge resistance), whatever the drag.
    screen = ctx.d.screenshot()
    dx = 60 if before.x + before.w + 60 + 30 <= screen.width else -60
    dy = 40 if before.y + before.h + 40 + 30 <= screen.height else -40
    ctx.d.drag(px, py, dx, dy)
    time.sleep(0.5)
    after = ctx.d.client_rect(wid)
    moved = (after.x - before.x, after.y - before.y)
    res.expect(abs(moved[0] - dx) <= 10 and abs(moved[1] - dy) <= 10,
               f"dragging the title bar through the effect moves the window (by {moved[0]}, {moved[1]}; expected {dx}, {dy})")
    s2, _ = ctx.wait_status(lambda s: bool(s.get("target")) and Rect.of(s["target"]["strip"]) != strip, 1.0)
    if s2 and s2.get("target"):
        ns = Rect.of(s2["target"]["strip"])
        res.expect((ns.x - strip.x, ns.y - strip.y) == moved, f"the strip moved with it (to {ns})")
    ctx.d.drag(px + moved[0], py + moved[1], -moved[0], -moved[1])
    time.sleep(0.4)
    ctx.d.park_pointer()


def corner_check(ctx: Context, res: Check, strip: Rect, radius: int) -> None:
    """The window's own rounded corners stay as they are: the pixels outside them (not the
    bar's colour in the bare title bar) must look the same with CaptionFX on."""
    bare = ctx.bare(strip)
    time.sleep(0.3)
    shown = ctx.d.screenshot(strip)
    w, h = bare.width, bare.height
    px = lambda img, x, y: img.data[(y * w + x) * 3:(y * w + x) * 3 + 3]  # noqa: E731
    row = sorted(bytes(px(bare, x, h // 2)) for x in range(w // 3, 2 * w // 3))
    bar = row[len(row) // 2]
    # The top rows of each end, where the corner's curve is (buttons and icons sit lower).
    outside, leaked = 0, 0
    for side in (0, 1):
        for y in range(min(6, h)):
            for x in range(min(24, w)):
                xx = x if side == 0 else w - 1 - x
                b = px(bare, xx, y)
                if max(abs(p - q) for p, q in zip(b, bar)) <= 14:
                    continue  # the bar itself
                outside += 1
                if max(abs(p - q) for p, q in zip(b, px(shown, xx, y))) > 64:
                    leaked += 1
    if outside == 0:
        res.note(f"the window's top corners are square (CaptionFX radius {radius} px)")
        return
    res.expect(leaked <= 2, f"the rounded corners stay clear: {leaked} of {outside} pixels outside them "
                            f"changed (CaptionFX radius {radius} px)")


def c4(ctx: Context, res: Check) -> None:
    if len(ctx.windows) < 2:
        raise Skip("needs at least two test windows")
    ctx.focus(ctx.windows[0])
    order = ctx.windows[1:] + ctx.windows[:1]
    for title in order:
        wid = ctx.d.find_window(title)
        if not res.expect(wid != 0, f"window '{title}' exists"):
            continue
        ctx.d.activate(wid)
        t0 = time.monotonic()
        s, took = ctx.wait_status(lambda s: bool(s.get("target")) and s["target"]["id"] == wid and s["visible"], 2.0)
        if took is not None:
            took = time.monotonic() - t0
        ok = took is not None and took <= 0.25
        res.expect(ok, f"'{title}' ({ctx.d.app(wid)}): decorated after "
                       + (f"{took * 1000:.0f} ms" if took is not None else "never (2 s)"))
        if s and s.get("target") and s["target"]["id"] == wid:
            time.sleep(0.4)  # the compositor shows the moved overlay a frame or two later
            ctx.shot(res, re.sub(r"\W+", "_", title), f"'{title}' focused", target_strip(s))


CSD_TITLE = "TB CSD"


@contextlib.contextmanager
def csd_window(ctx: Context):
    """A window with a title bar it draws itself (GTK 3's header bar, csd_window.py), for the
    block: its id, or 0 when it didn't show. Started as wjtest starts its toolkit windows (on
    GNOME on Wayland, through Xwayland)."""
    from csd_window import CSD_APP  # noqa: F401 - beside this file
    env = testwindows._toolkit_env(ctx.d) if hasattr(testwindows, "_toolkit_env") else dict(os.environ)
    python = testwindows._python() if hasattr(testwindows, "_python") else sys.executable
    p = subprocess.Popen([python, os.path.join(os.path.dirname(os.path.abspath(__file__)), "csd_window.py"),
                          CSD_TITLE, f"CaptionFX wjtest: {ctx.args.target}"], env=env,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                         start_new_session=True)
    wid = 0
    try:
        t0 = time.monotonic()
        while not wid and p.poll() is None and time.monotonic() - t0 < 15:
            try:
                wid = ctx.d.find_window(CSD_TITLE)
            except Exception:  # noqa: BLE001 - not there yet
                wid = 0
            if not wid:
                time.sleep(0.2)
        yield wid, p
    finally:
        with contextlib.suppress(OSError):
            os.killpg(p.pid, 15)
        with contextlib.suppress(subprocess.TimeoutExpired):
            p.wait(5)


def c5(ctx: Context, res: Check) -> None:
    """A window that draws its own title bar: left alone by default (decorate_csd off), its top
    strip decorated with decorate_csd on, and an [apps] height opting it in, or out, either
    way."""
    if WINDOWS:
        raise Skip("no test window with an app-drawn title bar on Windows")
    from csd_window import CSD_APP
    ctx.d.park_pointer()
    ctx.pause(False)
    with ctx.settings({"overlay": {"decorate_csd": False}}), csd_window(ctx) as (wid, p):
        if not res.expect(bool(wid), "a window with a header bar opens (GTK 3)"):
            if p.poll() is not None:
                res.note(f"it exited ({p.returncode}): {p.stderr.read().decode(errors='replace').strip()[-300:]}")
            return
        ctx.d.activate(wid)
        s, took = ctx.wait_status(lambda s: CSD_APP in str(s.get("focused_app", "")).lower(), 5, 0.1)
        if not res.expect(took is not None, f"CaptionFX sees it focused (focused_app {(s or {}).get('focused_app')!r})"):
            return
        app = s["focused_app"]
        time.sleep(1.0)  # what it would draw, it draws by now
        s = ctx.status() or {}
        res.expect(not (s.get("target") or {}).get("id") == wid,
                   "left alone while decorate_csd is off")

        # Decorated: the top csd_height (logical px) of what is seen of it.
        with ctx.settings({"overlay": {"decorate_csd": True}}):
            s, took = ctx.wait_status(lambda s: (s.get("target") or {}).get("id") == wid and s["visible"], 5, 0.1)
            if not res.expect(took is not None, "decorated once decorate_csd is on"):
                res.shot("The window, not decorated", ctx.d.screenshot(), "C5-not-decorated")
                return
            t = s["target"]
            res.expect(bool(t.get("csd")), "--status says the app draws the title bar (csd)")
            strip, scale = target_strip(s), float(t.get("scale") or 1)
            want = round(int(ctx.config_value("csd_height", "36")) * scale)
            res.note(f"strip {strip.w}x{strip.h}+{strip.x}+{strip.y} at scale {scale:g}")
            res.expect(abs(strip.h - want) <= 1, f"as tall as csd_height: {strip.h} px (expected {want})")
            try:
                client = ctx.d.client_rect(wid)
            except Skip:
                client = None
            if client is not None:
                # Inside the window, at its top: past GTK's invisible shadow margin, no further.
                inside = (strip.x >= client.x - 1 and strip.x + strip.w <= client.x + client.w + 1
                          and client.y - 1 <= strip.y <= client.y + round(80 * scale))
                res.expect(inside, f"at the top of the window ({client.w}x{client.h}+{client.x}+{client.y})")
            time.sleep(0.5)
            bare = ctx.bare(strip)
            res.shot("Without CaptionFX", bare, "C5-bare")
            playing = ctx.frames(strip, 8, 0.12)
            res.shot("With CaptionFX", playing[0], "C5-decorated")
            vs_bare = min(changed_fraction(f, bare) for f in playing)
            res.expect(vs_bare > 0.05, f"it draws over the header bar ({vs_bare:.0%} of pixels changed)")
            motion = sum(diff(a, b) for a, b in zip(playing, playing[1:])) / (len(playing) - 1)
            res.expect(motion > 0.3, f"and changes over time (mean frame difference {motion:.2f})")

            # An [apps] height of 0 turns it off for that app, decorate_csd or not.
            with ctx.settings({"apps": {json.dumps(app): 0}}):
                _, took = ctx.wait_status(lambda s: (s.get("target") or {}).get("id") != wid, 5, 0.1)
                res.expect(took is not None, f"left alone with [apps] \"{app}\" = 0")

        # Listed with a height, it is decorated with decorate_csd off, at that height.
        with ctx.settings({"apps": {json.dumps(app): 30}}):
            s, took = ctx.wait_status(lambda s: (s.get("target") or {}).get("id") == wid and s["visible"], 5, 0.1)
            ok = res.expect(took is not None, f"decorated with [apps] \"{app}\" = 30 and decorate_csd off")
            if ok:
                h, want = target_strip(s).h, round(30 * float(s["target"].get("scale") or 1))
                res.expect(abs(h - want) <= 1, f"at that height: {h} px (expected {want})")
    ctx.focus(ctx.main_window, 5)


def c6(ctx: Context, res: Check) -> None:
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s and s.get("target")), "a window is decorated"):
        return
    try:
        ctx.d.set_fullscreen(wid, True)
        t0 = time.monotonic()
        s, _ = ctx.wait_status(lambda s: not s["visible"], 2.0)
        took = time.monotonic() - t0
        res.expect(bool(s) and not s["visible"],
                   f"hidden over the fullscreen window (after {took * 1000:.0f} ms)"
                   + ("" if "FULLSCREEN" in ctx.d.states(wid) else "; the WM did not make it fullscreen"))
        time.sleep(0.3)
        ctx.shot(res, "fullscreen", "Fullscreen", None)
    finally:
        ctx.d.set_fullscreen(wid, False)
    s, took = ctx.wait_status(lambda s: s["visible"] and bool(s.get("target")) and s["target"]["id"] == wid, 2.0)
    res.expect(took is not None, "back on the window afterwards"
               + (f" (after {took * 1000:.0f} ms)" if took is not None else ""))
    if s and s.get("target"):
        time.sleep(0.2)
        ctx.shot(res, "after", "After leaving fullscreen", target_strip(s))


def c7(ctx: Context, res: Check) -> None:
    if not ctx.has_player:
        raise Skip("no music player control (--player)")
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s and s.get("target")), "a window is decorated"):
        return
    window_title = s["target"]["title"]
    seconds = float(ctx.config_value("song_title_seconds", "6"))
    ctx.pause(False)
    # Start from the window title, so the song seen next is the new one.
    ctx.wait_status(lambda s: not s["text_is_song"], seconds + 4, 0.1)
    changed, reply = ctx.next_track()
    if not res.expect(changed, f"the player changed track ({reply})"):
        return
    t0 = time.monotonic()
    time.sleep(0.2)
    pos = ctx.track_position()
    expected = f"Track {pos + 1}" if pos is not None else "wjtest"
    res.note(f"the player is now on track {pos + 1 if pos is not None else '?'}")
    s, took = ctx.wait_status(lambda s: s["visible"] and s["text_is_song"] and expected in s["text"], 4.0, 0.05)
    if not res.expect(took is not None, "the song shows after the track change"
                      + (f" ({took:.1f} s): '{s['text']}'" if took is not None else
                         f"; text: '{(s or {}).get('text')}', now playing: '{(s or {}).get('now_playing')}'")):
        return
    time.sleep(1.2)  # past the transition
    ctx.shot(res, "song", "Song title", target_strip(s))
    s, _ = ctx.wait_status(lambda s: not s["text_is_song"] and s["text"] == window_title, seconds + 6, 0.05)
    shown = time.monotonic() - t0 - took
    back = bool(s) and not s["text_is_song"] and s["text"] == window_title
    res.expect(back and seconds - 1.0 <= shown <= seconds + 3.0,
               f"then the window title again after {shown:.1f} s (configured: {seconds:g} s)")
    if back:
        time.sleep(1.0)  # past the transition
        ctx.shot(res, "window", "Window title again", target_strip(s))


def c9(ctx: Context, res: Check) -> None:
    ctx.d.park_pointer()
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(s), "CaptionFX answers --status"):
        return
    if MAC:  # no title bar effect: the widget is what draws
        with ctx.settings({"widget": {"enabled": True, "dock": "none", "width": 360, "height": 48}}):
            widget_visible(ctx)
            res.note("macOS: measured with the desktop widget (no title bar effect there)")
            c9_measure(ctx, res, s)
        return
    c9_measure(ctx, res, s)


def c9_measure(ctx: Context, res: Check, s: dict) -> None:
    pid = s["pid"]
    seconds = ctx.args.c9_seconds
    log_start = os.path.getsize(ctx.args.log) if ctx.args.log and os.path.exists(ctx.args.log) else None
    shell = proc.compositor_pid()
    shell0 = proc.cpu_seconds(shell) if shell else 0.0
    cpu0, t0 = proc.cpu_seconds(pid), time.monotonic()
    rss, fps = [proc.rss_mb(pid)], []
    while time.monotonic() - t0 < seconds:
        time.sleep(min(5.0, seconds / 6))
        st = ctx.status()
        if st:
            # The title bar's frames; where there is none (macOS), every display's.
            fps.append(st["fps"] if not MAC else sum(d.get("fps", 0) for d in st.get("displays") or []))
        rss.append(proc.rss_mb(pid))
    elapsed = time.monotonic() - t0
    cpu = proc.cpu_seconds(pid) - cpu0
    shell_on = (proc.cpu_seconds(shell) - shell0) / elapsed if shell else 0.0
    mean_fps = sum(fps) / len(fps) if fps else 0.0
    frames = mean_fps * elapsed
    res.note(f"{elapsed:.0f} s: {mean_fps:.1f} fps, CPU {cpu / elapsed:.0%} of one core, "
             f"memory {rss[0]:.0f} → {rss[-1]:.0f} MB")
    if res.expect(frames > 0, "frames were drawn"):
        per_frame = cpu * 1000 / frames
        res.expect(per_frame <= ctx.args.c9_budget_ms,
                   f"CPU per frame {per_frame:.1f} ms (budget {ctx.args.c9_budget_ms:g} ms for this target)")
    if not shell and WINDOWS:
        res.note("the Desktop Window Manager's CPU is not readable here (dwm.exe runs as a system account)")
    if shell:
        # The compositor's extra work for CaptionFX: its CPU with the effect showing, minus
        # with the effect off (same windows, same music).
        with ctx.effect_off(settle=1.0):
            shell_off = proc.cpu_share(shell, min(10.0, max(3.0, seconds / 3)))
        extra = (shell_on - shell_off) * 100
        name = proc.name(shell) or "the compositor"
        res.expect(extra <= ctx.args.c9_shell_budget,
                   f"{name}: {shell_on:.0%} of a core with CaptionFX, {shell_off:.0%} without "
                   f"(+{extra:.0f} points; budget {ctx.args.c9_shell_budget:g})")
    growth = rss[-1] - min(rss[: max(2, len(rss) // 3)])
    res.expect(growth <= max(8.0, 0.05 * rss[0]), f"memory stable (grew {growth:+.1f} MB)")
    if log_start is not None:
        with open(ctx.args.log, encoding="utf-8", errors="replace") as f:
            f.seek(log_start)
            new = f.read()
        errors = [line for line in new.splitlines()
                  if line.startswith("captionfx:") and re.search(r"error|fail|cannot|crash", line, re.I)]
        res.expect(not errors, "no errors logged" + (f": {errors[:3]}" if errors else ""))
    else:
        res.note("no log file (--log, or wjtest's app log); the 'no errors logged' part is not checked")


def c8(ctx: Context, res: Check) -> None:
    if not ctx.args.install:
        raise Skip("no install command given (--install)")
    s = ctx.status()
    if not res.expect(bool(s), "CaptionFX answers --status before installing"):
        return
    old_pid = s["pid"]
    old_args = proc.args(old_pid)
    log = os.path.join(ctx.out, "logs/install.log")
    with open(log, "w") as f:
        r = subprocess.run(ctx.args.install, shell=True, stdout=f, stderr=subprocess.STDOUT, timeout=900)
    res.file("Install log", log)
    if not res.expect(r.returncode == 0, f"the install script succeeded (exit {r.returncode})"):
        return
    s, took = ctx.wait_status(lambda s: s["pid"] != old_pid, 20, 0.1)
    if not res.expect(took is not None, f"a new process answers (pid {old_pid} → {(s or {}).get('pid')})"):
        return
    new_pid = s["pid"]
    res.expect(not proc.alive(old_pid), "the old process is gone")
    new_args = proc.args(new_pid)
    res.expect(new_args == old_args, "with the same options: " + " ".join(new_args))
    if MAC:  # nothing to decorate: it answers, that's all
        return
    ctx.focus(ctx.windows[0], 5)
    s, took = ctx.wait_status(lambda s: s["visible"], 5)
    res.expect(took is not None, "and it decorates the focused window again")


def c10(ctx: Context, res: Check) -> None:
    try:
        c10_quit(ctx, res)
    finally:
        # --restart: CaptionFX again whatever happened above, or the next --repeat run (or a
        # watcher) finds none.
        if ctx.args.restart and not (ctx.status() or {}).get("pid"):
            wjapp.start()                     # as wjtest starts it, logging as before
            res.note("restarted CaptionFX afterwards (--restart)")


def c10_quit(ctx: Context, res: Check) -> None:
    s = ctx.status()
    if not res.expect(bool(s), "CaptionFX answers --status"):
        return
    pid = s["pid"]
    t0 = time.monotonic()
    r = subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, "--quit"],
                       capture_output=True, text=True, timeout=15)
    while proc.alive(pid) and time.monotonic() - t0 < 5:
        time.sleep(0.02)
    took = time.monotonic() - t0
    gone = not proc.alive(pid)
    res.expect(r.returncode == 0, f"captionfx --quit: exit {r.returncode} ({r.stderr.strip()})")
    res.expect(gone and took <= 1.0, f"the process ended after {took:.2f} s (limit 1 s)")
    try:
        with open(ctx.args.config, encoding="utf-8") as f:
            text = f.read()
        res.expect("[general]" in text and "[effect]" in text, "the settings file is intact")
    except OSError as e:
        res.expect(False, f"the settings file is readable ({e})")


# ---- C11: the network -----------------------------------------------------------------
#
# CaptionFX has no business on the network: no update checks, no telemetry, no lookups. Three
# views, best first:
# - wjtest's trace of which process made each connection (agent/net.py: bpftrace in a Linux
#   guest, also Windows, and sampled sockets in containers): from outside the session.
# - CaptionFX's own sockets, sampled all through the run (each copy of it: C8 and C10 start
#   new ones): anywhere (Windows, containers), but a socket open for less than a sample's
#   interval can slip through.
# - wjtest's watch of the whole machine's network from outside: what went on the wire and
#   whether it got an answer; the report's Network section.
# C11 fails on what either of the first two pins on CaptionFX. Loopback is fine (local IPC),
# except DNS: a lookup through 127.0.0.53 is network use.

def c11(ctx: Context, res: Check) -> None:
    sw = ctx.sockets
    took = sw.stop() if sw else 0.0
    if sw and took < 10:                                   # run on its own (--only C11): watch a while
        sw = proc.SocketWatch(sw.programs)
        sw.start()
        time.sleep(10)
        took = sw.stop()
    res.expect(sw is not None and not sw.error and sw.samples > 0,
               f"CaptionFX's sockets sampled: {sw.samples if sw else 0} times over {took:.0f} s, "
               f"{len(sw.processes) if sw else 0} process(es){f' ({sw.error})' if sw and sw.error else ''}")
    if sw:
        found = sorted(sw.seen.items(), key=lambda kv: kv[1])
        res.expect(not found, "CaptionFX opened no network sockets" if not found else
                   f"CaptionFX opened {len(found)} network socket(s): "
                   + "; ".join(f"{proc.describe(k)} at {t}" for k, t in found[:8]))
    act = ctx.net.since() if ctx.net else None
    ctx.network = act
    if act is None:
        res.note("the network: not watched here (a real computer)")
        return
    name = sw.programs[0] if sw else "captionfx"
    if net.traced(act):
        mine = net.involving(act, [name])
        res.expect(not mine, "traced: CaptionFX made no connections and no name lookups" if not mine else
                   f"traced: CaptionFX (or what it started) used the network {len(mine)} time(s): "
                   + "; ".join(f"{', '.join(u['processes'])} {u['what']} {u['host']} {u['proto']}/{u['port']} ({u['state']})"
                               for u in mine[:8]))
    else:
        res.note("not traced (" + ((act.get("procs") or {}).get("error") or "no process trace here")
                 + "): the socket sampling above decides")
    flows = net.destinations(act)
    blocked = act.get("network") is False
    res.note(f"the network ({'blocked' if blocked else 'allowed'}) during the checks: {len(flows)} destination(s), "
             f"{len(net.lookups(act))} DNS lookup(s), every process but the system's own (see Network below)")
    for f in flows[:10]:
        name = f"{f['name']} ({f['addr']})" if f.get("name") else f["addr"]
        res.note(f"{name} {f['proto']}/{f.get('port')}: {f['out_packets']} out, {f['in_packets']} in, {f['state']}")


def widget_visible(ctx: Context, timeout: float = 5):
    """(status, the widget's display) once it shows, else (last status, None)."""
    s, took = ctx.wait_status(lambda s: bool((ctx.display(s, "widget") or {}).get("visible")), timeout, 0.1)
    return s, ctx.display(s, "widget") if took is not None else None


def c12(ctx: Context, res: Check) -> None:
    ctx.d.park_pointer()
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(ctx.display(s, "widget")), "--status lists the desktop widget"):
        return
    ctx.pause(False)
    # Floating, at the bottom right where the test windows aren't.
    screen = ctx.d.screenshot()
    x, y = max(0, screen.width - 420), max(0, screen.height - 140)
    with ctx.settings({"widget": {"enabled": True, "dock": "none", "x": x, "y": y, "width": 360, "height": 48,
                                  "show_song": True, "background": "panel"}}):
        s, w = widget_visible(ctx)
        if not res.expect(w is not None, "the widget shows when switched on"
                          + ("" if w else f" ({(ctx.display(s, 'widget') or {}).get('reason') or 'not visible'})")):
            return
        rect = Rect.of(w["rect"])
        res.note(f"at {rect.w}x{rect.h}+{rect.x}+{rect.y}")
        res.expect(rect.w > 0 and rect.h > 0, "it has a size")
        title = ctx.display(s, "titlebar") or {}
        if not MAC:
            res.expect(bool(title.get("visible")), "the title bar is decorated at the same time")
        time.sleep(1.5)
        w = ctx.display(ctx.status(), "widget") or {}
        res.expect(w.get("fps", 0) > 1, f"it draws ({w.get('fps', 0)} fps)")
        if not w.get("positioned", True):
            # Its pixels are wherever the compositor put it: status only.
            res.note(f"its pixels aren't checked: {w.get('reason') or 'not where it asked to be'}")
            if (ctx.status() or {}).get("now_playing"):
                res.expect(bool(w.get("text")), f"it shows the song: '{w.get('text', '')}'")
            return
        playing = ctx.frames(rect, 8, 0.12)
        res.shot("The widget, music playing", playing[0], "C12-playing")
        with ctx.effect_off():
            bare = ctx.d.screenshot(rect)
        res.shot("Switched off", bare, "C12-off")
        vs_bare = min(changed_fraction(f, bare) for f in playing)
        res.expect(vs_bare > 0.05, f"it draws over the desktop ({vs_bare:.0%} of pixels differ from it switched off)")
        motion = sum(diff(a, b) for a, b in zip(playing, playing[1:])) / (len(playing) - 1)
        res.expect(motion > 0.3, f"it changes over time (mean frame difference {motion:.2f})")
        if ctx.has_player:
            s = ctx.status() or {}
            if s.get("now_playing"):
                _, took = ctx.wait_status(lambda s: bool((ctx.display(s, "widget") or {}).get("text")), 3)
                res.expect(took is not None, f"it shows the song: '{(ctx.display(ctx.status(), 'widget') or {}).get('text', '')}'")
        if ctx.has_player and not ctx.has_sound:
            res.note("no sound device here (a macOS VM): the music is silent, so pausing it changes nothing to check")
        elif ctx.has_player:
            ctx.pause(True)
            # The widget shows the song only while it plays: once the player reports it
            # paused (MPRIS is polled each second) and the title picker's dropout has passed,
            # the title fades out. Measured after that fade, as the analyser has decayed too.
            _, gone = ctx.wait_status(lambda s: not (ctx.display(s, "widget") or {}).get("text"), 6, 0.1)
            if gone is None:
                res.note("the song stayed on the widget while paused")
            time.sleep(1.5)
            paused = ctx.frames(rect, 8, 0.12)
            ctx.pause(False)
            res.shot("The widget, music paused", paused[0], "C12-paused")
            calm = sum(diff(a, b) for a, b in zip(paused, paused[1:])) / (len(paused) - 1)
            res.expect(calm < motion * 0.7, f"calmer while the music is paused (frame difference {calm:.2f} vs {motion:.2f})")
        # Both displays at once: CPU per frame drawn, all displays together.
        pid = s.get("pid") if s else None
        if pid:
            cpu0, t0, frames = proc.cpu_seconds(pid), time.monotonic(), 0.0
            time.sleep(10)
            st = ctx.status() or {}
            elapsed = time.monotonic() - t0
            cpu = proc.cpu_seconds(pid) - cpu0
            frames = sum(d.get("fps", 0) for d in st.get("displays") or []) * elapsed
            if frames > 0:
                per_frame = cpu * 1000 / frames
                res.expect(per_frame <= ctx.args.c9_budget_ms,
                           f"title bar and widget together: CPU {cpu / elapsed:.0%} of a core, {per_frame:.1f} ms per "
                           f"frame (budget {ctx.args.c9_budget_ms:g} ms)")
        # Hidden while a fullscreen window is active on its screen (X11: CaptionFX reads the
        # active window's state; Windows: the foreground window covering its monitor;
        # elsewhere it can't, and the widget stays).
        if ctx.d.name == "x11" or WINDOWS:
            ctx.d.set_fullscreen(wid, True)
            # Active, too: a window that pops up meanwhile (Ubuntu's upgrade notice) takes the
            # focus, and then rightly the widget stays.
            time.sleep(0.3)
            ctx.d.activate(wid)
            last, hid = ctx.wait_status(lambda s: not (ctx.display(s, "widget") or {}).get("visible"), 3)
            if hid is None and not WINDOWS:  # what CaptionFX would have seen
                active = subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], capture_output=True, text=True).stdout
                aid = active.split()[-1] if active.split() else ""
                state = subprocess.run(["xprop", "-id", aid, "WM_NAME", "_NET_WM_STATE"], capture_output=True,
                                       text=True).stdout if aid.startswith("0x") else ""
                res.note(f"test window {hex(wid)}, states {sorted(ctx.d.states(wid))}; {active.strip()}; "
                         f"{' '.join(state.split())}; widget: {(ctx.display(last, 'widget') or {}).get('reason')!r}")
                res.shot("Fullscreen, widget not hidden", ctx.d.screenshot(), "C12-fullscreen")
            ctx.d.set_fullscreen(wid, False)
            res.expect(hid is not None, "hidden while a fullscreen window is active"
                       + (f" (after {hid * 1000:.0f} ms)" if hid is not None else ""))
            _, back = widget_visible(ctx, 3)
            res.expect(back is not None, "back afterwards")
    _, gone = ctx.wait_status(lambda s: not (ctx.display(s, "widget") or {}).get("visible"), 3)
    res.expect(gone is not None, "gone again when switched off")


def c13(ctx: Context, res: Check) -> None:
    ctx.d.park_pointer()
    wid, s = ctx.focus(ctx.main_window)
    if not res.expect(bool(ctx.display(s, "widget")), "--status lists the desktop widget"):
        return
    if not (ctx.display(s, "widget") or {}).get("positioned", True):
        raise Skip("docking needs a window system that lets CaptionFX place its window (not Wayland)")
    screen = ctx.d.screenshot()
    frame0 = ctx.d.frame_rect(wid) if wid and hasattr(ctx.d, "frame_rect") else None
    try:
        for dock in ("top", "bottom"):
            with ctx.settings({"widget": {"enabled": True, "dock": dock, "height": 40, "reserve_space": True}}):
                _, took = ctx.wait_status(lambda s: (ctx.display(s, "widget") or {}).get("docked")
                                          and (ctx.display(s, "widget") or {}).get("visible"), 5, 0.1)
                w = ctx.display(ctx.status(), "widget") or {}
                if not res.expect(took is not None, f"docked at the {dock}"
                                  + ("" if took is not None else f" ({w.get('reason') or 'not visible'})")):
                    continue
                time.sleep(0.5)
                w = ctx.display(ctx.status(), "widget") or {}
                rect = Rect.of(w["rect"])
                res.shot(f"Docked at the {dock}", ctx.d.screenshot(Rect(0, max(0, rect.y - 20), screen.width,
                                                                          min(screen.height, rect.h + 40))),
                         f"C13-{dock}")
                res.expect(rect.w >= screen.width * 0.9 or rect.x > 0,
                           f"across the screen: {rect.w}x{rect.h}+{rect.x}+{rect.y} on a {screen.width}x{screen.height} screen")
                near = rect.y <= screen.height * 0.1 if dock == "top" else (rect.y + rect.h) >= screen.height * 0.9
                res.expect(near, f"at the {dock} edge (y {rect.y}..{(rect.y + rect.h)})")
                if not w.get("reserved"):
                    why = "macOS has no way to reserve screen space" if MAC else s.get("overlay", "?")
                    res.note(f"its strip is not reserved here ({why}): maximized windows may go under it")
                    continue
                res.note("its strip is reserved")
                if not wid or not maximize(ctx, wid, True):
                    res.note("no way to maximize a window here: the reserved strip is not checked against one")
                    continue
                time.sleep(1.0)
                f = ctx.d.frame_rect(wid)
                maximize(ctx, wid, False)
                time.sleep(0.5)
                clear = f.y >= (rect.y + rect.h) - 1 if dock == "top" else (f.y + f.h) <= rect.y + 1
                res.expect(clear, f"a maximized window stays clear of it (window {f.w}x{f.h}+{f.x}+{f.y})")
        _, gone = ctx.wait_status(lambda s: not (ctx.display(s, "widget") or {}).get("visible"), 3)
        res.expect(gone is not None, "gone when switched off")
        if wid and maximize(ctx, wid, True):
            time.sleep(1.0)
            f = ctx.d.frame_rect(wid)
            maximize(ctx, wid, False)
            res.note(f"maximized again without it: {f.w}x{f.h}+{f.x}+{f.y}")
    finally:
        # Putting the test window back is tidying up, not the check: a window manager that
        # doesn't answer (xdotool --sync waiting on Mutter) is noted, not an error.
        try:
            if wid:
                maximize(ctx, wid, False)
            if frame0:
                ctx.d.move(wid, frame0.x, frame0.y)
                ctx.d.resize(wid, frame0.w, frame0.h)
        except subprocess.TimeoutExpired as e:
            res.note(f"the test window wasn't put back ({' '.join(map(str, e.cmd))} timed out)")


def c14(ctx: Context, res: Check) -> None:
    s = ctx.status()
    tray = ctx.display(s, "tray")
    if not res.expect(tray is not None, "--status lists the tray icon"):
        return
    if tray.get("reason") and tray["reason"] != "switched off":
        raise Skip(f"no tray icon here: {tray['reason']}")
    with ctx.settings({"tray": {"animate": True, "fps": 10}}):
        _, took = ctx.wait_status(lambda s: bool((ctx.display(s, "tray") or {}).get("visible")), 5, 0.1)
        t = ctx.display(ctx.status(), "tray") or {}
        if not res.expect(took is not None, "it animates when switched on"
                          + ("" if took is not None else f" ({t.get('reason') or 'not drawing'})")):
            return
        time.sleep(2.5)  # a full second of frames to count
        t = ctx.display(ctx.status(), "tray") or {}
        fps = t.get("fps", 0)
        res.expect(0 < fps <= 11, f"at {fps} fps (limit 10)")
        r = t.get("rect") or {}
        res.note(f"icon drawn at {r.get('w')}x{r.get('h')} px")
    _, idle = ctx.wait_status(lambda s: not (ctx.display(s, "tray") or {}).get("visible"), 3)
    res.expect(idle is not None, "back to the plain icon when switched off")


SETTINGS_TITLE = "CaptionFX Settings"
# The Displays tab's pages: (page, config table, the key that switches the display on).
DISPLAY_PAGES = [("titlebar", "titlebar", "enabled"), ("widget", "widget", "enabled"), ("tray", "tray", "animate")]


def open_settings(ctx: Context, page: str) -> Optional[dict]:
    """Opens the settings window on page (--settings=PAGE reaches the running copy); its
    --status description once it shows that page, else None."""
    subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, f"--settings={page}"],
                   capture_output=True, timeout=10)
    s, took = ctx.wait_status(lambda s: (s.get("settings_window") or {}).get("page") == page, 5, 0.1)
    return (s or {}).get("settings_window") if took is not None else None


def settings_shot(ctx: Context, res: Check, name: str, label: str, w: dict) -> None:
    """The settings window: where the window system says it is (Wayland), else --status's rect."""
    wid = ctx.d.find_window(SETTINGS_TITLE)
    try:
        region = ctx.d.client_rect(wid) if wid else None
    except Exception:  # noqa: BLE001 - a driver without the window's rect
        region = None
    if region is None or region.w <= 0:
        r = w.get("rect") or {}
        region = Rect(r.get("x", 0), r.get("y", 0), r.get("w", 0), r.get("h", 0))
    ctx.shot(res, name, label, region, pad=0)


def c15(ctx: Context, res: Check) -> None:
    # A build that doesn't report "settings_window" in --status: nothing to check.
    if "settings_window" not in (ctx.status() or {}):
        raise Skip("this CaptionFX doesn't describe its settings window")
    try:
        for page, table, key in DISPLAY_PAGES:
            if MAC and page == "titlebar":
                res.note("macOS: no Title bar page (no title bar effect there)")
                continue
            w = open_settings(ctx, f"displays/{page}")
            if not res.expect(w is not None, f"--settings=displays/{page} opens that page"):
                continue
            ctx.d.park_pointer()
            time.sleep(0.5)  # drawn
            settings_shot(ctx, res, page, f"Displays: {page}", w)
            r = w.get("rect") or {}
            res.expect(bool(w.get("fits")), f"{page}: the page fits the window ({r.get('w')}x{r.get('h')}), "
                                            "no scroll bars")
            if page == "titlebar":
                continue  # its options live on other tabs: nothing to grey out
            # Its options follow its switch: greyed out while off, usable while on.
            for on in (False, True):
                with ctx.settings({table: {key: on}}):
                    _, took = ctx.wait_status(
                        lambda s: (s.get("settings_window") or {}).get("options_enabled") is on, 5, 0.1)
                    res.expect(took is not None, f"{page}: options {'usable' if on else 'greyed out'} "
                                                 f"while {table}.{key} = {str(on).lower()}")
                    if page == "widget" and not on:
                        w = (ctx.status() or {}).get("settings_window") or w
                        settings_shot(ctx, res, f"{page}-off", f"Displays: {page}, switched off", w)
        # A page that doesn't exist is refused; the window stays on the last one.
        subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, "--settings=displays/nonsense"],
                       capture_output=True, timeout=10)
        time.sleep(0.5)
        w = (ctx.status() or {}).get("settings_window") or {}
        res.expect(w.get("page") == "displays/tray", f"an unknown page changes nothing (on {w.get('page')!r})")
    finally:
        subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, "--settings=close"],
                       capture_output=True, timeout=10)
        _, closed = ctx.wait_status(lambda s: s.get("settings_window") is None, 5, 0.1)
        res.expect(closed is not None, "--settings=close closes it again")


# ---- C16-C19: the desktop widget's harder cases, and recovering from restarts -----------

def widget_place(ctx: Context) -> tuple[int, int]:
    """A floating widget's spot: the bottom right, where the test windows aren't."""
    screen = ctx.d.screenshot()
    return max(0, screen.width - 420), max(0, screen.height - 140)


def widget_setting(ctx: Context, key: str) -> Optional[str]:
    """[widget] key as the config file has it now (CaptionFX saves moves there)."""
    try:
        with open(ctx.args.config, encoding="utf-8") as f:
            text = f.read()
    except OSError:
        return None
    m = re.search(r"^\[widget\][ \t]*$(.*?)(?=^\[|\Z)", text, re.M | re.S)
    v = re.search(rf"^\s*{re.escape(key)}\s*=\s*([^#\n]+)", m.group(1), re.M) if m else None
    return v.group(1).strip().strip('"') if v else None


def widget_at(ctx: Context, s: Optional[dict], fallback: Rect) -> Rect:
    """The widget's rect in a status (device px), or fallback when it has none."""
    r = (ctx.display(s, "widget") or {}).get("rect")
    return Rect.of(r) if r else fallback


def decorated(s: Optional[dict], wid: int) -> bool:
    return bool(s and s.get("visible") and s.get("target") and s["target"].get("id") == wid)


def c16(ctx: Context, res: Check) -> None:
    """With "hide while silent", the widget goes and comes back with the music: coming back
    must not take keyboard focus from the decorated window (Wayland gives new windows focus)."""
    if MAC:
        raise Skip("no title bar effect on macOS: nothing to keep focus from")
    if not ctx.has_player:
        raise Skip("no music player to pause")
    ctx.d.park_pointer()
    x, y = widget_place(ctx)
    ctx.pause(False)
    with ctx.settings({"general": {"hide_when_silent": True},
                       "widget": {"enabled": True, "dock": "none", "x": x, "y": y, "width": 360, "height": 48}}):
        if not res.expect(widget_visible(ctx, 8)[1] is not None, "the widget shows while the music plays"):
            return
        # Its first showing may take focus where the window system lets it (an own window on
        # Wayland without layer-shell or the shell's help): this check is about coming back.
        wid, s = ctx.focus(ctx.main_window, 5)
        if not res.expect(decorated(s, wid), "the main window is focused and decorated"):
            return
        for round_ in (1, 2):
            ctx.pause(True)
            _, gone = ctx.wait_status(lambda s: not (ctx.display(s, "widget") or {}).get("visible"), 8, 0.1)
            if not res.expect(gone is not None, f"round {round_}: it goes away while the music is paused"):
                break
            ctx.pause(False)
            s, w = widget_visible(ctx, 8)
            if not res.expect(w is not None, f"round {round_}: it comes back when the music plays"):
                break
            time.sleep(1.0)  # a focus change takes a moment to show
            s = ctx.status() or {}
            res.expect(decorated(s, wid), f"round {round_}: the main window kept focus and its title bar "
                                          f"(focused: {s.get('focused_app')!r})")
    ctx.pause(False)


def audio_server_restart(res: Check) -> Optional[str]:
    """Restarts the session's audio server; what was restarted, or None (with a note) where it can't."""
    if WINDOWS or MAC:
        res.note("the audio server is not restarted here (it needs administrator rights)")
        return None
    def run(*cmd, timeout=15):
        return subprocess.run(list(cmd), capture_output=True, text=True, timeout=timeout)
    try:
        if run("systemctl", "--user", "is-active", "--quiet", "pipewire-pulse.service").returncode == 0:
            r = run("systemctl", "--user", "restart", "pipewire.service", "pipewire-pulse.service", "wireplumber.service",
                    timeout=30)
            return "PipeWire (systemctl --user restart)" if r.returncode == 0 else None
        pids = proc.pids("pulseaudio")
        if pids:
            # The container's daemon: started again exactly as the session started it.
            with open(f"/proc/{pids[0]}/cmdline", "rb") as f:
                argv = [a.decode() for a in f.read().split(b"\0") if a]
            sink = run("pactl", "get-default-sink").stdout.strip()
            run("pulseaudio", "-k")
            t0 = time.monotonic()
            while proc.alive(pids[0]) and time.monotonic() - t0 < 5:
                time.sleep(0.1)
            if run(*argv).returncode != 0:
                return None
            for _ in range(50):
                if run("pactl", "info").returncode == 0:
                    break
                time.sleep(0.1)
            if sink:
                run("pactl", "set-default-sink", sink)
            return "PulseAudio (pulseaudio -k, started again)"
    except (OSError, subprocess.TimeoutExpired) as e:
        res.note(f"the audio server could not be restarted: {e}")
        return None
    res.note("no PipeWire or PulseAudio server of this session found to restart")
    return None


def player_argv(ctx: Context) -> Optional[list[str]]:
    """The session's mpv command line (to start it again the same way), or None."""
    if WINDOWS or MAC or not ctx.args.player.startswith("mpv:"):
        return None
    for pid in proc.pids("mpv"):
        try:
            with open(f"/proc/{pid}/cmdline", "rb") as f:
                argv = [a.decode() for a in f.read().split(b"\0") if a]
        except OSError:
            continue
        if any(a.startswith("--input-ipc-server") for a in argv):
            return argv
    return None


def restore_player(ctx: Context, res: Check, argv: Optional[list[str]]) -> None:
    """The music again after the audio server's restart, for the checks (and --repeat runs)
    after this one: the player reconnected (ao-reload), or started again as the session did."""
    if not ctx.has_player or ctx.args.player.startswith("tcp:"):
        return
    ctx.mpv("ao-reload")
    if ctx.mpv("get_property", "pause") is None and argv:
        for pid in proc.pids("mpv"):  # there but not answering
            with contextlib.suppress(OSError):
                os.kill(pid, 15)
        sock = ctx.args.player[4:]
        with contextlib.suppress(OSError):
            os.remove(sock)
        log = open(os.path.join(ctx.out, "logs", "mpv-restarted.log"), "ab")
        # Not this script's child: one that quits would stay a zombie here (kill -0 and /proc see it).
        if os.fork() == 0:
            try:
                subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                                 start_new_session=True)
            finally:
                os._exit(0)
        os.wait()
        log.close()
        t0 = time.monotonic()
        while time.monotonic() - t0 < 5 and ctx.mpv("get_property", "pause") is None:
            time.sleep(0.1)
        res.note("the music player did not survive the audio server's restart: started again")
    if not res.expect(ctx.mpv("get_property", "pause") is not None, "the music player answers again"):
        return
    ctx.pause(False)
    _, took = ctx.wait_status(lambda s: not (s.get("mood") or {}).get("excite", 0) == 0, 8, 0.25)
    res.note("music is heard again" if took is not None else "no music heard after the restart")


def gnome_extension(on: bool) -> bool:
    """Enables or disables CaptionFX's GNOME Shell extension through the shell."""
    method = "EnableExtension" if on else "DisableExtension"
    try:
        r = subprocess.run(["gdbus", "call", "--session", "--dest", "org.gnome.Shell.Extensions", "--object-path",
                            "/org/gnome/Shell/Extensions", "--method", f"org.gnome.Shell.Extensions.{method}",
                            "captionfx@wheresjames.com"], capture_output=True, text=True, timeout=10)
        return r.returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def c17(ctx: Context, res: Check) -> None:
    """CaptionFX keeps working when what it depends on restarts: the audio server, and on
    GNOME its Shell extension; and with an extension too old to draw the widget it falls back
    to its own window."""
    s = ctx.status()
    if not res.expect(bool(s), "CaptionFX answers --status"):
        return
    res.note(f"audio before: {s.get('audio')}")
    # ---- the audio server
    player = player_argv(ctx)
    what = audio_server_restart(res)
    if what:
        res.note(f"restarted {what}")
        # pipewire-pulse (1.0, Ubuntu 24.04) at times answers no client for 30 s after a restart,
        # and then names no output for a moment: CaptionFX captures once it does.
        s, took = ctx.wait_status(lambda s: str(s.get("audio", "")).startswith("capturing"), 60, 0.25)
        res.expect(took is not None, f"audio capture resumes ({(s or {}).get('audio')!r}"
                                     + (f", after {took:.1f} s)" if took is not None else ")"))
        if took is not None and took > 10:
            res.note("the audio server was slow to answer after its restart")
        restore_player(ctx, res, player)
    # ---- GNOME: the Shell extension goes away and comes back
    overlay = str((s or ctx.status() or {}).get("overlay", ""))
    if not overlay.startswith("GNOME Shell"):
        res.note("the title bar overlay is not GNOME Shell's extension: not reloaded"
                 + (" (restarting KWin would end this session)" if overlay.startswith("KWin") else ""))
        return
    wid, _ = ctx.focus(ctx.main_window, 5)
    if not gnome_extension(False):
        res.note("could not disable the extension (gdbus): not reloaded")
        return
    try:
        _, took = ctx.wait_status(lambda s: "not connected" in str(s.get("overlay", "")), 8, 0.2)
        res.expect(took is not None, "CaptionFX notices the extension is gone")
    finally:
        gnome_extension(True)
    wid, s = ctx.focus(ctx.main_window, 10)
    s, took = ctx.wait_status(lambda s: decorated(s, wid), 15, 0.25)
    res.expect(took is not None, "it decorates the window again once the extension is back")
    # ---- an extension that cannot draw the widget (an older one, until the next login)
    if not ctx.args.restart:
        res.note("the fallback for an older extension needs --restart (CaptionFX started again): not checked")
        return
    pid = (s or {}).get("pid")
    subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, "--quit"], capture_output=True, timeout=15)
    if pid:
        t0 = time.monotonic()
        while proc.alive(pid) and time.monotonic() - t0 < 5:
            time.sleep(0.05)
    os.environ["CAPTIONFX_SHELL_WIDGET"] = "0"  # what an older extension amounts to
    try:
        wjapp.start()
    finally:
        del os.environ["CAPTIONFX_SHELL_WIDGET"]
    try:
        if not res.expect(ctx.wait_status(lambda s: True, 15, 0.25)[1] is not None,
                          "CaptionFX started again, ignoring the extension's widget"):
            return
        x, y = widget_place(ctx)
        with ctx.settings({"widget": {"enabled": True, "dock": "none", "x": x, "y": y, "width": 360, "height": 48}}):
            s, w = widget_visible(ctx, 8)
            if res.expect(w is not None, "the widget shows as a window of its own"):
                res.expect(not w.get("positioned", True), "placed by the compositor, as a window (not the shell's actor)")
                time.sleep(1.5)
                res.expect(((ctx.display(ctx.status(), "widget") or {}).get("fps") or 0) > 1, "and it draws")
    finally:
        pid = (ctx.status() or {}).get("pid")
        subprocess.run([ctx.args.captionfx, "--config", ctx.args.config, "--quit"], capture_output=True, timeout=15)
        if pid:
            t0 = time.monotonic()
            while proc.alive(pid) and time.monotonic() - t0 < 5:
                time.sleep(0.05)
        wjapp.start()  # as before, for the checks after this one
        ctx.wait_status(lambda s: True, 15, 0.25)


def c18(ctx: Context, res: Check) -> None:
    """The floating widget moved and resized with the mouse: it follows, and the new place is
    saved. (Its right-click menu is not checked.)"""
    ctx.d.park_pointer()
    ctx.focus(ctx.main_window)
    x, y = widget_place(ctx)
    with ctx.settings({"widget": {"enabled": True, "dock": "none", "x": x, "y": y, "width": 360, "height": 48,
                                  "click_through": False}}):
        s, w = widget_visible(ctx, 8)
        if not res.expect(w is not None, "the widget shows"):
            return
        if not w.get("positioned", True):
            raise Skip(f"the compositor places it here: {w.get('reason') or 'not movable by CaptionFX'}")
        time.sleep(0.5)
        r0 = widget_at(ctx, ctx.status(), Rect.of(w["rect"]))
        res.note(f"at {r0.w}x{r0.h}+{r0.x}+{r0.y}")
        # Move: from its middle, up and to the left.
        dx, dy = -240, -120
        ctx.d.drag(r0.x + r0.w // 2, r0.y + r0.h // 2, dx, dy)
        ctx.d.park_pointer()
        _, took = ctx.wait_status(lambda s: abs(widget_at(ctx, s, r0).x
                                                - (r0.x + dx)) <= 8, 4, 0.1)
        r1 = widget_at(ctx, ctx.status(), r0)
        res.expect(took is not None, f"it moves with the mouse: now at {r1.x},{r1.y} (expected about {r0.x + dx},{r0.y + dy})")
        res.expect(abs(r1.y - (r0.y + dy)) <= 8, "both ways")
        t0 = time.monotonic()
        while time.monotonic() - t0 < 3 and widget_setting(ctx, "x") == str(x):
            time.sleep(0.1)
        sx, sy = widget_setting(ctx, "x"), widget_setting(ctx, "y")
        res.expect(sx is not None and sy is not None and abs(int(sx) - (x + dx)) <= 8 and abs(int(sy) - (y + dy)) <= 8,
                   f"the new place is saved (x = {sx}, y = {sy})")
        # Resize: from the bottom right corner, out and down.
        gw, gh = 80, 24
        ctx.d.drag(r1.x + r1.w - 3, r1.y + r1.h - 3, gw, gh)
        ctx.d.park_pointer()
        _, took = ctx.wait_status(lambda s: abs(widget_at(ctx, s, r1).w
                                                - (r1.w + gw)) <= 8, 4, 0.1)
        r2 = widget_at(ctx, ctx.status(), r1)
        res.expect(took is not None and abs(r2.h - (r1.h + gh)) <= 8,
                   f"it resizes from its corner: now {r2.w}x{r2.h} (expected about {r1.w + gw}x{r1.h + gh})")
        res.expect(abs(r2.x - r1.x) <= 4 and abs(r2.y - r1.y) <= 4, "its corner stays put")
        t0 = time.monotonic()
        while time.monotonic() - t0 < 3 and widget_setting(ctx, "width") == "360":
            time.sleep(0.1)
        sw = widget_setting(ctx, "width")
        res.expect(sw is not None and abs(int(sw) - (360 + gw)) <= 8, f"the new size is saved (width = {sw})")
        res.note("its right-click menu is not checked")


def c19(ctx: Context, res: Check) -> None:
    """A floating widget (hide_fullscreen on, the default) stays out of the way of a fullscreen
    window, and is back when it leaves fullscreen."""
    if MAC:
        raise Skip("no test windows on macOS to make fullscreen")
    ctx.d.park_pointer()
    x, y = widget_place(ctx)
    with ctx.settings({"widget": {"enabled": True, "dock": "none", "x": x, "y": y, "width": 360, "height": 48,
                                  "hide_fullscreen": True, "always_on_top": True}}):
        s, w = widget_visible(ctx, 8)
        if not res.expect(w is not None, "the widget shows"):
            return
        wid, _ = ctx.focus(ctx.main_window, 5)
        rect = Rect.of(w["rect"])
        try:
            ctx.d.set_fullscreen(wid, True)
            time.sleep(1.5)
            if "FULLSCREEN" not in ctx.d.states(wid):
                raise Skip("the window manager did not make the test window fullscreen")
            over = ctx.d.screenshot(rect)
            res.shot("Fullscreen window, widget on", over, "C19-fullscreen")
            # The same spot with the widget switched off: only the fullscreen window.
            ctx.write_config(toml_set(open(ctx.args.config, encoding="utf-8").read(), "widget", "enabled", False))
            time.sleep(1.2)
            bare = ctx.d.screenshot(rect)
            changed = changed_fraction(over, bare)
            res.expect(changed < 0.03, f"hidden over the fullscreen window ({changed:.0%} of its spot differs "
                                       "from the widget switched off)")
            ctx.write_config(toml_set(open(ctx.args.config, encoding="utf-8").read(), "widget", "enabled", True))
        finally:
            ctx.d.set_fullscreen(wid, False)
        time.sleep(1.5)
        s, w = widget_visible(ctx, 5)
        if res.expect(w is not None, "back when the window leaves fullscreen"):
            res.expect(changed_fraction(ctx.d.screenshot(rect), bare) > 0.05, "and drawn there again")


FUNCS = {"C1": c1, "C2": c2, "C3": c3, "C4": c4, "C5": c5, "C6": c6, "C7": c7, "C8": c8, "C9": c9, "C10": c10,
         "C11": c11, "C12": c12, "C13": c13, "C14": c14, "C15": c15, "C16": c16, "C17": c17, "C18": c18, "C19": c19}


# ---- the run ----------------------------------------------------------------------------

def open_test_windows(ctx: Context, wait: float) -> list:
    """The test windows, placed where the screen has room for them."""
    screen = ctx.d.screenshot()
    specs = []
    for kind, title, rect in TEST_WINDOWS:
        fits = rect and rect[0] + rect[2] <= screen.width and rect[1] + rect[3] <= screen.height
        specs.append({"kind": kind, "title": title, "rect": rect if fits else None,
                      "text": f"CaptionFX wjtest: {ctx.args.target}"})
    return testwindows.open(ctx.d, specs, timeout=wait)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--driver", default=os.environ.get("WJTEST_DRIVER", "x11"), choices=drivers.NAMES)
    p.add_argument("--target", default=os.environ.get("WJTEST_TARGET", "local"))
    p.add_argument("--out", required=True)
    p.add_argument("--captionfx", default="captionfx")
    p.add_argument("--config", required=True)
    p.add_argument("--player", default="",
                   help="the music player's control: mpv:<IPC socket> or tcp:<port> (default: the test "
                        "session's: its mpv's socket on Linux, " + WINDOWS_PLAYER + " on Windows)")
    p.add_argument("--log", default=wjapp.log(),
                   help="CaptionFX's output (C9 looks for errors; default: wjtest's app log)")
    p.add_argument("--install", default="", help="shell command that reinstalls CaptionFX (C8)")
    p.add_argument("--restart", action="store_true", help="start CaptionFX again after C10")
    p.add_argument("--c9-seconds", type=float, default=60)
    p.add_argument("--c9-budget-ms", type=float, default=8.0, help="CPU ms per frame allowed (C9)")
    p.add_argument("--c9-shell-budget", type=float, default=float(os.environ.get("WJTEST_C9_SHELL_BUDGET", 15)),
                   help="extra compositor CPU allowed, in percent of one core (C9)")
    p.add_argument("--only", default="", help="comma-separated check ids, e.g. C1,C4")
    p.add_argument("--wait", type=float, default=60, help="seconds to wait for CaptionFX and the test windows")
    args = p.parse_args()
    args.config = os.path.abspath(args.config)
    if not args.player:
        # The test session's player (wjtest/session/session.sh, wjtest/windows/session.ps1).
        mpv = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "wjtest-mpv.sock")
        args.player = WINDOWS_PLAYER if WINDOWS else "mpv:" + mpv if os.path.exists(mpv) else ""

    driver = drivers.get(args.driver)
    ctx = Context(args, driver)
    info = {"target": args.target, "run": os.path.basename(os.path.dirname(os.path.abspath(args.out))),
            "date": time.strftime("%Y-%m-%d %H:%M:%S %Z"), "platform": driver.describe()}
    print(f"checks: {args.target}: opening the test windows, waiting for CaptionFX", flush=True)
    wins = open_test_windows(ctx, args.wait)
    try:
        ctx.windows = [w.title for w in wins if w.wid]
        missing = [f"{w.title} ({w.error})" for w in wins if not w.wid]
        for w in wins:
            if w.wid and w.error:
                print(f"checks: {w.title}: {w.error}", flush=True)
        s, _ = ctx.wait_status(lambda s: True, args.wait, 0.5)
        if s:
            info["captionfx"] = f"{s['version']} (pid {s['pid']})"
            info["effect"] = f"{s['effect']}{' (fallback)' if s['fallback'] else ''}: " + s["effect_status"].replace("\n", "; ")
            info["overlay"] = s["overlay"]
            info["audio"] = s["audio"]

        selected = [c for c in ORDER if not args.only or c in args.only.upper().split(",")]
        # The network from outside (None on a real computer): C11's. Results marks each check's own.
        ctx.net = net.watch()
        if "C11" in selected:
            # From here to C11: CaptionFX's sockets.
            ctx.sockets = proc.SocketWatch(os.path.splitext(os.path.basename(args.captionfx))[0] or "captionfx")
            ctx.sockets.start()
        r = Results(args.out, info=info, total=len(selected))
        for cid in selected:
            with r.check(cid, CHECKS[cid]) as res:
                if s is None:
                    res.result = "ERROR"
                    res.note(f"CaptionFX did not answer --status within {args.wait:g} s")
                elif MAC and cid in MAC_SKIPS:
                    res.result = "SKIP"
                    res.note(MAC_SKIPS[cid])
                elif not ctx.windows and not MAC:
                    res.result = "ERROR"
                    res.note(f"no test windows ({', '.join(missing)})")
                else:
                    try:
                        FUNCS[cid](ctx, res)
                    finally:
                        if missing:
                            res.note(f"missing test windows: {', '.join(missing)}")
            print(f"  {cid:<4} {CHECKS[cid]:<30} {res.result}", flush=True)
            if s is not None and cid != "C10" and res.result != "SKIP":
                ctx.set_enabled(True)  # leave things as found, whatever happened
    finally:
        testwindows.close(wins)

    r.checks.sort(key=lambda c: list(CHECKS).index(c.id))       # the report in C1-C15 order
    r.write()
    failed = r.failed()
    print(f"checks: {args.target}: {len(r.checks) - len(failed)}/{len(r.checks)} without failures", flush=True)
    return r.exit_code()


if __name__ == "__main__":
    sys.exit(main())
