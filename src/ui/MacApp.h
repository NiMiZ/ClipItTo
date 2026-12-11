#pragma once

class QWidget;

namespace clipitto::ui {

// macOS only (no-ops elsewhere, so callers need no #ifdef).
//
// ClipItTo lives in the menu bar: no Dock icon, no app menu. The activation policy is set at
// run time, so it holds for a bare binary as well as for the .app bundle.
void makeBackgroundApp();
// A background app's window doesn't get keyboard focus by itself: bring the app to the front
// so the popup can be typed into (the previous app is activated again when pasting).
void bringAppToFront();
// Lets a window open over a full-screen app, in the Space the user is in, instead of on the
// desktop Space (or making macOS switch Spaces). Call it once the window exists (after show()).
void showOverFullScreen(QWidget* window);
// Makes the window the key window, so typing, Enter and Esc reach it. Call after bringAppToFront().
void makeKeyWindow(QWidget* window);

} // namespace clipitto::ui
