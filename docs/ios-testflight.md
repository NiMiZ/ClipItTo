# ClipItTo for iPhone through TestFlight

For the owner. TestFlight is Apple's app for installing apps that are not in the App Store. No Mac is needed: GitHub's Macs build, sign
and upload the app. Nothing here was tried with a real account yet.

## Once

1. **Join the Apple Developer Program** as an individual: [developer.apple.com/programs/enroll](https://developer.apple.com/programs/enroll/),
   99 USD a year (the price in your currency is shown). Needed: your Apple Account with two-factor authentication, your legal name, and
   your own card. Turn off the automatic renewal if you only want to try it.
2. **Register the app's ID:** [Identifiers](https://developer.apple.com/account/resources/identifiers/list) › **+** › *App IDs* › *App*.
   Bundle ID, *Explicit*: `io.github.nimiz.clipitto`. No capabilities.
3. **Make the app's entry:** [App Store Connect](https://appstoreconnect.apple.com/apps) › **+** › *New App*: iOS, the name (*ClipItTo*,
   if nobody has it), the bundle ID from step 2, SKU `clipitto`. This publishes nothing.
4. **Make the upload key:** App Store Connect › *Users and Access* › *Integrations* › *App Store Connect API* › **+**. Role: *Admin*
   (signing on GitHub's Mac needs it). Download the `.p8` file: Apple gives it only once.
5. **Put four secrets into GitHub:** the repository's *Settings* › *Secrets and variables* › *Actions* › *New repository secret*. Do this
   yourself, and never put the key into a chat, an issue or a file of the repository.

   | Name | Value |
   |---|---|
   | `APPLE_TEAM_ID` | the Team ID under [Membership details](https://developer.apple.com/account#MembershipDetailsCard) |
   | `APPLE_API_KEY_ID` | the key's *Key ID* |
   | `APPLE_API_ISSUER_ID` | the *Issuer ID* above the list of keys |
   | `APPLE_API_KEY` | the whole text of the `.p8` file |

6. **Make yourself a tester:** App Store Connect › the app › *TestFlight* › *Internal Testing* › **+**, a group with yourself in it. Family
   members have to be added under *Users and Access* first. Internal testers need no review by Apple.

## For each version

1. GitHub › *Actions* › *iPhone app to TestFlight* › *Run workflow*.
2. After Apple has processed it, App Store Connect › *TestFlight* asks about encryption (*Missing Compliance*). The app has its own copy of
   published standard algorithms (X25519, ChaCha20-Poly1305, BLAKE2b, Argon2id), besides what iOS has. The answer is a legal statement,
   so it is yours to give.
3. On the iPhone: install **TestFlight** from the App Store, sign in with the same Apple Account, and install ClipItTo.

A build stops working after 90 days; run the workflow again before that. The copies on the iPhone stay.

If the key may have leaked: *Users and Access* › *Integrations* › revoke it, and make another one.

## The first check on a real iPhone

The simulator has none of these: scanning the code with the camera; the question about the local network at the first pairing (allow it:
does the pairing go on by itself?); Face ID or Touch ID, and the passcode after a refused face; the real Wi-Fi; a PC whose address changed;
the app switcher shows no copies; a copied password is gone from the clipboard after a minute with the app closed, and never reaches a Mac
or iPad; a password is hidden while the screen is recorded.
