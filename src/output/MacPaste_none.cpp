#include "MacPaste.h"

namespace clipitto {

// Not macOS: nothing to remember, no permission to hold (callers only ask on a Mac).
void macRememberPasteTarget() {}
void macWatchPasteTarget() {}
void macRememberFrontAsPasteTarget() {}

bool macPasteCommandV()
{
    return false;
}

bool macAccessibilityGranted()
{
    return false;
}

bool macCopyCommandC()
{
    return false;
}

bool macModifierKeysHeld()
{
    return false;
}

long long macPasteboardChangeCount()
{
    return -1;
}

} // namespace clipitto
