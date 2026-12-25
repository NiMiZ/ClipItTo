# ClipItTo for Android and its PC side

User view: `docs/usage.md` "Your copies on an Android phone". Design and reasons: `docs/android-design.md`.

## Code
- `src/phonelink/PhoneLink`: the protocol and the phone's half of `PasswordVault` (unwrap the vault's key, open a sealed copy).
  Monocypher and std only; `android/app/src/main/cpp` compiles the same file. Change it on both sides at once: the messages carry
  "clipitto-phone-1", a different protocol needs another number.
- `src/phone/PhoneLinkServer`: TCP (one request, one reply) and UDP ("where is my PC?") on one port. No key matches: closed without
  a byte. Its handler may run an event loop (a keyring), hence the QPointer.
- `src/daemon/PhoneSync`: pairing, the phones' keys (keyring entry `phone-keys`, at most 5), what is sent. The port is in the
  database (`meta.phone_sync_port`, 0 = none paired: nothing listens and the keyring is not asked).
  A fetch (`PhoneSync::Fetch`) reads the database in 8 ms slices and packs on a worker, so the window stays smooth
  (`tst_perf_phone`); a history that changes meanwhile is read again, so nothing wiped goes out.
- `src/ui/PairedPhones`: the window (Settings > Sync > Android phones).
- `android/`: Kotlin; one library, ZXing (`ScanActivity.kt`, the pairing code by camera). `Link.kt` (network, only private IPv4 addresses), `Store.kt` (encrypted files),
  `PasswordKey.kt` (Keystore key that needs fingerprint, face or PIN for each use), `MainActivity.kt`.

## Rules
- One way: nothing from the phone changes the history. Never send Paste once or forget copies, or a password that is not sealed.
- No intent filter for `clipitto://`: another app could claim the link too, so the code is only scanned or typed in the app.
- Never log a name, a key, an address or a copy.
- The app has its own version (`android/app/build.gradle.kts`: versionName and versionCode go up together).

## Build and try
- `cd android && ./gradlew lintDebug assembleDebug` (JDK 17 or 21, Android SDK 36, NDK 27.2). `-PmonocypherDir=<unpacked>` avoids a download.
- A PC with made-up copies for the emulator: `CLIPITTO_SERVE_PHONE=<file> QTEST_FUNCTION_TIMEOUT=3600000 tst_phonesync serveThePhoneApp`
  writes the pairing link into the file, to type (address 10.0.2.2), and a picture of the code into `<file>.png`, to scan: start the
  emulator with `-camera-back imagefile:<file>.png`. Text in `<file>.copy` becomes a copy; delete the file to stop.
