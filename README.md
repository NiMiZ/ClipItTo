# ClipItTo
Clipboard manager with history, groups and favorites for Linux, Windows and macOS

Press a shortcut, type a few letters, press Enter: the clip (text or picture) is back on
your clipboard.

| Your system | Get it | Details |
|---|---|---|
| **Ubuntu 24.04+** | `curl -fsSL https://github.com/NiMiZ/ClipItTo/releases/latest/download/install.sh \| sh` | [Linux](docs/install.md#linux) |
| **Other Linux** | AppImage or Snap from the [latest release](https://github.com/NiMiZ/ClipItTo/releases/latest) | [Linux](docs/install.md#linux) |
| **Windows 10/11** | `irm https://github.com/NiMiZ/ClipItTo/releases/latest/download/install.ps1 \| iex` in PowerShell | [Windows](docs/install.md#windows-1011) |
| **macOS 11+** | `ClipItTo-<version>-macos.dmg` from the [latest release](https://github.com/NiMiZ/ClipItTo/releases/latest) | [macOS](docs/install.md#macos-11) |

Windows files: the installer and program files are **not code-signed** (the Microsoft Store version is), so Windows shows "Unknown publisher". Check a download against `SHA256SUMS` (the install script does this for you); see the [code signing policy](README.md#code-signing-policy).

The default shortcut is **Ctrl+Alt+V** (**⌘⌥V** on a Mac).

## What it does

What's new in each version: [CHANGELOG.md](CHANGELOG.md). Every feature in detail: [Using ClipItTo](docs/usage.md).

**Find and paste**
- **History** of text and pictures. Press the shortcut, type a few letters, press Enter: the copy is pasted into the
  window you came from. The shortcut is yours to choose (on Windows it can use the Win key).
- **Search** by text, note, group, and the text inside pictures. Filters next to your words: `img:` `text:` `pin:`
  `star:` `group:work` `note:todo` `today:` `since:3d`; `re:` for a regular expression; `/?` lists them all.
- **Paste as…** (Shift+Enter) changes the text for this paste only: UPPER / lower / Title case, trim, one line, JSON
  pretty or minified, URL and Base64 encode or decode, a number in hex, decimal or bits, text typed with the **wrong
  keyboard layout** (`xccv` → `סבבה`), or **with formatting** (bold, links, tables) as it was copied. You choose and
  order the items.
- **Quick paste**: the latest copies wear a small number, and **Ctrl+1 … 9** pastes by it. Choose the keys, how many copies
  (1 to 9), and whether the latest, pinned or starred ones are numbered, or turn it off.
- **Snippets**: a copy that fills in `{date}`, `{time}`, `{clipboard}` or a value it asks for, when you paste it.
- **Paste once** (Ctrl+Shift+Enter): paste a copy and forget it.
- **Edit** a copy's text and note (Ctrl+E); **notes** give a copy a readable title.
- **Paste keys per program**, and Shift+Insert for programs that want it.
- **QR code** of a copy, to open it on your phone; **similar copies** finds near-duplicates and deletes them in one go,
  with Undo.
- Colours show a swatch, copied files show their names, and picture files a thumbnail.

**Keep what matters**
- **Pin** up to 10 copies to the top, **star** copies into Favorites, and file copies into your own **groups** and
  sub-groups, by hand or by **auto grouping** rules. Pinned, starred and grouped copies are never pruned; deleting a
  group moves its copies to the parent group or back to the top of Recent.
- **Snapshots** keep a set of copies to bring back later.
- **Recent** shows the unsaved history; each group decides whether its copies show there too. Each text is kept once: copying it again moves it to the top.
- **Auto-forget** rules delete copies on their own: older than N days, containing a text, or looking like a secret (a token, a key, a card number).
- **Clear** the history, with or without groups.

**Pictures and translation**
- **Pictures** are kept with their own limit. The text in them is read on your computer, so a word finds the
  screenshot that shows it, and *Paste text from picture* pastes that text.
- **Offline translation** of a copy or of the text in a picture, with language packs you add (Chinese ⇄ English,
  Hebrew ⇄ English and more). **Ctrl+T** shows the translation without pasting it.
- **Translate selected text in any program**: select text anywhere, press your shortcut, and read the translation (Paste
  puts it in place).

**Passwords and privacy**
- **Password copies** marked by password managers are skipped, or kept only encrypted behind a **master password**
  (Windows Hello, Touch ID or a fingerprint can unlock them). Find them with `pw:`; a pasted password leaves the clipboard; they lock with the
  screen. Generated passwords and your own password rules can be kept the same way; paths, URLs and texts you list are never taken for passwords.
- **New password**: `Ctrl+N` makes a strong random one and keeps it encrypted, under a name you give it.
- **Encrypted history** on disk (optional).
- **Panic key**: one shortcut deletes the whole history, locks the passwords and empties the clipboard, at once. With
  sync on, the other computers delete the same copies.
- **Ignore while gaming** (Windows): copies made while a game runs are not recorded.
- **Private:** no cloud, no telemetry, and no network use unless you ask: [Check for updates](docs/usage.md#check-for-updates) (only when you click it) or [Receive from phone](docs/usage.md#send-a-picture-or-text-from-your-phone) (local network only, a few minutes, off until you start it), or you pair an [Android phone](docs/usage.md#your-copies-on-an-android-phone) (local network only, encrypted).

**Your copies, everywhere you are**
- **Backup** of copies, groups, settings and (encrypted) password copies to one file, and import it on another computer.
- **Sync between your PCs** through a folder you already sync (Syncthing, Nextcloud, OneDrive, Dropbox...), encrypted with a passphrase;
  ClipItTo has no network of its own.
- **Receive from phone**: send a picture or text from your phone's browser over your own Wi-Fi.
- **ClipItTo for Android**: your text copies and passwords on your phone, fetched straight from your computer at home; a password
  opens with your fingerprint, face or PIN.
- **Linux** (X11, and Wayland with the GNOME extension), **Windows 10/11** (installer or Microsoft Store) and
  **macOS 11+**. Light and dark themes.
- **Check for updates** when you click it (Settings, or the tray menu); **Check this installation** and a diagnostic log with a viewer (no clipboard contents)
  when something doesn't work.

## Keys

| Key | Action |
|---|---|
| type | filter history |
| `↑` / `↓`, `Enter` | move, copy the entry back and paste it into the window you came from |
| `Ctrl+1` … `Ctrl+9` | quick paste: paste the copy with that number; the history keeps its order |
| `Shift+Enter` | paste as…: upper / lower case, JSON pretty, URL or Base64 encode, wrong keyboard layout (`xccv` → `סבבה`), and more |
| `Ctrl+Shift+Enter` | paste once: paste the copy and forget it (see *Paste once* in the usage guide) |
| `Ctrl+S` / `Ctrl+P` | star / pin |
| `Ctrl+G` / `Ctrl+E` | set group / edit note and text |
| `F2` | rename the group, or edit the note of the copy |
| `Del` | delete (or take it off Recent) |
| right-click | the same actions in a menu |
| `img:` `pin:` `star:` `group:x` `since:3d` | search filters, next to your words |
| `re:^https?://.*\.pdf$` | regular-expression search (stops after 0.3 s; see [usage](docs/usage.md)) |
| `pw: ` or `p[] ` + text | search inside your password copies (typed text is hidden; see [passwords](docs/passwords.md)) |
| `/?` | list what the search box understands |
| `Ctrl+,`, `Esc` | settings, close |

## More

| | |
|---|---|
| [Installing](docs/install.md) | `.deb`, AppImage, Snap, Windows installer, macOS app: all the steps |
| [Using it](docs/usage.md) | groups, stars, pins, Recent, duplicates, backup, pictures, settings |
| [Encryption and password copies](docs/passwords.md) | how they are protected, what isn't covered |
| [Translation](docs/translation.md) | offline translation of text and of text in pictures (Chinese ⇄ English, Hebrew ⇄ English, ...) |
| [Capture per session](docs/platforms.md) | Wayland, X11, Windows, and the GNOME extension |
| [Building from source](docs/building.md) | Linux, Windows, macOS |
| [config.example.toml](data/config.example.toml) | every setting, with comments |

**Donate.** The app is free and GPL-3.0 licensed; donations are optional (the Sponsor button on this page, or
*Settings › General › Donate…*).

**Support.** Write to **support@cohenzco.com** (*Settings › General › Contact support…* opens the e-mail for you), or open an
[issue](https://github.com/NiMiZ/ClipItTo/issues).

## Privacy

Your clipboard history stays on your computer. ClipItTo has no cloud sync, no accounts and no telemetry,
and it makes no connection to the internet unless you ask for one: only when you click
[*Check for updates…*](docs/usage.md#check-for-updates) (or turn on the automatic check in Settings, which is off by default) it
sends one request to `cohenzco.com` that contains the ClipItTo version number and your system (`windows`, `linux` or `macos`),
and nothing else: no clipboard data, no id, no cookies. The server necessarily sees your IP address, as any web server does.
Nothing is downloaded or installed: if a newer version exists you can open its download page. Two things listen on a network, both
only for connections from your own local network and both off until you use them:
[Receive from phone](docs/usage.md#send-a-picture-or-text-from-your-phone), only after you open its window and for 5 minutes at a
time, and the link to a [paired Android phone](docs/usage.md#your-copies-on-an-android-phone), encrypted, as long as a phone is paired. Copies, notes, groups and settings
are stored only in local files under your user account (`~/.local/share/clipitto/` and
`~/.config/clipitto/` on Linux, `%LOCALAPPDATA%\clipitto\` and `%APPDATA%\clipitto\` on
Windows), readable by your account only; turn on [encryption](docs/passwords.md#encrypted-history) to
protect them at rest as well. The daemon, the CLI and the GNOME extension talk to each
other over your session's D-Bus or a local socket, never over the network. Logs never
contain clipboard contents. Copies that password managers mark as secret are skipped, or kept
only encrypted once you set a [master password](docs/passwords.md#password-copies). The *Donate…* button in Settings only opens a web page in your browser when you click it; ClipItTo itself makes no connection. To erase everything, quit ClipItTo and delete those folders.

## Code signing policy

The Windows release files (`ClipItTo-<version>-setup.exe`, `clipitto.exe`,
`clipitto-daemon.exe`) are **not code-signed**, and Windows warns about an unknown publisher.
The Microsoft Store version is signed by the Store; install that one to avoid the warning.
Each release lists SHA-256 checksums in `SHA256SUMS`, and the install script checks them.

- Releases are built only by this repository's GitHub Actions workflow
  ([ci.yml](.github/workflows/ci.yml)) from the tagged source; nothing is built or signed on a
  personal machine.
- Committers and reviewers: [NiMiZ](https://github.com/NiMiZ)
- Approvers (who start a signed release): [NiMiZ](https://github.com/NiMiZ)

Privacy policy: this program will not transfer any information to other networked systems
unless specifically requested by the user or the person installing or operating it. See
[Privacy](#privacy).

## License

Copyright (C) 2026 NiMiZ

ClipItTo is free software: you can redistribute it and/or modify it under the terms of the GNU
General Public License, version 3, as published by the Free Software Foundation. It is
distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the
implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE)
for the full text, and [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) for the components it
uses and their licenses.
