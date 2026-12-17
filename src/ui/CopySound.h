#pragma once

#include <QByteArray>

namespace clipitto::ui {

// The WAV file of the "Knock" sound (Maccy, MIT; see THIRD-PARTY-NOTICES.md), read once from the Qt resource.
// Empty when the resource is missing.
const QByteArray& copySoundBytes();

// The short sound for "Play a sound when something is copied": the same "Knock" sound on every platform, played from
// memory (NSSound on macOS, PlaySound on Windows, paplay or canberra-gtk-play on Linux, the plain beep when none works).
// Returns at once; never touches the clipboard.
void playCopySound();

} // namespace clipitto::ui
