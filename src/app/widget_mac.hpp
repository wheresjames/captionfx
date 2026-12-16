#pragma once

// What the desktop widget and the app need from AppKit that Qt doesn't offer. Kept apart
// from the Qt code (Objective-C++ in widget_mac.mm). No-ops off macOS.

#include <cstdint>

namespace captionfx::mac {

/// No Dock icon and no menu bar of its own: CaptionFX lives in its menu bar item.
void run_as_accessory();
/// The widget's window: stays shown while other apps are active (Qt's tool windows hide
/// then), on every Space, and over fullscreen apps only when over_fullscreen.
/// window: the QWindow's winId() (an NSView).
void setup_widget_window(std::uintptr_t window, bool over_fullscreen);

}  // namespace captionfx::mac
