#!/bin/sh
# CaptionFX's part of a machine's project layer (`wjtest prepare`, wjtest.toml
# [prepare.linux]): runs once as root, after the build dependencies are installed, in a copy
# of the files [prepare.linux] names. The checks' config comes with each deploy ([deploy]
# files), CaptionFX itself with wjtest ([check.linux] app), the music player with the session
# hook (session/session.sh).
set -eu

# The test music.
sh wjtest/session/install.sh

# GNOME: CaptionFX's shell extension (installed by deploy) enabled by default.
if command -v wjtest-gnome-extensions >/dev/null; then
  wjtest-gnome-extensions add captionfx@wheresjames.com
fi
