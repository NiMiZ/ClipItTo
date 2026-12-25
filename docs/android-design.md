# Passwords on Android: design (nothing is built yet)

Goal: the password copies kept on the PC can be used on the owner's Android phone.

## What decides the shape

- **No server.** No copies and no settings go to a server, not even encrypted. So no cloud relay, no push service, and
  not the shared-folder sync either: that folder is often a cloud, and it leaves password copies out on purpose
  ([sync-design.md](sync-design.md)).
- **Android is not a clipboard manager's place.** Since Android 10 only the app on screen and the keyboard may read the
  clipboard. The phone app therefore *uses* the passwords from the PC; it does not record what is copied on the phone.
- **What a password copy is.** Each is sealed to the vault's public key; only the private key opens it, and that key is
  stored wrapped with the master password (Argon2id). The phone can hold the same sealed copies and the same wrapped
  key: nothing has to be opened to be sent.

## The app

- A list of the password copies (names only), search by name, a tap to unlock.
- Unlock with the master password; after that, optionally, with the fingerprint (a key in the Android Keystore that
  needs a biometric). Open for the same 1 to 15 minutes as on the PC, and locked when the phone locks.
- *Copy* marks the text as sensitive (Android 13 and later hide it in the clipboard preview) and clears it after a while.
- *Autofill* (Android's autofill service) fills the field without the clipboard. Second step.
- No screenshots of the app, not in Android's backup, no internet access except to the paired PC.
- Not offered with "no master password": the wrapped key would then be open to anyone who has the phone's files.

## Getting the passwords to the phone

| | How | For | Against |
|---|---|---|---|
| **A. File** | *Export* on the PC, open the file on the phone | Little to build | By hand each time, so the phone is soon out of date; the file lies around |
| **B. Sync button** | Paired once by QR code; the user starts each sync | Nothing happens unasked | Forgotten just when a password is needed |
| **C. Automatic at home** | Paired once by QR code; each time the phone app is opened on the same network as the PC, it fetches what changed | Always current without a thought; no background work on the phone | The PC listens on the local network while the setting is on |
| **D. Always in the background** | As C, also while the app is closed | Current even if the app was not opened at home | Battery, a permanent notification on Android, and little gain over C |

**Recommendation: C, with a *Sync now* button, from the PC to the phone only.** Opening the app at home is enough, and
away from home the passwords are already on the phone. One direction means the phone can never delete or damage what the
PC keeps. Adding a password on the phone and sending it back can follow later.

## How C stays safe

- Off until the user pairs a phone in Settings; the PC listens only while a phone is paired.
- Pairing: the QR code, shown for a short time, carries the PC's public key and a one-time secret. The phone answers with
  its own public key. From then on each side accepts only the other's key, and all traffic is encrypted and
  authenticated with those keys. Unlike *Receive from phone* (plain HTTP), nobody on the network can read or change it.
- The sealed copies stay sealed inside that, so even a mistake in the connection shows names and sizes, not passwords.
- Settings lists the paired phones, when each last synced, and *Remove*. Removing stops new passwords; it cannot take
  back what the phone already has. After losing a phone: remove it, and change the important passwords themselves. The
  master password is what stands between the finder and the copies, so its strength matters more than before.
- A changed master password makes a new key pair on the PC: the next sync replaces everything on the phone.
- A password deleted on the PC goes from the phone at the next sync.

## How it would be built

- Kotlin with Android's own interface: autofill, the Keystore and the biometric prompt are Android interfaces, and the app
  is small. The same Monocypher code as on the PC through the NDK, checked with shared test vectors.
- In this repository, under `android/`, so that the format and its tests change together with the PC's.
- Order: (1) the exchange format and the PC side with tests; (2) the app with list, unlock, copy and sync; (3) fingerprint;
  (4) autofill; (5) a signed APK on the GitHub release.
