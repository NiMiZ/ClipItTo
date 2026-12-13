// The full-screen check on Windows: a program holding the screen through Direct3D.
#include "GameWatcher.h"

#include <windows.h>

#include <shellapi.h>

namespace clipitto {

bool fullScreenAppRunning()
{
    QUERY_USER_NOTIFICATION_STATE state{};
    if (FAILED(SHQueryUserNotificationState(&state))) {
        return false;
    }
    // Only that: QUNS_BUSY (any full-screen window: a browser on F11, a remote desktop, a video) would silently lose
    // copies made at work. Borderless-window games are left to zNiM's signal.
    return state == QUNS_RUNNING_D3D_FULL_SCREEN;
}

bool fullScreenCheckSupported()
{
    return true;
}

} // namespace clipitto
