# Not yet tested on real hardware

CI builds and unit-tests everything on Linux, Windows and macOS, and runs the packaged apps against
the real clipboard where it can. These need a person at the machine. Tick them off here as they are done.

| Area | What to check | Where |
|---|---|---|
| Touch ID (macOS) | turn it on, lock, unlock with a fingerprint, cancel the prompt, *Forgot it…* reset | a Mac with Touch ID |
| Fingerprint (Linux) | turn it on, lock, unlock with a finger, wrong finger three times, cancel, remove the reader, no enrolled finger, *Forgot it…* reset | a Linux PC with a fingerprint reader and `fprintd` (e.g. a Lenovo laptop) |
| Focus, full screen and paste (macOS, 1.2.1) | Esc or paste in the popup: typing goes back to the app (also full screen); over a full-screen app: first popup after launch, Settings, a confirmation, the update box; `hide_on_focus_loss = false`: switch apps and back, the shortcut once; copy one and several files in Finder: paths; auto-paste on a Dvorak layout and on *Dvorak - QWERTY ⌘*; right-click the menu bar icon, then click in another app | a Mac |
| Ignore while gaming (Windows) | copy during a real full-screen game and after leaving it; a game zNiM reports, in front and behind; a password-manager copy during a game; the tray tooltip | a Windows PC with a game, with and without zNiM |
| Quick paste and snippets (1.4.0) | `Ctrl+3` with Ctrl held a moment longer, then with `Alt` and `Ctrl+Alt` chosen: the text arrives once and nothing else happens in the program; the same in a terminal; the number badges in light and dark themes, at 150% and with large fonts; a layout whose digit row needs Shift (French AZERTY); a snippet with `{ask:Name}` and `{clipboard}`: the focus returns to the program after the question | Windows, X11, GNOME Wayland (extension updated, shell restarted), macOS |
| Picture preview and paste (1.1.0) | hover a picture copy on a 150% / 200% screen: the preview is sharp and the size is right; paste a very large picture (and a *Paste once* one) into another program: it arrives, and ClipItTo does not stall | Windows, macOS |
| Microsoft Store build | installed from the Store: tray, shortcut, paste, start at sign-in, the `clipitto` alias, Windows Hello, no *Check for updates* anywhere | a Windows PC |
| macOS `.dmg` | first launch (Open Anyway), menu-bar icon, ⌘⌥V shortcut, auto-paste with the Accessibility permission, Keychain prompts after an update, start at login | a Mac |
| Password name box over a full-screen app | with *After copying a password, ask for a name* on, put an app in full screen (green button), copy a password from a password manager: the box opens over it, takes the typing, Enter / Esc work; leave it: the menu-bar menu (Quit) still works and the box closes after a minute; also with the popup already open. Same on Windows over a full-screen game / video and on GNOME Wayland | macOS 14 and 15, Windows, GNOME |
| Windows Hello | turn it on, unlock with face/fingerprint/PIN, cancel, *Forgot it…* reset | Windows with Hello set up |
| Password-field copies | with the real browsers (Chrome, Edge, Firefox, Safari) and extensions (Bitwarden, 1Password), copy a revealed password and use an extension's copy button; list the formats/types on the clipboard and see whether any marker exists, and whether UI Automation `IsPassword` (Inspect.exe) or `IsSecureEventInputEnabled` would have told. KeeWeb's `net.antelle.keeweb` is from other managers' lists, not seen here | Windows, macOS |
| Source app of a password copy | the note is the real app's name for KeePass, KeePassXC, Bitwarden, 1Password | Windows, X11, GNOME |
| Copy with formatting | copy from Word, a web page and a mail, then *Shift+Enter › With formatting* into Word / a mail editor; the plain paste stays plain | Windows (HTML Format), macOS (public.html), GNOME extension, KDE / wlroots (wl-paste), X11 |
| Files and picture thumbnails on GNOME | with the extension updated and the shell restarted (log out and in): copy one file, several files and a folder in Files (Nautilus) (also *Cut*): the row shows the names, pasting gives the paths; copy a PNG/JPEG file: the row shows a thumbnail in place of the file icon and a larger one on hover; a moved/deleted file keeps the icon; a file on an SMB/gvfs share gets no thumbnail and is not read; a file named with `%`, `#`, spaces and non-Latin letters; copying text and a password from KeePassXC still works; `clipitto --status` and the journal show no file names | GNOME (Wayland and X11) |
| Copied files | copy files in Windows Explorer and in Finder: the row shows the file names, pasting gives the paths | Windows, macOS |
| Pictures | copy and paste back on GNOME Wayland (extension), KDE, wlroots; paste into Office and browsers on Windows | each desktop |
| History encryption | the key kept in a real GNOME Keyring / KWallet / Credential Manager | Linux, Windows |
| Backup across systems | export on one OS, import on another (JSON is plain, so it should work) | any two OSes |
| Auto grouping | the **auto** tag on a group chip looks right in light and dark themes and at large font sizes; in a real session a copy from a browser lands in the group learned from earlier links | any desktop |
| Copies from real apps (formats) | CI simulates the data each app puts on the clipboard. Check with the real apps: Word and Excel on Windows (the real *HTML Format* offsets, CF_HDROP, a password manager's `ExcludeClipboardContentFromMonitorProcessing`), Chrome and Firefox (HTML with `<meta charset>`), Explorer files, a screenshot (Win+Shift+S), a browser *Copy image* | Windows |
| Copies from real apps (macOS) | Finder file copy (file URLs), 1Password and KeePassXC (`org.nspasteboard.ConcealedType`), Pages / browsers with formatting (`public.html`), Terminal | a Mac |
| Copies from real apps (Linux) | Nautilus `x-special/gnome-copied-files`, KeePassXC and Bitwarden (`x-kde-passwordManagerHint`), LibreOffice and Firefox HTML through `wl-paste` on KDE / wlroots, VS Code (`vscode-editor-data`) | X11, Wayland |
| Clearing a pasted password | paste a password copy, wait `password_clear_seconds`: the clipboard is empty; copy something else within the time: it stays. Windows (clipboard empties, Windows' clipboard history shows nothing), macOS (change count compare, Concealed password then cleared), X11, KDE/wlroots Wayland (Qt needs focus to write; after the popup closes the clear may be refused and the log says so), GNOME extension (no read-back: only the capture's newer-copy check), quit with a paste pending | each system |
| Paste once | on each system, mark a copy (right-click › *Paste once*), paste it into a text box with Enter: the copy disappears from the popup, the clipboard is empty after `paste_once_clear_seconds`, *Undo* in the popup brings it back; `Ctrl+Shift+Enter` on an unmarked copy; a password copy asks *Delete this password copy?* after pasting; a picture (not marked as excluded from Windows clipboard history, unlike text; macOS read-back may differ in alpha so the clear is skipped; Windows: the clipboard's bitmap may not read back pixel-identical, then the picture is not cleared: check); paste keys blocked or `paste_on_enter = false`: the copy stays; the **once** tag looks right in light and dark themes; GNOME extension (clear cannot be read back: only the capture's newer-copy check) and KDE/wlroots Wayland (Qt may refuse the clear without focus; the log says so) | each system |
| Auto-forget | on a real desktop: add `match 1m token` and copy a made-up token without a master password; it disappears from the popup within about a minute and the history file keeps no trace (`strings history.db*`) | Linux, Windows, macOS |
| Lock with the screen | passwords unlocked, then lock the screen (Win+L, Ctrl+Cmd+Q, Super+L) and put the PC to sleep: after waking, `clipitto --status` shows `passwords: locked` and the popup asks for the master password; unlocking the screen alone does not unlock the passwords; setting off: they stay unlocked. Windows (also a remote desktop disconnect), macOS (screen lock and sleep notifications), Linux with real logind: GNOME (Wayland and X11), KDE, and a bare window manager with a locker (probably not noticed) | each system |
| Lock with the screen: Windows Modern Standby | on a laptop with Modern Standby (S0ix) `PBT_APMSUSPEND` may not arrive; check the lock still happens (the session lock / disconnect events cover a locked screen); `RegisterPowerSettingNotification` on the display state is the possible fix | Windows laptop |
| Sync through a folder (roadmap 13) | with a real sync program on two PCs: Syncthing, Nextcloud, OneDrive, Dropbox and a network share (SMB), on Windows and macOS as well as Linux: the first PC's file arrives, the second joins with the passphrase, copies, pins, groups, notes and deletions flow both ways, a file that the sync client is still writing is retried, a locked file (Windows sharing violation) is retried, an unplugged share waits and recovers, "conflicted copy" files are ignored, the folder watcher fires on each (it can fail on network shares: the minute timer must cover it), the Settings › Sync page looks right in light and dark themes, the key in Credential Manager / Keychain / Secret Service | two PCs of different OS |
| Snapshots (roadmap 29) | on a real desktop: right-click a group › *Save group as snapshot…* with a password copy in it (the message says 1 password skipped), open *Snapshots…* from the *Clear* button's menu, *Clear everything*, restore, then switch *Encrypt history* on and `strings history.db*` finds no snapshot text; *Wipe everything now…* and the panic key leave no snapshot (`strings history.db*`); the window looks right in light and dark themes and with Hebrew names | each system |
| Panic key | with `panic_key` on and a shortcut set: pressing it wipes the history, locks the passwords (the popup asks for the master password again) and empties the clipboard, with no question; `clipitto --panic` prints `done`. Windows (RegisterHotKey with its own id next to the popup's; a shortcut another program owns is reported in `--status`), macOS (Carbon hotkey id 2; `NSPasteboard clearContents` empties it), GNOME (the second custom shortcut "ClipItTo panic" appears in GNOME Settings › Keyboard and disappears when the key is turned off; the extension cannot be read back, so "cleared" there only means it was asked), X11 (clipboard and primary emptied), KDE / wlroots Wayland (Qt may refuse to empty the clipboard without focus: the log says "could not be emptied", check what is left), a copy of a picture, files or a password on the clipboard is gone; a translation or text reading running at that moment adds nothing; the history file keeps no trace (`strings history.db*`) | each system |
| Paste keys per program | with `paste_keys_per_app` on, open the popup over a terminal and paste a copy: Windows (Windows Terminal, classic cmd / PowerShell console, mintty, Git Bash, VS Code's terminal with a rule), X11 (GNOME Terminal, Konsole, xterm, kitty, Alacritty), GNOME Wayland with the extension (log out and in after updating it; GNOME Terminal / Console / Ptyxis, a Wayland-native app id such as `org.gnome.Terminal`); a normal program (browser, editor) still gets Ctrl+V; an `xprop WM_CLASS` name in a `paste_keys_apps` rule; KDE / wlroots Wayland: set Settings › Popup & pasting › Paste keys to Ctrl+Shift+V and paste into a terminal and a browser (both get it; GNOME Terminal pastes, a rule or a detected terminal still wins where the program is known); macOS: always Cmd+V; the Settings editor looks right in light and dark themes | Windows, X11, GNOME Wayland |
| Receive from phone (roadmap 28) | with real phones: an iPhone (Safari: the QR code from the camera, *Take a picture* with the rear camera, *Choose from the gallery* with a HEIC photo and several at once, the dark page, the keyboard for the text box) and an Android phone (Chrome, Firefox: the same, a Samsung HEIC/200 MP photo); the status line on the phone moves from *Sent* to *Reading the text…* to *Done*; the Windows Defender Firewall prompt (allow for private networks: works; refuse: the window still opens and the phone cannot connect), the macOS incoming-connections prompt and the macOS 15 Local Network permission (Info.plist text; an ad-hoc signature may ask again after each update), a Linux ufw/firewalld machine; a router with client isolation or a guest network (the phone cannot connect: the documented symptom); a VPN on the PC; the address choice with docker, WSL and VM adapters present (the first address is the Wi-Fi one); *Paste* from the window into the previous program on Windows, macOS, X11 and GNOME Wayland (the window is minimized first); the real text recognition (Windows.Media.Ocr, Vision, Tesseract) on a phone photo; the window looks right in light and dark themes | Windows, macOS, Linux + phones |
| ClipItTo for Android (1.9.0) | done in the emulator (Android 17) against the PC code: scanning a picture of the pairing code, typing it, both ways to sync, PIN, wrong master password, no screen lock, PC off. Not done: a real phone (a Samsung and a Pixel: does it scan the code from a screen, turned sideways too; fingerprint and face), a real Wi-Fi, the firewall prompt on Windows, a PC whose address changed (the broadcast), Android 11 to 16, the window on the PC in light and dark themes | a phone, each system |
| ClipItTo for iPhone (0.1.0) | done in the iPhone simulator against the PC code: typing the pairing link, sync, search, wrong master password, Face ID, finding the PC on the network. Not done: a real iPhone. The list is at the end of [ios-testflight.md](ios-testflight.md) | an iPhone, the owner's Apple account |
| Regex search (roadmap 24) | CI runs the tests on Linux, Windows and macOS with each platform's Qt, but the work limit `(*LIMIT_MATCH=3000000)` in front of the pattern and the "stopped after 0.3 s" note were only timed on Linux: with a real history of thousands of copies type `re:(a+)+$` and `re:(.*)*x` in the popup on Windows (also a Qt build that was compiled with another PCRE2 version), macOS and a slow PC: the popup keeps answering keys, the note appears after about 0.3 s, a long copy of repeated `a` does not freeze it; a copied password is never found by `re:` on its secret text | Windows, macOS, a slow Linux PC |
| Check this installation (roadmap 31) | `clipitto --selftest` and Settings › General › *Check this installation…* on each system. Windows: the hotkey conflict text (start another program that owns the shortcut), the paste check into the test box (SendInput; also with a program running as administrator in front: expect FAIL), the Credential Manager lines, Windows Hello line, the log path with `%LOCALAPPDATA%`. macOS: the Accessibility line in the CLI and the paste check in the window (⌘V through Quartz), Keychain reads (a prompt may appear, the keyring check has 40 s), Touch ID line, the hotkey line. Linux: GNOME Wayland with the extension (capture test through the extension, `FocusedApp` answer; with an old extension still loaded: the "log out and in" warning), KDE and wlroots Wayland (the test copy needs focus: from the CLI expect WARN "could not be put on the clipboard", from Settings PASS), a locked GNOME Keyring (the check waits for the unlock prompt and says why), X11. The list looks right in light and dark themes and at large font sizes | each system |
| Check for updates | the real network: *Settings › General › Check for updates…* (and the tray / menu-bar item on Windows and macOS) against https://cohenzco.com with the current version (*You are up to date*), with a faked older version via a test build or the `curl` examples in the site document (*ClipItTo X is available*, **Download** opens the cohenzco.com page in the browser, **Later** is remembered for the start-up check), offline (*Could not check for updates* after at most 8 s, the window stays responsive), behind a captive portal / proxy; HTTPS works with the packaged TLS backend on each system (snap with the `network` plug and `ca-certificates`, the .deb and AppImage with system OpenSSL, the macOS .app with the Secure Transport plugin, Windows Schannel); with `update_check_auto = true` one request a day at start-up, quiet unless an update exists; with it off (default) no connection is made (watch with a firewall log) | Windows, macOS, Linux (snap, deb, AppImage) |
| Wayland drag fix | dragging the popup by its name (issue #3) | Wayland |

Known to work on real machines: paste and Hebrew input on Linux (issue #3), the Windows installer on a
5-monitor desktop, the `.deb` on Ubuntu.

## Windows checks for 1.3.1

- [ ] Choose Win+V in Settings › General (+ Win, then V), say yes, press OK: the old shortcut still opens the popup. Sign out
  and in: Win+V opens ClipItTo, not Windows' clipboard history; other Win shortcuts (Win+E, Win+Shift+S) still work.
- [ ] Choose another shortcut, OK, sign out and in: Win+V opens Windows' clipboard history again.
- [ ] With Win+V chosen, uninstall ClipItTo, sign out and in: Win+V is Windows' again.
- [ ] Choose a shortcut with the Hebrew layout active.

## Linux checks for 1.3.0 (and 1.2.5)

Everything below builds and passes its unit tests in CI, but nobody has tried it on a real Linux desktop yet. Do each
on **GNOME Wayland** (Ubuntu 24.04 or newer, extension installed), **GNOME on X11**, and **KDE Plasma**; where a line
names one desktop, that one is enough. Tick them as they pass.

**Tray icon and Check for updates**
- [ ] The tray icon appears on KDE, and on GNOME with the AppIndicator extension (Ubuntu has it); without a tray
  (plain GNOME) ClipItTo starts normally with no icon and no error.
- [ ] Its menu: *Open* shows the popup, *Settings…*, *Reload settings*, *Check for updates…* (says up to date, or offers
  the new version), *Quit* stops ClipItTo.
- [ ] Clicking the icon opens the popup.
- [ ] Settings › General › *Check for updates…* works too, also in the snap and the AppImage (note what it offers there).

**Translate selection**
- [ ] GNOME: set the shortcut in Settings › Translation › *Translate selected text in any program* (e.g. Super+T):
  it appears in GNOME Settings › Keyboard › Custom Shortcuts as "ClipItTo: translate selection"; *None* removes it;
  your other custom shortcuts and ClipItTo's popup / panic shortcuts stay.
- [ ] GNOME: picking the popup's shortcut is refused in Settings; `clipitto --status` shows `translate_hotkey`.
- [ ] X11: select text in Firefox, a terminal and LibreOffice (don't copy), press the shortcut: the window shows the
  translation; *Paste* puts it into that program; *Close* changes nothing; nothing new is added to the history.
- [ ] Wayland: select text and press the shortcut; if the program doesn't share its selection, the latest copy is
  translated instead (copy first, then press it).
- [ ] Nothing selected and nothing copied: the window says so.
- [ ] Select a password in KeePassXC (or copy one): it is refused, never shown or translated.
- [ ] Press the shortcut twice quickly, and while the translation window is open: only one window, *Paste* still goes
  to the right program.
- [ ] Panic key while a translation is on its way: nothing is shown afterwards.
- [ ] KDE / Xfce: bind `clipitto --translate-selection` in the desktop's keyboard settings (steps in
  docs/translation.md › *Translate from anywhere*); `clipitto --status` says to bind it.
- [ ] The GNOME terminal script in docs/translation.md adds the shortcut without removing existing ones.
- [ ] A mouse side button through Input Remapper (and through KDE's mouse settings) runs it.

**Right-click on a text file (`clipitto --translate-text`)**
- [ ] Files (Nautilus) script, Dolphin service menu, Thunar custom action from docs/translation.md: right-click a
  `.txt` file › the entry › the window shows its translation.
- [ ] A file name with spaces, Hebrew letters and quotes; a very large file (only the first 10,000 characters).
- [ ] `clipitto --translate-text "שלום עולם"` from a terminal shows the translation; nothing is stored.

**Text in a picture**
- [ ] Copy a screenshot with Chinese or Hebrew text (`tesseract-ocr-chi-sim` / `-heb` installed), Ctrl+T on it in the
  popup: the text is read and translated; *Show the translation only* shows it without pasting.

**Donate and Contact support**
- [ ] Settings › *Donate…* opens the donation page; *Contact support…* opens the mail program (Thunderbird, Evolution,
  or a web mail set as the default) with a new mail to support@cohenzco.com and "ClipItTo 1.3.0 (Linux)" as the
  subject, and a short note says the address was copied (it is on the clipboard and in the history). With no mail program
  set, nothing opens but the address can be pasted into any mail.

**1.2.5 data fixes**
- [ ] Delete a group with copies in it: the copies move to the parent group (top-level: to the top of Recent).
- [ ] Import a backup larger than the history size: the message says how many were left out; the newest are kept.
- [ ] Import settings from another PC: this PC's sync folder, sync switch and name stay.
- [ ] *Reload settings* (tray or `clipitto --reload`) while Settings is open: it waits, then asks which wins.
- [ ] Receive from phone on a small or vertical screen: the window fits.

**Look and packages**
- [ ] The new Settings rows (translate shortcut, Contact support) look right in light and dark themes and at large
  font sizes.
- [ ] The `.deb`, AppImage and snap each install and do the above.
