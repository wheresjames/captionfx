#include "widget_mac.hpp"

#import <AppKit/AppKit.h>

namespace captionfx::mac {

void run_as_accessory() {
  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
}

void setup_widget_window(std::uintptr_t window, bool over_fullscreen) {
  NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window);
  NSWindow* w = view.window;
  if (!w) return;
  w.hidesOnDeactivate = NO;
  NSWindowCollectionBehavior b = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary |
                                 NSWindowCollectionBehaviorIgnoresCycle;
  // A fullscreen app is a Space of its own: the widget joins it only when asked to.
  if (over_fullscreen) b |= NSWindowCollectionBehaviorFullScreenAuxiliary;
  w.collectionBehavior = b;
}

}  // namespace captionfx::mac
