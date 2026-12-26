# ClipItTo for iPhone

Version 0.1.0 is written (`ios/`) and tested in the iPhone simulator against the PC's own code. It has not been on a real iPhone:
that needs the owner's Apple account ([how](ios-testflight.md)). Steps 1 to 4 and the PC's texts of step 6 below are done.

Goal: the same as [ClipItTo for Android](android-design.md). The PC's text copies and passwords can be looked up on an iPhone, also away
from home; a password opens with Face ID, Touch ID or the iPhone's passcode, each time. No server; the PC's history is never changed.

ClipItTo for macOS cannot run on an iPhone, so this is an app of its own.

## Decisions for the owner

1. **How it gets onto the iPhone.** This decides whether the app is worth building.

| | Costs | What it means |
|---|---|---|
| **Free Apple account** | nothing | Needs a Mac with Xcode. The app stops opening after 7 days and has to be installed again from the Mac |
| **TestFlight** (recommended to start) | Apple Developer Program, 99 USD a year | Installed through Apple's TestFlight app. Each build lasts 90 days, so a build is needed at least that often. GitHub's Macs can build and upload it: no Mac at home |
| **App Store** | the same | A normal app without an end date. Apple reviews each version, and the licence question below has to be settled |

2. **Licence.** ClipItTo is GPL-3.0, and the App Store's terms have led to GPL apps being taken down after a copyright holder complained (VLC,
   2011). The person who wrote the code may also publish it under other terms. The app would hold only code of its own,
   `src/phonelink` and Monocypher (CC0/BSD), so an exception for the App Store is needed only for the first two. Contributions by
   others to those parts would need their agreement. This is not legal advice.

## What is there already

| Part | On the iPhone |
|---|---|
| The encrypted link and opening passwords (`src/phonelink`, C++, Monocypher) | The same files, through a small Objective-C++ bridge |
| The PC: pairing, keys, what is sent | Unchanged. The texts say "Android phones"; they become "Phones" |
| Protocol and pairing code | Unchanged, so no other ClipItTo version is needed on the PC for the link itself |
| List, search, dialogs, storage, camera | Written again, in Swift and SwiftUI (iOS 17 and later) |

## What is different on an iPhone

- **Passwords.** The vault's key goes into the Keychain with `userPresence` and `WhenPasscodeSetThisDeviceOnly`: iOS asks for Face ID,
  Touch ID or the passcode for each read, the key never leaves the iPhone, and iOS deletes it if the passcode is turned off. The master
  password is then asked again.
- **Clipboard.** A copied password gets an end time and "this device only" from iOS itself. It is cleared after a minute even when
  the app is closed, and it does not go to the user's Mac or iPad. (Android needs an alarm for the first.)
- **Pairing code.** iOS reads QR codes itself, so no library is needed. As on Android, the app does not register for `clipitto://` links.
- **Local network.** iOS asks once whether the app may use it. If the user refuses, the app has to say where to turn it on.
- **A PC whose address changed.** Android asks by broadcast. On an iPhone that needs a permission Apple grants on request, and
  requests have been refused. Instead the app sends the same small question to each address of the home network (at most 254, only when the
  known addresses do not answer). The PC already answers it.
- **Screenshots.** iOS does not let an app forbid them. The app hides a password while the screen is recorded or shared, and in the app switcher.
- **Selecting a part of a text** is not possible: iOS's own Copy would hand it to the user's Mac and iPad, too. The Copy button takes all of it.
- **Stored copies.** One encrypted file (iOS data protection, readable only while the iPhone is unlocked), left out of iCloud and backups.

## Steps

Each ends with something that can be checked.

1. **Trial build.** An empty app with `src/phonelink` in it, built on GitHub's Macs, with the link's tests run in the iPhone simulator.
   *Done when* the simulator opens what the PC's code sealed.
2. **Pairing and sync.** Scan or type the code, fetch the copies, list and search, automatic sync or only by button (off by default), as on Android.
   *Done when* the app pairs and syncs with ClipItTo's own code in a test on GitHub's Mac.
3. **Passwords.** Master password once, then Face ID, Touch ID or passcode each time; copy, hide after 30 seconds.
4. **Security review**, and the findings fixed.
5. **TestFlight.** The owner creates the account, the app's entry and the upload key, and puts the key into GitHub's secrets. *Done when*
   the app is on the owner's iPhone and synced over the real Wi-Fi.
6. **PC texts and docs** ("Phones" instead of "Android phones"), then a ClipItTo release.
7. **Later:** filling in passwords without the clipboard (iOS AutoFill), the App Store.

Steps 1 to 4 need no account and no iPhone. The risk is in step 5: Face ID, the camera, the local-network question and a real Wi-Fi cannot be
checked in the simulator. Without a Mac and an iPhone at hand, each fault found there takes another upload.

## Recommendation

Build it only if someone in the family will use it on an iPhone, and with the paid account. Otherwise finish the Android app first
(real phones, signed release, autofill): the iPhone app copies its behaviour, so what is learned there is not paid for twice.

## Sources

- Apple: [memberships and the limits of a free account](https://developer.apple.com/support/compare-memberships),
  [TestFlight](https://developer.apple.com/help/app-store-connect/test-a-beta-version/testflight-overview/),
  [local network privacy, TN3179](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy),
  [multicast and broadcast](https://developer.apple.com/news/?id=0oi77447) and
  [a refused request](https://developer.apple.com/forums/thread/838025),
  [Keychain with Face ID](https://developer.apple.com/documentation/localauthentication/accessing-keychain-items-with-face-id-or-touch-id),
  [clipboard end time](https://developer.apple.com/documentation/uikit/uipasteboard/optionskey/expirationdate)
- [The GPL and the App Store: VLC](https://www.engadget.com/2011-01-09-the-gpl-the-app-store-and-you.html)

Not looked up, to be confirmed in step 1: whether iOS AutoFill needs the paid account, the screenshot behaviour, and how a TestFlight build for one's
own account is reviewed.
