# Roadmap

What is open, then what is built. Nothing here is promised or scheduled. See also [untested.md](untested.md) for what
still needs a person with the hardware. The numbers are kept (code comments refer to them), so they have gaps.

## Next

- **5. Ignore apps list:** programs whose copies are never recorded (banking, remote desktop), on top of the
  password-manager rule. Needs to know which program a copy came from (item 21).
- **Paste as another keyboard layout: Arabic.** Hebrew, Russian and Greek are there; Arabic is not. Later also the
  layouts actually installed on the computer.

## Open ideas

### Pasting and editing
- **2. Quick paste without the popup:** a system-wide chord that pastes copy N. Quick paste itself is done (1.4.0: the
  numbered copies, its shortcut and its settings), but its keys work only while the popup is open.
- **4. Paste queue:** select several copies, then paste them one after another with one chord; **join** selected copies.
- **9. Clean links when copying.** *Paste as › Clean link* exists; cleaning the copy itself (optional setting) does not.
- **12. Undo delete / Clear** for a few seconds, instead of only asking first. Today Undo covers only *Paste once* and
  *Keep this one, delete the others*.
- **25. More Paste as transforms:** camelCase, snake_case, kebab-case, slugify, remove duplicate or sort lines, number
  or quote lines, wrap as a Markdown link or code block.
- **26. Unwrap hard line breaks** from PDFs and e-mails.

### Finding things
- **Search filters:** `app:`, `link:`, `file:`, `len:>200`, `before:`, `used:`, and `-word` to leave a word out.
- **21. Source app and time on every row.** The source app is stored for password copies only. Open: one more column and
  its cost for 50,000 copies, the privacy of a list of apps, and platforms where the source cannot be found.
- **23. Saved searches:** pin a query such as `group:work since:today` as a button in the popup.

### Passwords
- **Create a new password:** ClipItTo makes a strong random one (length and kinds of characters to choose), and keeps it as a
  password copy under the name you give it, ready to paste. Today a password must be copied from somewhere first.
- **Import from KeePass:** read a KeePass database (`.kdbx`) on this computer with its own password; each entry becomes a
  password copy named after its title. To decide: what happens to user names, addresses, notes and groups, to entries that
  are here already, and whether databases with a key file are supported.
- **19. Password fields that set no marker** (some browsers): see [password-field-research.md](password-field-research.md);
  no reliable signal has been found. A rule can name the program instead (1.8.0), but not one site in a browser.
- **Android app** ([design](android-design.md); the first version is done): filling in a password without the clipboard
  (Android's autofill), pictures and the Play Store.
- **iPhone app** ([plan and state](ios-design.md); 0.1.0 is written and tested in the simulator): getting it onto an iPhone needs a paid
  Apple Developer account.

### Translation
- A short list of recommended packs, translating a picture in place, and more pairs through English.
- **Meanings of a word (dictionary lookup), to investigate first:** a translation model gives one reading. Find out the
  data and licences (Wiktionary extracts, CC-CEDICT, FreeDict), the size on disk, lookup speed, how it sits next to the
  translation packs, and how inflected forms are handled.

### Other
- **10. Text from pictures:** pick the Tesseract language from the picture itself.
- **11. Command line for scripts:** `--paste N` is still open. `--list`, `--search`, `--get` and `--copy` with JSON output are
  done (1.6.0, behind the *AI tools and scripts* setting); `--ingest` adds a text.
- **14. Formatting:** RTF, and backups that carry the formatted version.
- **15. Code highlighting** in previews.
- **27. Send a copy to another of your computers** on the local network (needs its own decision: ClipItTo's first
  network use of that kind).
- **28. Receive from phone:** the other direction (PC to phone), HTTPS, files that are not pictures, or a watched drop
  folder.
- **33. The longest GUI pause** since start in `--status`.
- **Ignore while gaming on Linux and macOS** (Windows only today).

## Known gaps

- **Code signing (Windows).** The Microsoft Store package (MSIX) is the signed way to install: the Store signs it. The
  files on the GitHub Release stay unsigned, so Windows shows "Unknown publisher" for them; `SHA256SUMS` and the install
  script cover that. See [microsoft-store.md](microsoft-store.md). No other signing is planned.
- **Code signing (macOS).** Ad-hoc signed, so permissions are asked again after each update (a Developer ID would fix
  this and allow notarization).
- **Touch ID and the Linux fingerprint are a gate, not a lock.** On macOS, binding the key to the fingerprint needs a
  developer certificate. On Linux, `fprintd` holds no key. The Linux fingerprint has not been tried on a real reader.
- **Lock on screen lock** has not been tried on real sessions (see [untested.md](untested.md)).
- **Backup:** "same password per note" makes a new copy if a note is renamed and the password copied again.
- **Sync:** real sync programs on Windows and macOS are untested; group order and Pinned order are not synced; no
  formatted versions.
- **Security:** text over D-Bus (`Ingest`) has no sender check.
- **KDE, Sway and others:** no shortcut helper (bind `clipitto --toggle` yourself), and the popup cannot be placed on
  Wayland outside GNOME (KWin scripting or layer-shell could). Smart paste keys cannot see the focused window there, nor
  on macOS.
- **Open question:** "search doesn't find custom groups" was reported once and could not be reproduced.

## Known issues

Reported and not fixed. The list on GitHub is the [open issues](https://github.com/NiMiZ/ClipItTo/issues).

- **Linux (Wayland): a new copy can appear as the second entry**, not the first; copying it again moves it up
  ([issue 159](https://github.com/NiMiZ/ClipItTo/issues/159), reported on 0.15.0). Not reproduced, and the capture and
  ordering code shows no cause. Waiting for details from a current version.

## Done

- **1.** Transform on paste (case, trim, JSON, URL and Base64), and **9** in part: *Paste as › Clean link*.
- **2.** Quick paste keys in the popup, and **3** snippets with placeholders (1.4.0).
- **6.** Sensitive-pattern guard: keys, tokens and card numbers are kept as password copies.
- **7.** Search filters (`img:`, `text:`, `pin:`, `star:`, `group:`, `note:`, `today:`, `since:`) and **24** regex search
  (`re:`); `/?` lists what the search box understands; password search (`pw:`) also looks at notes.
- **8.** Smart paste keys per app.
- **10.** Paste text from a picture, and search inside screenshots.
- **13.** Sync through a folder, without a server ([design](sync-design.md)).
- **14.** Copy with formatting (*With formatting*).
- **15.** Previews: colour swatch, file list, **30** thumbnails of picture files (and files copied on GNOME), QR code.
- **16.** Auto grouping (off by default).
- **17.** Paste once. **18.** Auto-forget by age and by pattern. **20.** Panic key.
- **22.** Show similar copies. **29.** Snapshots ([design](snapshots-design.md)).
- **28.** Receive a picture or text from a phone.
- macOS: focus after closing, dialogs over full-screen apps, Finder file copies, paste on layouts that move V (1.2.1; still
  to be checked on a Mac, see [untested.md](untested.md)). The global shortcut goes by the QWERTY key position.
- **31.** *Check this installation*. **32.** A window for the diagnostic log, with a filter and a copy button (1.5.0).
- Paste as another keyboard layout (Hebrew, Russian, Greek), offline translation, password ignore rules, password copies
  lock with the screen, keyring prompts explained.
- Settings window with a sidebar, a search box and the long General page split into three (1.0.0).
- Fingerprint unlock on Linux, sharp picture preview on high-DPI screens, picture paste decoded in the background (1.1.0).
- Ignore while gaming, Windows (1.2.0).
- A sound when something is copied, off by default (1.5.2).
- **1.7.0:** what fits the copy in the *Paste as* menu (open a link, write to an address, open a folder, a colour the
  other way, the result of a sum), *Edit, then paste*, the big preview on Space, *Compare* two copies, *Type it out*
  (Windows), close matches when a search finds nothing as typed, and the latest copy back on the clipboard after a restart.
- **1.8.0:** a new password can replace the one with the same name, rules for programs (paste once, forget, keep as a
  password), *Paste once* for 6-digit codes, passwords stay open 1 to 15 minutes.
- **1.9.0:** ClipItTo for Android 0.1.0: this computer's text copies and passwords on a paired phone ([design](android-design.md)).
- **AI tools and scripts** (1.6.0): a setting, the command line options and a guide file; passwords stay off limits, a tool
  can only ask the user for one.
