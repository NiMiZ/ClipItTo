// No full-screen check outside Windows: "ignore while gaming" does nothing there.
#include "GameWatcher.h"

namespace clipitto {

bool fullScreenAppRunning()
{
    return false;
}

bool fullScreenCheckSupported()
{
    return false;
}

} // namespace clipitto
