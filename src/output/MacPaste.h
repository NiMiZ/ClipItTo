#pragma once

namespace clipitto {

// Auto-paste on macOS (see SyntheticPaste.h): bring the app the user came from back to the
// front and press ⌘V in it. Posting key events needs the Accessibility permission, which the
// user grants once in System Settings › Privacy & Security.

// The frontmost app that isn't ClipItTo: call before the popup takes focus.
void macRememberPasteTarget();
// From now on, notes which other app comes to the front: the target when ClipItTo itself is in front.
void macWatchPasteTarget();
// The app in front, ClipItTo too (the self-test pastes into its own window).
void macRememberFrontAsPasteTarget();
// Returns false when the permission is missing (the system's prompt is shown then) or the app has quit.
bool macPasteCommandV();
// Whether the permission is granted now (no prompt).
bool macAccessibilityGranted();
// Translate selection: ⌘C in the app in front (the same permission; false, and the system's prompt, without it).
bool macCopyCommandC();
// Whether ⌘, ⌥, ⌃ or ⇧ is held down now.
bool macModifierKeysHeld();
// NSPasteboard.generalPasteboard.changeCount: changes with every copy.
long long macPasteboardChangeCount();

} // namespace clipitto
