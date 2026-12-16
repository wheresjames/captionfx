# mediaremote-adapter in CaptionFX

<https://github.com/ungive/mediaremote-adapter>, commit
`9e9dcbe4f05e322a35e818c256b3e960c3a74f28` (2026-11-27), BSD 3-Clause (`LICENSE`).
Copied unchanged: `LICENSE`, `README.md`, `CMakeLists.txt`, `include/`, `src/`, `bin/`.

It gives macOS's own "now playing" information (any player: Safari, Chrome, Music,
Spotify, ...) to programs that aren't Apple's. Since macOS 15.4 MediaRemote only answers
Apple's processes, so `/usr/bin/perl` loads the adapter's framework and prints the updates
as JSON lines. CaptionFX runs it through `resources/macos/captionfx-now-playing.pl`, which
ends it with CaptionFX (`src/media/mac_now_playing.mm`).

Built with CaptionFX (`CAPTIONFX_MEDIAREMOTE`, `cmake/CaptionfxLibraries.cmake`): only the
framework, not the test client. To update, copy those files from a newer commit and change
the commit above.
