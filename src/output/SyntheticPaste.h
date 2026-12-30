#pragma once

#include "Config.h"

#include <QStringList>
#include <QStringView>

#include <optional>

namespace clipitto {

// Types the paste shortcut into the focused window with synthetic key events:
// SendInput on Windows, the XTest extension on X11, ⌘V through Quartz events on macOS (which
// needs the Accessibility permission). Returns false where none is available (Wayland,
// offscreen, builds without XTest, no permission), and on Windows and macOS when the window the user came from is gone
// (on Windows also when it does not come back to the front): the keys would go to another program.
bool pasteWithSyntheticKeys(PasteKeys keys);

// Remembers the window that has focus now, so that pasteWithSyntheticKeys() first brings it
// back: on Windows, hiding the popup activates whichever window is next in line, not
// necessarily the one the user came from. Elsewhere a no-op (X11 window managers and the
// GNOME extension return focus themselves). Call right before the popup takes focus. When a window of ours has the focus
// (or the taskbar: a click on the tray icon), it is the last window of another program that had it (watchPasteTarget).
void rememberPasteTarget();
// Windows, macOS: from now on, notes which other program's window comes to the front. Called once, at start-up.
void watchPasteTarget();
// The window in front, one of our own too: for the self-test, which pastes into the Settings window.
void rememberFrontAsPasteTarget();
#ifdef Q_OS_WIN
// Whether these names (as PasteTarget has them) are a part of Windows that is in front only in passing: the taskbar, the
// window switcher, the Start menu, a Windows Hello prompt. Nobody pastes there.
bool isPassingWindow(const QStringList& names);
#endif

// What rememberPasteTarget() saw, as names that identify the program (never a window title); see
// PasteKeys.h for the three answers. The question is what receives the paste, so each platform says
// what it can really tell:
//   Windows: the foreground window's executable name and window class
//   X11:     _NET_ACTIVE_WINDOW's WM_CLASS (instance and class); a Wayland session: unsupported
//   macOS:   unsupported (⌘V everywhere; there is nothing to choose)
//   elsewhere, builds without XTest: unsupported
PasteTarget rememberedPasteTarget();

// "Type it out": types a piece of a text into the window the user came from, key by key, for places where a paste is
// blocked. Windows only so far (canTypeText() is false elsewhere, and the menu item is not shown). A line end is the Enter
// key and a tab the Tab key. With `first` the remembered window is brought back first, as for a paste; every later piece
// goes out only while that same window is still in front, so nothing is typed into a window the user switched to.
enum class TypeResult { Sent, TargetLost, Unsupported };
bool canTypeText();
TypeResult typeWithSyntheticKeys(QStringView piece, bool first);

// Translate selection: presses the copy shortcut (Ctrl+C; ⌘C on macOS) in the focused window. Call it only once
// modifierKeysHeld() is false, or the keys of the shortcut that asked for it would mix in (Ctrl+Alt+C). Returns false
// where synthetic keys are not available (Linux uses the selection instead; macOS without the Accessibility permission).
bool copyWithSyntheticKeys();
// Whether Ctrl, Alt, Shift or the Win (⌘) key is held down now (false where it can't be told).
bool modifierKeysHeld();
// Whether the window in front is a terminal, where Ctrl+C stops the running program (Windows: the console and Windows
// Terminal; macOS: Terminal and iTerm, where ⌘C only copies, so false).
bool foregroundIsTerminal();
// A number that changes whenever the system clipboard does (Windows: the clipboard sequence number; macOS: the
// pasteboard's change count); -1 where it can't be told.
qint64 clipboardChangeCount();

// Whether the system clipboard holds nothing at all, where that can be told for sure (Windows); nullopt elsewhere.
std::optional<bool> clipboardKnownEmpty();

} // namespace clipitto
