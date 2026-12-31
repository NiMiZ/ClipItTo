# ClipItTo changelog

Every release, newest first. Each one is also on its [GitHub release page](https://github.com/NiMiZ/ClipItTo/releases).
This file is made from `docs/releases/` by `scripts/changelog.sh`: edit those files, not this one.

## ClipItTo 1.11.0: scroll to older copies, a Search page in Settings

**New (3)**
- **Scroll to older copies.** The list starts with the 50 newest copies (it was 20). Scroll to its end and older ones are added, up
  to 200. Both numbers are in Settings › Popup & pasting (*Copies listed*, *Scrolling loads up to*). If you have saved your
  settings before, *Copies listed* keeps the number you have, often 20: set it to 50 there.
- **Settings › Search** lists everything the search box understands: the filters (`img:`, `pin:`, `group:`, `since:`…), `re:`
  patterns, the password search and the keys. *Search shortcuts…* under the popup's shortcut opens it.
- **Search the whole history** (on, as before) can be turned off on that page: a search then looks only through the copies the
  list shows (*Pinned* and *Recent*, as far as it scrolls). *Matches listed* sets how many results a search
  shows at first (100); scrolling adds older ones, up to 2,000.

**Changed (1)**
- *Faster close matches* moved from History & storage to the Search page.

## ClipItTo 1.10.1: stays hidden when Windows starts, pastes only where you came from

**Fixed (10)**
- **The window no longer opens when you sign in to Windows.** It did when both the installer version and the Microsoft Store
  version were installed: each started at sign-in, and the second one opened the window of the first. Starting ClipItTo yourself
  while it runs still opens its window.
- **A paste goes only into the window you came from (Windows).** If that window has closed or does not come back to the front,
  nothing is pasted into another one: the copy is on the clipboard and a notice says so. A *Paste once* copy is kept then.
- **The right window when the popup stays open** (*close when it loses focus* off): the paste goes to the program you used last,
  not to the one that was in front when the popup opened. (Windows, macOS)
- **Opened from the tray icon,** the paste goes to the window you were in, not to the taskbar. (Windows)
- **Closing the popup cancels a slow *Paste as*.** A translation, or the text of a picture, is no longer pasted after you went on
  to something else.
- **Undo never loses the copy.** If the history cannot be written at that moment, *Undo* stays on offer and says so.
- **Keep this one, delete the others** could crash when the popup was hidden while its question was open.
- **The Right arrow works in the search box** when there is text in it.
- **Starting ClipItTo while it runs** gives its window the keyboard at once. (Windows)
- **Two versions starting at the same moment** can no longer both keep running. (Windows)

## ClipItTo 1.10.0: make a new password, paste with any keyboard language

**New (1)**
- **New password** (`Ctrl+N` in the popup, or *New password…* in the tray menu). ClipItTo makes a strong random password; you
  choose its length (8 to 64), digits and symbols, and give it a name. *Keep* stores it encrypted in your *Passwords* group;
  *Keep and paste* also pastes it into the window you came from. If a password with that name is there already, ClipItTo asks
  whether to replace it.

**Fixed (1)**
- **Pasting with a Hebrew (or Russian, Greek…) keyboard** (Windows): some programs, such as the terminal in the Claude app, did not
  recognise the paste keys ClipItTo sends while the keyboard was in another alphabet, so the password or text did not arrive as
  it is. ClipItTo now sends the keys the way a real keyboard does.

[How it works](https://github.com/NiMiZ/ClipItTo/blob/v1.10.0/docs/usage.md#make-a-new-password)

## ClipItTo 1.9.0: your copies and passwords on an Android phone

**New (1)**
- **ClipItTo for Android 0.1.0** (Android 11 and later). It shows this computer's text copies and passwords on your phone, also
  away from home. Pair it once: scan the code from Settings › Sync › *Phones…* in the app. The computer
    asks for your master password first, and shows a notification when a phone was paired.
  - It fetches what changed each time you open it at home. *Sync now* does it at any moment; if you want it only then, tick
    *Sync only with Sync now* in its menu.
  - A password opens with your fingerprint, face or the phone's PIN, each time. The master password is asked once.
  - The phone and the computer talk directly over your home network, encrypted. No server, and nothing on the phone changes the
    history on the computer.

**Fixed (1)**
- *Receive from phone* never goes through a proxy set in the system, only straight over your home network.

[How it works](docs/usage.md#your-copies-on-an-android-phone)

## ClipItTo 1.8.0: more control over passwords

**New (4)**
- **A new password for the same site.** When you give a new password copy a name that another one already has, ClipItTo asks:
  *Replace the old one* or *Keep both*. The new one takes over the old one's group, star and pin, and *Undo*
  (Ctrl+Shift+Z) brings the old one back for a minute.
- **Rules for programs** (Settings › Passwords › *Copies from a program*). Text copied from a program you name is pasted only
  once, forgotten after some minutes, or kept as a password. The last one is for a password app that does not mark its copies.
  ClipItTo does not store which program a copy came from.
- **One-time codes** (Settings › Passwords › *Paste a copied 6-digit code only once*, off unless you turn it on): a copied
  sign-in code leaves the history right after you paste it.
- **How long passwords stay open** (Settings › Passwords › *Passwords stay open for*): 1 to 15 minutes after you unlock them, 5
  by default. A shorter time also counts for passwords that are open right now.

**Changed (1)**
- The time was allowed to be up to 240 minutes; a longer one is now 15. Passwords still lock at once when the computer locks
  or goes to sleep, unless you turned that off.

## ClipItTo 1.7.0: actions that fit the copy, preview, compare, and search that forgives a typo

**New (7)**
- **What fits the copy.** The *Paste as* menu (Shift+Enter) now starts with what makes sense for that text: *Open the link*
  for a web address, *Write to this address* for an e-mail address, *Open its folder* for a file path, a colour written the
  other way (`#ff8800` ⇄ `rgb(255, 136, 0)`), and the result of a sum (`12*1.17` → *Result: 14.04*). Only web addresses
  are ever opened.
- **Edit, then paste.** Shift+Enter › *Edit, then paste…* opens the text in an edit box for this one paste. The copy in the
  history stays as it was; a tick keeps the changed text as a new copy.
- **Preview on Space.** Space on a copy shows all of it in a large window: a long text, or a picture at full size. Nothing
  is pasted. Not for password copies.
- **Compare two copies.** Right-click › *Compare: remember this copy*, then *Compare with the remembered copy…* on
  another: side by side, with the lines that differ marked.
- **Type it out** (Windows). Shift+Enter › *Type it out* types the text key by key instead of pasting it, for a remote
  desktop, a virtual machine or a field that blocks paste. It stops when another window comes to the front.
- **Search forgives a typing mistake.** When nothing matches as typed, the copies that match with a typo are listed under
  *Nothing matches exactly. Close matches:* (`recieve` finds *receive*). For a history of tens of thousands of copies,
  *Settings > History & storage > Faster close matches* limits them to the 5,000 newest copies.
- **The latest copy after a restart.** *Settings > General > After a restart, put the latest copy back on the clipboard*
  (off unless you turn it on): when ClipItTo starts and the clipboard is empty, Ctrl+V pastes your latest copy again.
  Never a password or a *Paste once* copy, and what is on the clipboard is never replaced. Windows only for now.

## ClipItTo 1.6.0: AI tools and scripts can use your history, never your passwords

**New (4)**
- **Shift+Enter on a password, a group, the Groups row and Favorites** opens that row's menu (the one a right-click gives),
  so every menu can be reached from the keyboard.
- **AI tools and scripts.** *Settings > General > Let AI tools and scripts use ClipItTo* (off unless you turn it on) lets an
  AI tool or a script on your computer work with your history through the `clipitto` command: `--list`, `--search`,
  `--get <id>` and `--copy <id>`, with JSON output.
- **Passwords stay off limits.** Password copies, *Paste once* copies and copies that look like a key or a password are never
  listed, found, read or copied this way, and a tool cannot tell that they exist.
  A tool can only ask: `clipitto --ask-password "<name>" --where "<place>"` shows you a notification with what it asks for
  and where. Nothing is unlocked or pasted; you paste the password yourself, if you think it is the right place.
- **A guide file for the tool.** *Settings > General > Create the AI guide file…* saves a Markdown file with the commands
  and the rules, to give to your AI tool. `clipitto --ai-guide` prints the same text.

## ClipItTo 1.5.2: less work for every copy

**New (1)**
- A sound when something is copied: *Settings > General > Play a sound when something is copied* plays a short knock each
  time ClipItTo receives a copy. It is off unless you turn it on.

**Improvements (8)**
- A copied text is checked for keys, tokens and passwords once, not twice, and is saved with one write to the history instead
  of up to three.
- A picture that would not be kept anyway (pictures turned off, or a game is running with *Ignore while gaming* on) is no
  longer read from the clipboard and converted first. A large screenshot used about a second of processor time for nothing.
- A copy with formatting from a browser or an office program: the check that the formatting belongs to the text no longer
  goes through the whole text.
- Lists with many pictures: working out the row heights no longer opens every picture. Rows with a copied file list or a
  colour no longer work that out again each time they are drawn.
- The password list (`p[]` with nothing after it) reads only the copies it shows.
- A regular expression search (`re:`) reads only the part of each copy it tries, so it gets through more copies in its time
  limit.
- A copied password is looked up through the index. Before, each one made the app look at every copy in the history.
- Less work in the background: sync no longer writes to the history or reads it again every minute when nothing changed,
  and on Windows the check for a running game wakes the app less often.

## ClipItTo 1.5.1: a lighter log window

**Improvements (3)**
- The log window (*Settings › General › View the log…*) now reads only the lines added since it last looked. Before, it read
  the end of the log again every second while it was open, and copying could wait for it.
- New lines are added under the ones shown. Before, each new line replaced the whole text, so the view jumped back to the left
  when you had scrolled sideways.
- Typing in the log window's filter box is quicker on a long log.

## ClipItTo 1.5.0: see the diagnostic log in the app

**New (2)**
- *Settings › General › View the log…* shows the diagnostic log in a window. It follows the log while it is open, has a box to
  show only the lines with a word, and a *Copy* button. What you copy there is not added to your history. The log itself is
  still off until you turn it on.
- The diagnostic log now says when a password was copied and whether it was kept, and if not, why. It never contains the
  password, its note or the app it came from. With the log off, nothing about it is written.

## ClipItTo 1.4.3: the right-click Delete does what you clicked

**Bug fixes (2)**
- *Delete* in the right-click menu now does what it meant when the menu opened, even if a sync or automatic grouping changes
  the copy while the menu is open. Before, in such a rare case it could keep a copy you wanted to delete, or delete one that
  should only have left the Recent list. If a copy left its group or lost its star meanwhile, *Delete* now keeps it.
- Panic key: a copy made just before it can no longer come back when wiping a large history takes longer than half a second.

## ClipItTo 1.4.2: Delete in a group or a search really deletes

**Bug fixes (3)**
- *Delete* in the right-click menu of a copy inside a group now deletes it. Before, a copy that was also in the Recent list
  was only taken off that list and stayed in its group. The *Delete* key always deleted it. If you deleted something private
  this way, check that it is gone from its group.
- *Delete* on a starred or grouped copy in search results, in a password search or in *Similar copies* now deletes it. Before,
  it was only taken off the Recent list: it stayed stored and was still found. If you deleted something private this way,
  search for it and delete it again. In the Recent list itself, *Delete* still only takes such a copy off the list.
- Sync: when the system keyring does not answer, *Sync now* in Settings can be clicked and asks it again at once. Before, it
  was greyed out until ClipItTo asked again by itself, about a minute later.

## ClipItTo 1.4.1: no more lost pictures on GNOME, and a faster popup and search with long copies

**Bug fixes (5)**
- GNOME: a picture copied while ClipItTo was still processing the one before it is now kept. Before, it was lost without
  a word.
- Sync: when the system keyring does not answer, Settings says so. Before, it could say that no sync passphrase was set
  although there was one. ClipItTo also waits a minute before it asks the keyring again, instead of asking over and over.
- *Delete* in the right-click menu always means the copy you clicked. Before, when the list changed while the menu was open,
  it could delete another copy.
- The panic key: a large picture copied just before it can no longer be stored after the history was wiped.
- Sync turned off while ClipItTo is waiting for the system keyring stays off: that last run no longer happens.

**Faster (3)**
- The popup opens quickly however many long copies your groups hold: a group's copies are read when you open the group.
- Searching with a word of one or two letters next to a longer one (`docker gi`) uses the search index, and a search that
  matches many copies stops at the newest ones.
- Copying the same long text again no longer builds its search entry anew.

On GNOME (Wayland), log out and in once after the update if you did not do so for 1.4.0.

## ClipItTo 1.4.0: quick paste with Ctrl+1 … 9, and snippets that fill themselves in

**New (2)**
- **Quick paste.** While the popup is open, the latest copies wear a small number, and Ctrl+1 … Ctrl+9 pastes the copy with
  that number at once. The history keeps its order: after Ctrl+3, copy 3 is still copy 3. During a search the results get
  the numbers. In Settings › Popup & pasting you choose the keys (Ctrl, Alt or Ctrl+Alt with the number), how many copies
  are numbered (1 to 9), and which: the latest, the pinned or the starred ones. You can also turn it off there.
- **Snippets.** Right-click a text copy and choose *Snippet*: `{date}`, `{time}` and `{clipboard}` in it are filled in each time
  you paste it, and `{ask:Name}` asks you for a value. The stored copy stays as it is, and what was filled in is not kept by ClipItTo.
  A password on the clipboard is never put into a snippet. See [Using ClipItTo](docs/usage.md).

**Bug fixes (6)**
- The shortcut brings ClipItTo to the front when its popup or Settings was left open behind another window. Before, the
  first press closed the popup there, and nothing seemed to happen.
- GNOME: when ClipItTo's extension is not running, the popup now says so and what to do. Before, copies were missed and
  nothing was pasted, without a word. After choosing a copy, a notification says to paste it with Ctrl+V.
- Wayland: Enter in *Paste as…* picks the first item again.
- *Donate…* shows the address it opens, so something happens also when no browser is set up.
- Linux: Settings opens at once. It waited for the system keyring to answer first, which could take 10 seconds or more when
  the keyring was slow, locked or not running.
- Pasting waits until Ctrl, Alt, Shift and Win are let go. Before, keys still held after Ctrl+Shift+Enter could turn the
  paste into another shortcut.

On GNOME (Wayland), log out and in once after the update, so that the desktop loads the new ClipItTo extension.

## ClipItTo 1.3.1: Win+V can open ClipItTo, and 3 bug fixes for choosing a shortcut

**New (1)**
- **Win+V (Windows).** Windows keeps Win+V for its own clipboard history. Choose it as the popup's shortcut and ClipItTo
  asks, then turns Windows' one off for your user: sign out of Windows and in again, and Win+V opens ClipItTo. Your old
  shortcut works until then. Choose another shortcut, or uninstall ClipItTo, and Windows gets Win+V back. Not in the
  Microsoft Store version.

**Bug fixes (3)**
- A shortcut can be chosen while a Hebrew (or another non-Latin) keyboard layout is active. Before, the V key arrived as
  "ה" and was refused with a message about Ctrl, Alt, Shift or Win.
- The Windows key is called Win in the shortcut boxes and their messages, not "Meta" (Super on Linux).
- A shortcut that Windows or another program already uses is refused when you choose it, with the reason, and the one that
  works stays. Before, Settings accepted it, and then no shortcut opened the popup.

## ClipItTo 1.3.0: translate selected text in any program, the Win key in shortcuts, a Linux tray icon, and Contact support

**New (5)**
- **Translate selected text in any program.** Set a shortcut in Settings › Translation, select text anywhere and press
  it: ClipItTo copies the selection, translates it on your computer with the language pack that fits, and shows the
  result, with *Paste* to put the translation in place. On Linux, bind `clipitto --translate-selection` in your keyboard
  settings (X11: the selected text; Wayland: the latest copy); on GNOME the shortcut set in Settings is added to the
  keyboard shortcuts for you. `clipitto --translate-text` shows a given text
  translated, for a right-click entry in Files, Dolphin or Thunar; the translation guide shows how to set up the
  keys, a mouse button and those menus.
- **Shortcuts can use the Win key (Windows).** Windows keeps most Win key presses for itself, so the shortcut box never
  saw them. The new **+ Win** button next to the popup and panic shortcut boxes adds the key: turn it on and press the
  rest (Shift+V, or just V). A Win shortcut written in the config file now shows in Settings instead of an empty box,
  and when Windows itself owns a combination (Win+V, Win+E...) the message says so.
- **See a picture's text translated before pasting it.** Ctrl+T on a picture, or *Show the translation only* under
  *Paste as › Translate text from picture*, reads the text in the picture, translates it with the pack that fits its
  language and shows the result in a window; it is pasted only if you choose *Paste* there.
- **Check for updates on Linux, from a tray icon.** Linux desktops that show tray icons (KDE, Xfce, Ubuntu's top bar) now
  get ClipItTo's icon, with the same menu as on Windows: Open, Settings, Reload settings, Check for updates, Quit. Plain
  GNOME shows no tray icons, so there nothing changes and Check for updates stays in Settings › General.
- **Contact support.** *Settings › General › Contact support…* opens a new e-mail to support@cohenzco.com in your mail
  program, with the version and system in the subject, and copies the address (a short note says so) for when no mail
  program is set up. Nothing is sent until you send it.

**Changed (1)**
- *Support ClipItTo…* in Settings is now called **Donate…**. It still only opens the donation page when clicked.

**Docs (1)**
- The README lists every feature in one place, and [CHANGELOG.md](CHANGELOG.md) collects the notes of every release.

## ClipItTo 1.2.5: 6 bug fixes (keeping your copies safe)

**Bug fixes (6)**
- Deleting a group keeps its copies: they move to the parent group, or, for a top-level group, back to the top of Recent.
  Before, they went to the bottom of Recent with their old dates, and the next copy could delete them once the history
  was full.
- Importing a backup no longer adds more copies than the history keeps: what doesn't fit is left out, the most recently
  used are kept, and the message says how many. Before, the next copy deleted the oldest ones, yours included.
- Import and export say what went wrong when the history can't be read or written, instead of closing ClipItTo.
- Importing settings from another computer keeps this computer's sync folder, sync switch and name.
- Reload settings while Settings is open waits until it closes, and then asks whether Settings or the file wins.
- Receive from phone fits a small or vertical screen.

**Docs (1)**
- The panic key's help and the user guide say that, with sync on, the other computers delete the same copies too.

## ClipItTo 1.2.4: 2 bug fixes (Settings on a vertical screen)

**Bug fixes (2)**
- Settings fits a narrow screen: on a vertical monitor it could be wider than the screen and not appear (issue 193).
- Asking for Settings while it is already open brings up that window instead of stacking another one on it.

## ClipItTo 1.2.3: 4 bug fixes (macOS copied files, tooltips, picture preview, password search)

**Bug fixes (4)**
- macOS: copying a file from a temporary folder records its path again, not its icon as a picture. The picture is kept
  instead of a path only for a single picture file in a temporary or cache folder (now also `~/Library/Caches` and
  sandboxed apps' folders).
- The row tooltip keeps spaces and indentation.
- Hovering the same picture again no longer reads it again; the preview is still dropped when the list changes or the
  popup closes.
- The password typed into password search leaves fewer copies behind in memory.

## ClipItTo 1.2.2: 6 bug fixes (games, pictures, privacy)

**Bug fixes (6)**
- **Ignore while gaming** now counts only a full-screen Direct3D program or a game that zNiM reports. Copies made in a
  browser on F11, a full-screen remote desktop or a video are recorded again. A borderless-window game is recorded too
  unless zNiM reports it.
- The sharp preview of a picture is no longer kept in memory after you close it, so a deleted picture does not linger.
- A copy that looks like HTML is shown as plain text in the row tooltip and in the translation window. Before, showing it
  could make ClipItTo load what the text referred to, including a file on a network share.
- What you send from your phone is kept in the history even while a game is running.
- macOS: a picture offered together with a temporary file of it is kept as the picture, not as the file's path.
- Less stays in memory: the text typed into password search is wiped properly, and picture thumbnails are dropped when
  the popup closes.

## ClipItTo 1.2.1: macOS fixes for focus, full screen and copied files

**Fixed (all macOS)**
- After closing the popup or a dialog, the app you came from gets the keyboard back.
- Settings, confirmations, the update box and other dialogs open over a full-screen app, in front.
- The popup opens in the full-screen Space the first time too.
- With *close when focus is lost* off, the popup stays when you switch apps.
- Files copied in Finder are recorded with their paths, not only their names.
- Auto-paste presses the right key on Dvorak and other layouts that move V.
- The menu bar icon's right-click menu closes when you click elsewhere.

The global shortcut still goes by the key's position on a QWERTY keyboard.

## ClipItTo 1.2.0: copies are not recorded while you game

This release also carries everything in 1.1.0, which was not released on its own (see [v1.1.0](docs/releases/v1.1.0.md)).

**New (1)**
- **Ignore while gaming (Windows).** While a game is running, ordinary copies are not added to the history: a full-screen program, or a game that zNiM reports. Passwords and pasting keep working, and the tray tooltip says when recording is paused. On by default; turn it off in Settings › History & storage (see [usage](docs/usage.md#ignore-while-gaming)).

## ClipItTo 1.1.0: fingerprint unlock on Linux, a Clean link paste, and sharper picture previews

**New (2)**
- **Fingerprint unlock on Linux.** Settings › Passwords › *Unlock with Fingerprint too* opens the password copies with a finger instead of the master password, through the system fingerprint service (`fprintd`; most Lenovo, Dell and HP readers). It is a gate in front of a key kept in your login keyring, not a lock, and it is off until you turn it on (see [passwords](docs/passwords.md)). Not yet tried on a real reader.
- **Paste as › Clean link.** Pastes a copied web link without its tracking parameters (`utm_*`, `fbclid`, `gclid`, `mc_eid`, YouTube and Spotify `si`, and similar); the rest of the link is left exactly as it was.

**Fixed (2)**
- **The hover preview of a picture is sharp on high-DPI screens.** It is made from the picture itself instead of the stored 320-pixel thumbnail.
- **Pasting a large picture no longer waits for it to be decoded** on Windows and macOS: the decoding runs in the background.

**Also**
- The roadmap and README no longer mention SignPath: the Microsoft Store package is the signed way to install on Windows.

## ClipItTo 1.0.0: a Settings window with a sidebar and search, password search over notes, and a name box that works in full screen

**New (3)**
- **A new Settings window.** The pages are listed in a sidebar on the left, with a search box on top. The long General page is split into three: *General* (look, start, help and support, updates), *History & storage* and *Popup & pasting*. Typing in the search box lists the settings that match (by name, hint or section) and dims the pages without a match; picking one opens its page, outlines it and puts the cursor on it. Ctrl+F focuses the box, Esc clears it, and the Microsoft Store build leaves out the update section as before. *Support ClipItTo…* stays at the top of *General*.
- **Password search also looks at notes.** `pw:` (or your own keyword, `p[]` by default) now finds a password copy by its note (the name you gave it, or the app it came from) as well as by the password. It works while the passwords are locked, ignores case, and lists each copy once, newest first. `/?` in the search box lists every search shortcut.
- **Test builds show their commit.** A build that is not a release shows it after the version (`ClipItTo 1.0.0 (build 1a2b3c4)`) in Settings and in *Check this installation*, so a test build is not mistaken for the installed release. The version the update check compares does not change.

**Fixed (1)**
- **The password name box no longer traps you on macOS full-screen apps (and no longer freezes the app anywhere).** It could appear on another Space, without focus, and as an application-modal window, so nothing could be typed, cancelled or closed except by force quitting. It now opens over the full-screen app and takes focus, closes with Esc or after a minute without an answer (the password stays saved without a name), and no longer blocks the rest of the app. The same stuck popup could happen on Windows and Linux when the box lost focus; that is fixed too.

**Also**
- Faster: a password search while locked no longer freezes the popup (the slow check runs in the background and its match joins the list), the Settings search reads the pages once instead of on every keystroke, and its outlines follow a window resize.
- Building: the commit shown in test builds is read during the build, so a commit or a branch switch no longer makes CMake configure again.

## ClipItTo 0.19.0: Check for updates, regex search, snapshots, file thumbnails, similar copies and a search help

**Privacy note first.** Until now ClipItTo made no network connection except the optional *Receive from phone* window (local network only). 0.19.0 adds one more, and only when **you** ask for it: **Check for updates**. It sends the app's version and your platform (windows, linux or macos) over HTTPS to cohenzco.com, and nothing else; the site necessarily sees your IP address. It never downloads or installs anything: if there is a newer version it opens the download page in your browser. The automatic daily check is **off by default**.

**New (6)**
- **Check for updates.** Settings › General › *Check for updates…* (and a tray item on Windows and macOS). Optional daily check in Settings (off by default; at most once a day; quiet unless there is an update; not repeated for a version you said *Later* to).
- **Regex search.** Type `re:<pattern>` in the search box (for example `re:^https?://.*\.pdf$`; `re:"a b"` with spaces; case-insensitive, `(?-i)` to switch that off). A bad or slow pattern never freezes the popup: a 0.3 s limit, and the results found so far stay.
- **Search help and `pw:`.** Typing `/?` in the search box lists everything it understands. Password search now also starts with `pw:` (as well as `p[]` or your own keyword); what you type after it is hidden.
- **Snapshots.** Save a group or a copy as a named snapshot (right-click) and restore it later, even after the history was pruned or cleared. Passwords and pictures are never included; the panic key and *Wipe everything now* also remove snapshots.
- **Similar copies.** Right-click a text copy › *Show similar copies* lists copies that match after ignoring case and spacing (or are almost the same), with a *Keep this one, delete the others* button that asks first and never touches pinned, starred, grouped or noted copies.
- **Thumbnails for copied picture files**, and files copied in Nautilus on GNOME are now recorded as file lists (log out and in after updating so GNOME loads the new extension).

**Also**
- The Windows files carry a product name and version; a Microsoft Store package (MSIX) can be built (not published yet).
- The README, install page and release pages say plainly that the Windows files are not code-signed yet; check them against `SHA256SUMS`.
- After a release, the release job asks cohenzco.com to read the new version at once.

## ClipItTo 0.18.0: paste keys for every desktop, finer password ignore rules, and a Support button

**New (3)**
- **Global paste key.** Settings › General › *Paste keys* now also offers **Ctrl+Shift+V**, used for every program that has no rule of its
  own. This is for desktops that cannot tell which program is in front (KDE and wlroots on Wayland), where per-program rules never match.
  Per-program rules and the built-in terminal list still win where the program is known. macOS always uses Cmd+V.
- **Switch the built-in "not a password" rules off one by one.** Settings › Passwords › *Password ignore* › *Edit rules…* now has a checkbox for
  each built-in kind (environment variable, file path, registry key, host and port, dotted name, URL, email address). Auto-forget now sits right
  under Password ignore.
- **Support ClipItTo.** Settings › General has a *Support ClipItTo…* button that opens a donation page in your browser. It does nothing until you
  click it; ClipItTo itself still makes no connection. The program stays free (GPL-3.0).

**Also**
- The Windows program files and the installer now carry a product name, version and publisher in their file properties (a step toward signing
  the Windows files, so Windows can show a publisher instead of "Unknown publisher").

## ClipItTo 0.17.0: pictures and text from your phone, a self-test, and a panic button

**New (3)**
- **Receive from phone.** Settings › General › *Receive from phone…* (or `clipitto --phone`) opens a window with a QR code. Scan it with your phone's
  camera: a page opens in the phone's browser with *Take a picture*, *Choose from the gallery* (several at once) and a box for typing text.
  The picture goes straight to your PC over your own Wi-Fi: ClipItTo keeps it in the history and reads its **text**, which is added as a text
  copy (*Copy text* and *Paste* in the window). Typed text arrives the same way. Works with iPhone and Android (photos are converted to JPEG
  on the phone). The address has a secret and stops working after 5 minutes (*Stop* and *Extend* in the window); only devices on your local
  network can connect, and nothing goes through any server or the internet. It is plain HTTP, so anyone on the same Wi-Fi who sees the address
  could send until it expires. The first time, Windows or macOS asks whether to allow incoming connections: allow it for private networks.
  ClipItTo only listens while that window is open.
- **Check this installation.** Settings › General › *Check this installation…* (or `clipitto --selftest`) tests what works: the capture
  backend, a real test copy, the global shortcut, paste, the history database, the settings file, the keyrings, the password chain, the GNOME
  extension, the screen-lock watcher, text recognition, translation packs, sync and more. Each line is PASS, WARN, FAIL or SKIPPED with a reason and
  what to do, and *Copy report* gives text to send when something does not work. The report never contains clipboard contents.
- **Wipe everything now.** Settings › Passwords has a button that does what the panic key does (wipes the history, locks the passwords, empties the
  clipboard), after one question. The panic shortcut and `clipitto --panic` still do not ask.

**Also**
- ClipItTo now links Qt Network all the time (for the phone window); the `.deb` depends on it, the snap may bind a network port, and the macOS
  app explains the Local Network permission.

## ClipItTo 0.16.1: Settings fixes

**Bug fixes (3), and a clearer installer**
- **Settings scroll, and the window fits the screen.** The Passwords page (with the Panic key and Auto-forget) was taller than a small screen, and
  the window had no scrolling, so its last settings were cut off. Every page now scrolls, and the window is never taller than your screen.
- **Opening Settings no longer shows the keyring note.** Settings read the sync key from the keyring even with sync off, and ClipItTo then
  explained the keyring, on Windows too, where the Credential Manager never shows a window. The key is now read only once sync is on, and
  the note appears only where the keyring can really ask you for something.
- **The rules editors open in their own windows.** Password rules, Auto-forget rules and the paste-keys programs each have an *Edit rules…*
  button and a one-line summary on the page (red when a rule is not valid), so Settings no longer grows with every rule.

**Installer (Windows)**
- The installer now says on its first and "ready" pages that it closes a running ClipItTo for you (it always did), so there is no need to quit it first.

## ClipItTo 0.16.0: sync through a folder, panic key, paste once, auto-forget, and passwords that lock with the screen

**New (6)**
- **Paste once.** Mark a copy *Paste once* (right-click or Shift+Enter menu, a toggle) and it is removed from the history right after you
  paste it from ClipItTo, and the clipboard is cleared 2 seconds later if it still holds that text (*Settings*: `paste_once_clear_seconds`,
  0 turns it off). It is an item of the **Paste as** menu, so Settings › *Paste as* decides whether it is shown in
  the menu or under *Others*, and where it goes. **Ctrl+Shift+Enter** pastes the selected copy and forgets it in one go. A small *once* tag shows on the row.
  - A password copy is pasted first, then ClipItTo asks *Delete this password copy?* every time; *No* keeps it.
  - Pinned and starred copies are never deleted, only un-marked. Pictures and grouped copies are deleted.
  - If the paste keys were not sent, nothing is deleted. After a deletion, **Undo** (the button, or Ctrl+Shift+Z) restores the copy for 10 seconds.
  - Paste once copies are left out of backups.
- **Auto-forget rules.** Settings › Passwords › *Auto-forget*: up to 8 rules that remove copies by themselves, after N days
  (optionally only text or only pictures), or after N minutes when the text contains a string you give or looks like a token, key or card
  number. Pinned, starred, grouped and password copies are never removed. Rules run at start, once a minute and when the popup opens;
  removals are silent. None are set by default.

- **Sync through a shared folder (off by default).** Settings › *Sync*: pick a folder that Syncthing, Nextcloud, OneDrive or a network share
  already syncs, and set a sync passphrase. Each PC writes one encrypted file there and merges the others' files into its own history
  (text, pictures, and pin, star, group and note state). ClipItTo makes no network connection itself, and the history database is never
  put in the folder. Passwords, copies that look like keys or tokens, and Paste once copies are never synced. `clipitto --sync` runs one
  sync. Set up one PC first and let it write its file before the second one; see [the usage guide](docs/usage.md) and
  [the design](docs/sync-design.md).
- **Panic key (off by default).** Settings › Passwords › *Panic key*: one shortcut that wipes the whole history (like *Clear everything, also
  in groups*), locks the passwords and empties the system clipboard, at once and **without asking**. `clipitto --panic` does the same and
  always works, whatever the setting says.
- **The right paste keys for each program.** ClipItTo now picks Ctrl+Shift+V for terminals (Windows Terminal, gnome-terminal, Konsole,
  Alacritty, kitty, WezTerm and others) and Shift+Insert for the Windows console, without changing your global choice. Settings › General
  has the switch and up to 16 rules of your own. It works on Windows, X11 and GNOME Wayland (with the extension: log out and in once after
  updating it); KDE and wlroots Wayland keep the global `paste_keys`.
- **Passwords lock with the screen.** The passwords now lock when the screen locks or the PC goes to sleep (Windows, macOS, and Linux with
  systemd-logind or the GNOME screensaver). On by default; Settings › Passwords has the switch.

**Changed (1)**
- **The clipboard is cleared 2 seconds after pasting a password** (it was 30). *Settings › Passwords*; 0 turns it off, up to 60 seconds. It
  only clears when the clipboard still holds the password, so a newer copy of yours is never wiped.

**Also**
- Copies from KeeWeb are treated as password-manager copies, and a few more macOS clipboard types that mean "temporary" are skipped.
- The database moves to version 11 (new tables for sync and Paste once). Older versions of ClipItTo cannot open a history file that a
  newer one has upgraded.

**Behind the scenes**
- A test-suite of about 340 new automated checks for passwords, grouping, copying from many apps, the GUI, translation and stalls
  (the performance tests found and fixed the stalls listed under 0.15.0).

## ClipItTo 0.15.0: auto grouping, and fewer stalls

**New (3)**
- **Auto grouping (off by default).** Settings › Groups has a new checkbox, *File new copies in the group they match*. When it is on,
  ClipItTo learns from what you move into your groups and files new copies in the group they match best: by a link's site and first
  folder, a path's folders, a command's first word, and the words of the text. It only uses groups you made, never creates one, and
  leaves a copy in Recent when no group clearly matches. A filed copy shows a small *auto* tag; moving it elsewhere teaches it the other
  way. Settings shows how many examples each group has, and *Forget what was learned* clears them. Passwords and pictures are never
  filed. Everything stays on your computer, in the history file.
- **Show a translation without pasting it.** The *Translate* submenu now has *Show the translation only* (the same as Ctrl+T), after the
  language pack.
- **A translation check for your own words.** `scripts/translate-check.sh` runs a list of words and sentences through your installed
  language packs and prints each result and how long it took, flagging words that come back unchanged. A starter list, with
  מכשול and about 50 Hebrew, Russian, Chinese and English lines, is in `scripts/translate-wordlist.txt`; see [Translation](docs/translation.md).

**Improvements (3)**
- **The same text with Windows and Unix line ends is one entry on Linux.** Copies are stored with LF line ends, as on Windows and macOS.
  Entries copied before this are unchanged.
- **Translation stalls.** A very long text (over 10,000 characters) is refused at once instead of tying up the translator, a stuck
  translation can be cancelled between sentences, and choosing the language pack no longer scans a huge copy.
- **Translation keeps your layout.** Leading and trailing spaces and indentation are kept, and numbers, times and links inside a text are
  left alone instead of being sent through the translator.

**Bug fixes (6)**
- **A clipboard owner that stops answering no longer freezes capture** on Wayland (KDE, Sway and others using wl-paste): ClipItTo gives
  up on it after a few seconds.
- **Restoring a backup is fast.** 3,000 copies took 9 seconds and a large history could take minutes; now 3,000 take under a second.
- **The popup no longer reads the whole history** each time it refreshes (190 ms with 50,000 copies, now almost nothing).
- **Pressing OK in Settings with nothing changed no longer touches your config file.** It used to add every setting you had never
  changed. Now the file is written only when a value really changed.
- **A language pack installed again is used straight away.** Replacing a pack kept using the old model until ClipItTo was restarted.
- **Picture search is not lost when you switch it off while a picture is being read.** Such a picture used to be marked "read, nothing
  found" and was never indexed again after the setting was back on.

## ClipItTo 0.14.2: password rules, a diagnostic log, and fixes

**New (3)**
- **Your own password rules.** Settings › Passwords › *Password rules*: up to 5 rules, each a length (6 to 256 characters),
  minimum counts of lower case, upper case, digits and symbols, and *digits at the end*. A single-line copy that fits a rule is kept as
  a password copy (for example 6 lower case letters and 2 digits at the end). A *Try it* box tests a sample; it is never saved or logged.
- **A diagnostic log for troubleshooting.** Settings › Passwords has a checkbox, *Write a diagnostic log*, and `clipitto --verbose`
  does the same for one run. It writes a private, rotating `debug.log` in the data folder (never the contents of a copy).
  `clipitto --status` also says why password copies are or are not being kept.
- **Ubuntu 26.04 `.deb`.** The release now has a separate `.deb` for Ubuntu 26.04 next to the one for 24.04.

**Improvements (2)**
- **The Number menu is grouped by base:** the *Read as hex* items together and the *Read as decimal* items together.
- **A single copied file path is shown in full** in the list, not only its file name.

**Bug fixes (1)**
- **A translation that takes too long is cancelled** (`translate_timeout`, 5 seconds by default, 1 to 10), so it can no longer leave the
  app stuck.

(Earlier in 0.14.1, not yet released: the popup opens from the top of the list, and the password name box comes to the front.)

## ClipItTo 0.14.1: 2 bug fixes

**Bug fixes (2)**
- **The popup opens from the top of the list.** With Pinned copies above Recent, the popup could open scrolled down so that only Recent
  showed; Pinned and the Groups row are visible again.
- **The password name box comes to the front.** The box that asks for a name after a password was copied (or marked) now stays on top
  and takes the keyboard focus, so you can type the name; it was able to open behind other windows and grab focus from all of them.
  It also closes itself after a minute (the copy keeps its default note), so it can never hold the app waiting.

## ClipItTo 0.14.0: 1 bug fix, 3 improvements

**Bug fixes (1)**
- **The name box opens after a copy becomes a password.** With *Ask for a name* on, moving a copy to the Passwords group or choosing
  *Mark as password* now asks for a name, as a password captured from a password manager always did.

**Improvements (3)**
- **Paste as › Number: the bits of a number.** For a number such as `0x123`, the Shift+Enter (and right-click) *Paste as* menu shows
  which bits are set, counting from 0 and highest first (`8 5 1 0`). Text with a `0x` prefix or hex letters is read as hex; digits only
  is read both ways. Numbers over 64 bits are ignored.
- **Paste as › Number: hex, decimal and bits.** The same *Number* submenu pastes the number in the other base (a hex number as decimal,
  a decimal one as hex, an ambiguous one as both) and as bits padded to whole bytes (`2c` becomes `00101100`).
- **Passwords that no password manager marked.** Settings › Passwords has a new checkbox, *Keep copies that look like generated
  passwords as password copies*, **off by default**. A copy from a browser's password field (which sets no marker) that looks like a
  generated password is then kept as a password copy, with the note "Looks like a password". It can wrongly catch ordinary text, which is
  why it is off by default; it needs a master password or *Use without one…*.

## ClipItTo 0.13.0: 1 bug fix, 3 improvements

**Bug fixes (1)**
- **Ctrl+G, Ctrl+S and Ctrl+P work from the search box.** The popup opens with the cursor in the search box, where only Ctrl+E
  worked; the group, star and pin shortcuts did nothing until you moved into the list. They now act on the copy selected below.

**Improvements (3)**
- **Paste with formatting.** When a copy has formatting (bold, links, lists, tables, headings), ClipItTo also keeps its formatted
  version, and Shift+Enter › *With formatting* pastes it as it was, with the plain text alongside. Plain paste is still the default
  and is what Enter does. Settings › *Keep formatting of copied text* turns it off and deletes what was kept; copies marked by a
  password manager never keep any. On GNOME, log out and in once so the updated extension is used.
- **Colours and files in the list.** A copy that is one colour (`#ff8800`, `rgb(255, 136, 0)`...) shows a swatch of it. A list of
  files shows a file icon and the names, and files copied in Windows Explorer or macOS Finder are recorded as their paths. The files
  are never opened or read.
- **Show as QR code.** Right-click a text copy › *Show as QR code…* shows it as a QR code to scan with your phone (a link, Wi-Fi
  details, a short note). It is drawn on your computer and goes nowhere else; about 2,900 characters fit. Not offered for passwords.

## ClipItTo 0.12.0: 1 bug fix, 2 improvements

**Bug fixes (1)**
- **The popup starts on the newest copy.** With the "Unsaved history" start focus the selection now lands on the top of Recent (it
  could land on a saved copy), or on the top search result. Search results of every kind are listed newest first.

**Improvements (2)**
- **Search inside pictures.** ClipItTo reads the text in each copied picture in the background, on your computer, and keeps it with
  the picture, so typing a word finds the screenshot that shows it (also together with `img:`). Pictures copied before are read a few
  seconds after the start. Settings › *Search inside pictures* turns it off and deletes the text that was read.
- **The keyring is asked only when needed, and says why.** The key that recognises a copied password is read from the keyring the first
  time a password is copied or searched, not at every start, and a notification says what ClipItTo is asking for before the keyring
  may show its own unlock window. `clipitto --status` has a new `keyring` line.

## ClipItTo 0.11.0: 3 bug fixes, 1 improvement

**Bug fixes (3)**
- **The Windows installer can replace a running ClipItTo.** It asked the app to quit and waited one second; a daemon that was busy (for
  example with a stuck translation) stayed, and the installer failed with "file in use" until the user ended `clipitto-daemon.exe` by hand.
  The installer (and the uninstaller) now ask it to quit, wait up to five seconds, and then end it.
- **ClipItTo always exits when told to.** The daemon now ends five seconds after a quit request even if a worker thread cannot be
  stopped (a translation stuck in the engine used to keep the process alive).
- **ClipItTo has an icon on Windows.** The Start menu, search and shortcuts showed a blank white window. The programs and the installer now
  carry the ClipItTo icon (Windows may take a moment, or a restart of Explorer, to refresh its icon cache).

**Improvements (1)**
- **Paste as has an *Others* submenu.** The Shift+Enter menu ends with *Others*, listing the items you unticked in Settings › Paste as
  (turn it off with *Show the other items in the menu*). Shift+Enter now opens the menu with its first item selected, so one Enter picks it.

## ClipItTo 0.10.0: 2 bug fixes, 2 improvements

**Bug fixes (2)**
- **Ctrl+T and the translation hints no longer look like an error.** They used the warning box (yellow sign, system beep). They now appear in a
  quiet window, and a translation has a **Paste** button.
- **A translation that gets stuck no longer leaves the popup stuck** (reported on Windows for a Hebrew word; not reproduced on Linux).
  The popup stops waiting after 30 seconds and says so, the engine uses one thread, a second translation no longer waits behind a stuck
  one, and `translation/translation.log` in the data folder records times and sizes (never the text) to find the cause.

**Improvements (2)**
- **Choose and order the Shift+Enter menu.** A new *Paste as* tab in Settings lists the items for text and for pictures: tick, move up and
  down (or drag), and reset to the default. The right-click *Paste as* submenu follows the same list.
- **Moving a copy into the Passwords group makes it a password copy** in one step (it needs a master password; without one the move is
  refused). *Mark as password* stays for copies that should keep their place.

## ClipItTo 0.9.4: 4 bug fixes, 3 improvements

This is the first release since 0.9.1. The versions 0.9.2 and 0.9.3 were tagged but never published (their builds ran into
GitHub's storage limits), so everything since 0.9.1 is here.

**Bug fixes (4)**
- #58 **Ctrl+E adds or edits a note straight from the search box**, where the popup starts.
- #59 **A single word is no longer translated twice** ("hello" gave "שלום שלום"): for one to three words the first
  candidate that doesn't repeat itself is taken.
- #61 **Searching a word with several matches** selects the newest unsaved match when the start focus is "Unsaved history".
- #62 **Groups show on the first open after login** (they were scrolled out of sight until you pressed Up).

**Improvements (3)**
- #70 **Ctrl+E edits the copy itself, not only its note**: a Note box and a Text box. Saving the text keeps the note, group,
  star, pin and place in Recent; when the edited copy is the newest, the system clipboard is updated too and a notification says so.
- #60 **Ctrl+T shows a translation without pasting it**, and the model's output for a short text is capped by the text's length.
- #74 **F2 renames**: the selected group (folder) or, on a copy, its note.

**Behind the scenes**
- The CI builds macOS on `macos-15` (GitHub is retiring `macos-14`), uploads build files only for release tags and keeps them
  3 days, and skips the checks that need a public repository while the repository is private.

## ClipItTo 0.9.3: 0 bug fixes, 1 improvement

**Improvement (1)**
- #70 **Ctrl+E edits the copy itself, not only its note.** One dialog with two boxes: the Note, and the Text (multi-line). A picture or a password copy has only the Note. Saving the text keeps the note, group, star, pin and the place in Recent. It refuses empty text, text over the size limit and text that is already another copy. When the edited copy is the newest, the system clipboard is updated as well and a notification says so.

**Also in this release**
- The 0.9.2 fixes (4 bug fixes, 1 improvement; see the notes of 0.9.2), if 0.9.2 was not published on its own.
- CI: build files are uploaded only for release tags, so pull-request runs no longer use up the free storage quota.

## ClipItTo 0.9.2: 4 bug fixes and 1 improvement

**Bug fixes (4)**
- #58 **Ctrl+E now adds or edits a note straight from the search box**, where the popup starts. Before, it did nothing until you moved down and up.
- #59 **A single word is no longer translated twice**: "hello" gave "שלום שלום" and "שלום" gave "Peaceful peace." because the model was trained on sentences. For one to three words the first candidate that doesn't repeat itself is taken.
- #61 **Searching a word with several matches** now selects the newest unsaved match when the start focus is "Unsaved history" (it used to pick the best-ranked one, often the second entry).
- #62 **Groups show on the first open after login** (they were scrolled out of sight until you pressed Up).

**Improvement (1)**
- #60 **Ctrl+T shows a translation without pasting it**, and the model's output for a short text is now capped by the text's length, so it can't run on for hundreds of pieces.

Also: the CI keeps build files only a day on branches and PRs, so the free storage quota stops filling up (#67).
