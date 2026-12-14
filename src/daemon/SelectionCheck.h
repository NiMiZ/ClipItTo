#pragma once

#include "ClipFilter.h"
#include "NativeClipboard.h"

namespace clipitto {

// Translate selection: what was read from the clipboard after the synthetic copy, and whether it may be shown. A copy a
// password manager marks (or marks transient) is never shown or translated; the native reader does not even read its
// text when asked not to.
enum class SelectionCheck {
    Ok, // text to translate
    Marked, // a password manager's copy: refused
    Empty, // no text (a picture, or nothing)
    Busy, // another program holds the clipboard: read again
};

inline SelectionCheck checkSelection(const capture::NativeClipboardRead& read)
{
    if (read.status == capture::NativeClipboardRead::Status::Busy) {
        return SelectionCheck::Busy;
    }
    if (ClipFilter::isSensitive(read.formats) || ClipFilter::isTransient(read.formats)) {
        return SelectionCheck::Marked;
    }
    if (read.status != capture::NativeClipboardRead::Status::Ok || read.text.trimmed().isEmpty()) {
        return SelectionCheck::Empty;
    }
    return SelectionCheck::Ok;
}

} // namespace clipitto
