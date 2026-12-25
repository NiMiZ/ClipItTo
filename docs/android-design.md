# ClipItTo for Android: design

Goal: the text copies and password copies kept on the PC can be used on the owner's Android phone. The first version (app 0.1.0,
ClipItTo 1.9.0) is built.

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

- A list of the copies with search. Text opens with a tap. A password needs the fingerprint, the face or the phone's PIN, each time:
  its key is encrypted with an Android Keystore key that the hardware uses only after that. The master password is asked once, to
  get at the vault's key; it is not stored.
- *Copy* marks a password as sensitive (Android 13 and later hide it in the clipboard preview) and clears it after a minute or two.
- No screenshots of a password, nothing in Android's backup, no connection except to the paired PC.
- A PC without a master password works too: the phone's lock protects the passwords there. Until the first password is opened, the
  open vault key lies in the app's encrypted file.
- The pairing code is read by the camera with ZXing, on the phone; the pictures are not kept.
- Later: *autofill* (fills the field without the clipboard), pictures.

## Getting the passwords to the phone

| | How | For | Against |
|---|---|---|---|
| **A. File** | *Export* on the PC, open the file on the phone | Little to build | By hand each time, so the phone is soon out of date; the file lies around |
| **B. Sync button** | Paired once by QR code; the user starts each sync | Nothing happens unasked | Forgotten just when a password is needed |
| **C. Automatic at home** | Paired once by QR code; each time the phone app is opened on the same network as the PC, it fetches what changed | Always current without a thought; no background work on the phone | The PC listens on the local network while the setting is on |
| **D. Always in the background** | As C, also while the app is closed | Current even if the app was not opened at home | Battery, a permanent notification on Android, and little gain over C |

**Chosen: C, with a *Sync now* button, from the PC to the phone only; B is a setting in the app, off by default.** Opening the app at home is enough, and
away from home the passwords are already on the phone. One direction means the phone can never delete or damage what the
PC keeps. Adding a password on the phone and sending it back can follow later.

## The link

`src/phonelink/PhoneLink.h` has the messages; ClipItTo and the app compile the same file.

- **Pairing.** The QR code holds the PC's addresses, the port and a random 128-bit secret that works once, for 5 minutes and only for
  pairing. Over a connection made with it, the PC gives the phone a random key of its own. Both keep it: the PC in the system
  keyring, the phone encrypted with a Keystore key.
- **Who may pair.** Showing the code asks for the master password every time (if there is one), and a paired phone is announced with a
  desktop notification: a minute at an unlocked PC is not enough to take the copies along.
- **A connection.** The phone sends a fresh X25519 key and a keyed hash of it; a caller without a key gets no answer. The PC
  answers with its own fresh key and a hash that proves it has the shared key too. The session's keys come from both, so an old
  recording stays unreadable even if the shared key leaks later. Then one request and one reply (XChaCha20-Poly1305, a key per
  direction, a counter as nonce).
- **What is sent.** The phone says which state it has (a hash). When it is not the current one, everything is sent: that is simple, and a
  deletion needs no message of its own. Password copies go as they are stored, sealed, with the vault's wrapped key.
- **A changed address.** If the known addresses don't answer, the phone asks by broadcast, with a random number and a keyed hash; only
  its PC recognizes the question and can answer it.
- The PC listens only while a phone is paired or a code is shown, only answers private addresses, and takes 4 connections at a time, 2 from one address.

## What remains

- A lost phone: *Remove* stops new copies, but what is on it stays. Its text copies are protected by the phone's lock only, the
  passwords by the Keystore key.
- Someone who sees the QR code first can pair in the owner's place; the window then names a phone the owner does not have.
- The code is scanned inside the app, which does not register for `clipitto://` links. A user who scans it with the camera app anyway
  could be offered another app that claims such links, and it could then fetch the copies. The window says to scan it in ClipItTo.
- A wiped history on the PC (panic key) empties the phone at its next sync.
