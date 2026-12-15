#pragma once

#include <QString>

namespace clipitto {

// Windows' own Win+V (its clipboard history). Explorer registers it at sign-in, so no other program can have it. The
// per-user value "DisabledHotkeys" of Explorer's settings lists the letters whose Win shortcut Explorer leaves alone;
// Explorer reads it when it starts, so a change counts from the next sign-in.
//
// ClipItTo adds the V only while Win+V is its own shortcut, and takes it out again after. A marker of ours remembers that
// the V was added by ClipItTo: one the user put there is never removed. The uninstaller does the same (clipitto.iss).
class WindowsClipboardKey {
public:
    // The registry keys under HKEY_CURRENT_USER; tests pass their own.
    explicit WindowsClipboardKey(QString explorerKey = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"),
                                 QString ownKey = QStringLiteral("Software\\ClipItTo"));

    bool turnOff(QString* error = nullptr); // true also when it was off already
    bool turnBackOn(QString* error = nullptr); // true also when there is nothing of ours to undo
    bool isOff() const;

private:
    QString m_explorerKey;
    QString m_ownKey;
};

} // namespace clipitto
