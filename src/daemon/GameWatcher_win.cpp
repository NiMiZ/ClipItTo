// The full-screen check on Windows: what the system itself uses to hold back notifications.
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
    // A full-screen Direct3D program (a game), or a full-screen application.
    return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_BUSY;
}

bool fullScreenCheckSupported()
{
    return true;
}

} // namespace clipitto
