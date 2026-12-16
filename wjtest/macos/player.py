#!/usr/bin/env python3
"""CaptionFX's test music on macOS: plays the test tracks in a loop with afplay, controlled
like the Windows player through 127.0.0.1:47811 (one command per connection, one line back):
pause, play, next, pos (0-based track), state.

macOS VMs take no session hooks, so [deploy.macos] starts it (it stays running), and a
second start finds the port taken and leaves. Pausing stops afplay (SIGSTOP), so the
system really goes quiet. Song titles aren't published: on macOS CaptionFX reads them from
Music and Spotify only.

    player.py <media dir>
"""

from __future__ import annotations

import glob
import os
import signal
import socket
import subprocess
import sys
import threading
import time

PORT = 47811


class Player:
    def __init__(self, tracks: list[str]):
        self.tracks = tracks
        self.index = 0
        self.paused = False
        self.proc: subprocess.Popen | None = None
        self.lock = threading.Lock()

    def _start(self) -> None:
        self.proc = subprocess.Popen(["/usr/bin/afplay", "-v", "0.7", self.tracks[self.index]],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if self.paused:
            self.proc.send_signal(signal.SIGSTOP)

    def _stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGCONT)
            self.proc.terminate()
            self.proc.wait()
        self.proc = None

    def loop(self) -> None:
        """The next track whenever one ends (afplay exits); afplay failing (no output
        device) waits a little rather than spinning."""
        while True:
            failed = False
            with self.lock:
                if self.proc is None or self.proc.poll() is not None:
                    failed = self.proc is not None and self.proc.returncode != 0
                    if self.proc is not None and not failed:
                        self.index = (self.index + 1) % len(self.tracks)
                    self._start()
            time.sleep(2 if failed else 0.2)

    def command(self, cmd: str) -> str:
        with self.lock:
            if cmd == "pause":
                self.paused = True
                if self.proc and self.proc.poll() is None:
                    self.proc.send_signal(signal.SIGSTOP)
            elif cmd == "play":
                self.paused = False
                if self.proc and self.proc.poll() is None:
                    self.proc.send_signal(signal.SIGCONT)
            elif cmd == "next":
                self._stop()
                self.index = (self.index + 1) % len(self.tracks)
                self._start()
            elif cmd == "pos":
                return str(self.index)
            elif cmd == "state":
                return "paused" if self.paused else "playing"
            else:
                return "unknown"
            return "ok"


def main() -> int:
    media = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/captionfx-session/media")
    tracks = sorted(glob.glob(os.path.join(media, "track*.wav")))
    if not tracks:
        print(f"no tracks in {media}", file=sys.stderr)
        return 1
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        server.bind(("127.0.0.1", PORT))
    except OSError:
        return 0  # already playing
    server.listen(4)
    player = Player(tracks)
    threading.Thread(target=player.loop, daemon=True).start()
    while True:
        conn, _ = server.accept()
        with conn:
            conn.settimeout(2)
            try:
                line = conn.recv(256).decode(errors="replace").strip()
                conn.sendall((player.command(line) + "\n").encode())
            except OSError:
                pass


if __name__ == "__main__":
    sys.exit(main())
