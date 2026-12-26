# ClipItTo for iPhone

Plan, decisions and what is left: `docs/ios-design.md`. The PC side and the protocol are the same as for Android: `android.md`.

## Code (`ios/`, Swift 5 mode, SwiftUI, iOS 17+, no library but Monocypher)
- `Bridge/`: `src/phonelink` for Swift (what `jni.cpp` is on Android). Only conversions.
- `App/Link.swift`: network. Only private IPv4 addresses, never over mobile data. A PC whose address changed is asked for at each
  address of the /24 around the iPhone's own (iOS gives a broadcast only on request).
- `App/Keychain.swift`: the key shared with the PC, and the vault's key behind `.userPresence`. The app never keeps the latter.
- `App/Store.swift`: files with complete protection, outside backups. No UserDefaults: iCloud backs those up.
- `App/Model.swift`: state and flows. `ContentView.swift`, `PairView.swift`, `Scanner.swift`: the screens.

## Rules
- Everything in `android.md` "Rules" holds here too (no `clipitto://` link type, nothing logged, one way).
- Clipboard: always `localOnly`, or Universal Clipboard takes the copy to the user's other devices. A password also gets an end time.
- Searching, reading and decoding stay off the main thread.
- The app has its own version (`ios/CMakeLists.txt`). Behaviour follows the Android app: change both.

## Build and try
- No Mac here: `.github/workflows/ios.yml` builds and tests it on GitHub's Mac (about the only way to see a compile error). Its
  artifact `iphone-pictures` has the screens and the logs. It runs on pull requests that touch the app or the PC's phone code.
- The tests pair with `tst_phonesync serveThePhoneApp` (`CLIPITTO_SERVE_LAN=1`: listens as ClipItTo itself does).
- On a Mac: `cmake -S ios -B build/ios -G Xcode -DCLIPITTO_IOS_TEAM=<team>`, then open `build/ios/ClipItTo.xcodeproj`.
