#pragma once

class QWidget;

namespace clipitto::ui {

// macOS only (no-ops elsewhere, so callers need no #ifdef).
//
// ClipItTo lives in the menu bar: no Dock icon, no app menu. The activation policy is set at
// run time, so it holds for a bare binary as well as for the .app bundle.
// Also from here on every dialog opens in the user's Space, over a full-screen app too, and comes to the front.
void makeBackgroundApp();
// A background app's window doesn't get keyboard focus by itself: bring the app to the front
// so the popup can be typed into (the previous app is activated again when pasting).
void bringAppToFront();
// True while the click that is being handled is a secondary click: the right button is down,
// or Control is held. On macOS 27 the menu bar icon's click may arrive without a mouse event,
// so Qt can't tell left from right; the live button state still can.
bool secondaryClickHeld();
// Lets a window open over a full-screen app, in the Space the user is in, instead of on the
// desktop Space (or making macOS switch Spaces). Call it once the window exists (after show()).
void showOverFullScreen(QWidget* window);
// Makes the window the key window, so typing, Enter and Esc reach it. Call after bringAppToFront().
void makeKeyWindow(QWidget* window);
// After a ClipItTo window closes: with none left, the app the user came from gets the keyboard back (a
// menu-bar app that stays active swallows what is typed). Deferred, so a window opened next counts.
void returnFocusIfNoWindow();

} // namespace clipitto::ui
