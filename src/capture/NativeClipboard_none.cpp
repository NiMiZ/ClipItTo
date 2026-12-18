#include "NativeClipboard.h"

namespace clipitto::capture {

// X11 and Wayland: Qt requests UTF8_STRING / text/plain;charset=utf-8 itself, and the
// Wayland backends read the selection on their own.
NativeClipboardRead readNativeClipboard(bool, const std::function<bool()>&)
{
    NativeClipboardRead result;
    result.status = NativeClipboardRead::Status::Unsupported;
    return result;
}

qint64 clipboardChangeCount()
{
    return -1;
}

} // namespace clipitto::capture
