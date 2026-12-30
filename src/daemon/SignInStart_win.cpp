// C++/WinRT headers come first: Qt's headers define macros its code doesn't expect.
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.h>

#include "PackagedApp.h"
#include "SignInStart.h"

namespace clipitto {

bool startedBySignInTask()
{
    if (!packaging::isPackaged()) {
        return false; // the call below needs a package
    }
    try {
        const auto args = winrt::Windows::ApplicationModel::AppInstance::GetActivatedEventArgs();
        return args && args.Kind() == winrt::Windows::ApplicationModel::Activation::ActivationKind::StartupTask;
    } catch (const winrt::hresult_error&) {
        return false; // unknown: as if the user started it
    }
}

} // namespace clipitto
