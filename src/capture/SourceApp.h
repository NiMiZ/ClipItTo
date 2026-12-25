#pragma once

#include <QString>

namespace clipitto::capture {

// The name of the app that owns the clipboard now (e.g. "KeePassXC"), for a password copy's
// default note, or for the rules of a program (app_rules). Asked only for those.
//   Windows: the clipboard owner window's process (file description, else the exe name)
//   X11:     the CLIPBOARD selection owner's WM_CLASS, else the active window's
//   elsewhere (Wayland without the GNOME extension): unknown, an empty string
// `primary`: the owner of the X11 primary selection instead.
QString clipboardSourceApp(bool primary = false);

} // namespace clipitto::capture
