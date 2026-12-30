#pragma once

namespace clipitto {

// Windows, Store version: was this process started by its sign-in task (AppxManifest.xml.in), not by the user? The
// installer version's shortcut says it with --background instead. False for a program that is not packaged.
bool startedBySignInTask();

} // namespace clipitto
