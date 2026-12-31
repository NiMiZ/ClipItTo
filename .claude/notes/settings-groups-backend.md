# Settings, groups, storage, backup (backend)

## Storage (`src/core/db`)
SQLite3 Multiple Ciphers (optional encryption, key in system keyring), WAL, `secure_delete`, FTS5
trigram. Migrations `src/core/db/migrations/001..006_*.sql`; each new one must be added to
`qt_add_resources` in `src/core/CMakeLists.txt` and `tst_migrator` expects the schema version (10 now).
- 006: `groups.hide_from_recent`, `clips.off_recent`, `meta(key,value)`.
- 005: `clips.secret`, `clip_secrets(sealed)`, `vault`. 004: images (content = label).
`Repository` (+ `Stmt`/`Db`/`Transaction` wrappers) is the only SQL user. Key methods:
`recent(limit, unsavedOnly)`, `recentUnpinned`, `takeOffRecent`, `countRecent`, `clearRecent`,
`setGroupHiddenFromRecent`, `setFavoritesHiddenFromRecent`, `allEntries`, `findByHash`,
`restoreFiling(id, created, lastUsed, note, group, favorite, offRecent)`, `offRecentIds`,
`placeGroupLast(path)`, `setIgnoreCase/ignoreCase/textHash`, `setSecretsPerNote`, `hasSecret(match,note)`, `findSecrets`.

- 009: auto grouping: `clips.auto_filed`, `auto_examples(group_name, examples)`, `auto_tokens(group_name, token hash, weight)`.

- 010: `clips.paste_once` (Paste once, roadmap 17).
- 014 (1.4.1, speed): `clips_au` fires only on a real change (the ingest upsert always writes `content`); `idx_clips_lastused` and
  the partial `idx_clips_filed` (is_saved = 1). Columns after `content` (`last_used`, `group_name`, `is_favorite`...) cost reading
  the whole text of a long copy, so list, count and search queries pick ids from these indexes first and read the rows after.
  Removing the indexes breaks the statements that name them (`INDEXED BY`).
- 013: `clips.snippet` (roadmap 3); `clips_meta` stamps it as filing, so it syncs (`s` in an item, absent before 1.4.0).

## Paste once (`paste_once_clear_seconds`, roadmap 17)
Flag `clips.paste_once`, `Entry::pasteOnce`, `HistoryModel::PasteOnceRole` ("once" tag in `HistoryDelegate`). Enter on a marked copy or
Ctrl+Shift+Enter (`PopupWindow::onceActivated`) -> `Daemon::pasteEntry(entry, once)` writes it (text via `ClipboardWriter::setPassword`,
pictures `setImage(..., once)`), `pasteIfWanted(done)` says whether the keys went out; only then `PopupWindow::consumePasteOnce(id)`:
pinned/starred -> mark removed + flash; password copy -> `m_deletePassword` prompt every time; else `Repository::snapshot` +
`forgetNow` (secure delete + checkpoint) and a 10 s Undo (`m_undo`, button, Ctrl+Shift+Z, `restore`). The clear timer is
`Daemon::m_clearPassword` shared with passwords; `ClipboardWriter::clearPasted()` (picture pending state: `ClipFilter::ownImagePending`).
Backup export skips once copies, import ignores `once` items. Tests: `tst_pasteonce`.

## Auto grouping (`AutoGroup.{h,cpp}`, roadmap 16, `auto_group`, off by default)
Tokens (hashed words + URL host/domain/folder, path folders, command word) -> `Model` snapshot (`Repository::autoModel`,
cached, reset by learn/forget/rename/delete). Learning is in `Repository::setGroup` only while `setAutoGrouping(true)`;
a move of an `auto_filed` copy is a correction (weight 3, old group -3). `CapturePipeline::autoFile` classifies on a
worker (QtConcurrent) and `Repository::setAutoGroup` files it (unsaved, existing group, never creates one) -> signal
`autoFiled`. Never for secrets/pictures. Seeds once from copies already in groups (`meta.auto_seeded`; Forget sets it).

## Auto-forget (`AutoForget.{h,cpp}`, roadmap 18, `auto_forget`, none by default)
Rules as strings (`age 30d [text|picture]`, `match 5m contains "x"`, `match 5m token|key|card|secret`), max 8.
`autoforget::Pruner` (owned by `Daemon`) runs at start, every `autoForgetIntervalMs` (60 s), on popup `aboutToShow`
and on rule change: `Repository::forget` deletes age cuts + matched ids, at most 100 per run (`hasMore()` -> rerun
in 100 ms), scrub (FTS optimize + WAL checkpoint) when done. Only `is_saved=0 AND secret=0`; pattern scan reads at most
500 copies/4 MiB per run, remembers non-matches by (id, hash). Silent; debug log count only. By app: `app_rules`.

## Program rules (`AppRules.{h,cpp}`, `app_rules`) and `paste_once_codes`
Applied in `CapturePipeline::process` when the copy arrives; the program name is never stored. `once` -> `paste_once`; `forget Nm` ->
`clips.forget_at` (migration 015; `Pruner::run` deletes what is due, also with no auto_forget rule; trigger `clips_keep` clears it on
pin/star/group/password); `password` -> verdict Sensitive. Set only on a NEW copy; the same text copied again from a program without a
rule clears `forget_at`. Such copies are not exported, synced or auto-grouped. Backends look the program up only while
`setReadSource` is on (Qt backend: `clipboardSourceApp`; GNOME extension always sends it; wl-paste cannot).

## Groups and stars
Path syntax `Work/Servers` (missing groups created, `GroupPath`). Groups ordered manually (Alt+Up/Down,
new ones last). Star = Favorites (limit `favorites_limit`, 1-20) when ungrouped; in a group up to 10, listed
first; moving into/out of a group carries the star. Pinned max 10 (`saved_cap` shows 15). Pinned/starred/
grouped are never pruned (`max_history` prunes unsaved; `max_images` separate).

## Duplicates
One copy per `content_hash`; re-copy bumps it. `ignore_case` (off): hash of `toCaseFolded()`, newest wording
kept (ingest updates `content`); turning it on/off re-hashes in one transaction and merges duplicates into
the most recently used (note/group/star/pin moved over if survivor lacks them); mode in `meta('ignore_case')`.
Passwords: one copy per keyed match hash `secret:<hex>`; with `passwords_per_note` the hash is
`secret:<hex>:<random>` and `hasSecret(match, note)` / `findSecrets` find same-password-same-note.
Known caveat: rename a note, re-copy from source app => new copy.

## Config (`Config.{h,cpp}`, `data/config.example.toml`, `SettingsDialog`)
TOML via toml++, user comments/layout preserved on save. Hot reload with `clipitto --reload`
(`Daemon::reload` re-applies setIgnoreCase/setSecretsPerNote). Removed key: `passwords_in_recent`
(now a Passwords-group rule set in `SettingsDialog::accept`). New keys must go in Config.cpp load+save,
config.example.toml, SettingsDialog (init-list order must equal declaration order: -Werror=reorder in CI),
and tst_config/tst_settings. Settings pages (sidebar, see the "Settings window" section below): General, History & storage, Popup & pasting, Groups, Passwords, Backup, Sync, Paste as, Translation.

## Backup (`Backup.{h,cpp}`, Settings > Backup)
JSON `{format:"clipitto-backup", version:1}`: copies (text; images base64), pins, stars, groups (with order,
`hide_from_recent`), notes, `off_recent`, settings as TOML. Parts: copies / settings / both (import asks
when both). Master password (if set) is asked first for export and import. Password copies are boxed with a
key from Argon2id(64 MiB x3, salt in file) of the master password + "check" verifier -> machine-independent,
re-sealed to the importing PC's vault (it needs its own master password). Import skips copies already
present (`repo.textHash`, `hasSecret`), places new groups last in file order. Settings import keeps local
hotkey, backend, encrypt_history, windows_hello. File written owner-only via QSaveFile. Tests: `tst_backup`.
Only exercised on Linux; format is plain JSON so cross-OS should work.

## Sync through a folder (`Sync.{h,cpp}`, `daemon/SyncService.*`, roadmap 13, `sync_enabled`, off by default)
Design and limits: `docs/sync-design.md`. One encrypted file per device (`<id>.clipitto-sync`) in a folder the user syncs;
the live DB is never there. Key = Argon2id(sync passphrase, shared salt), kept as salt+key in the keyring entry `sync-key`
(not the master password; the passphrase is never stored). Migration 011: `clips.meta_changed`, `sync_tombstones`
(triggers; `meta` sync_on / sync_applying / sync_share_deletes / sync_device_id / sync_fingerprint). `Collector` (own copies,
batches) -> worker encodes + `writeAtomic` (temp, fsync, rename, retry); `readFolder` (worker) -> `Merger` (batches of 25 on
the GUI thread, one transaction each; newest `meta_changed` wins as a set; tombstone deletes unless the local copy is newer).
Never exported: password copies, paste_once; secret-looking deletions leave no tombstone hash. Config keys `sync_*` are all
bound to Settings controls (tst_gui_general). `clipitto --sync` = ControlChannel `syncRequested`. Tests: `tst_sync`
(format, crypto, merge, StallWatchdog), `tst_syncservice` (two PCs, folder gone, keyring), Settings/daemon/ipc/migrator tests.

## Build/CI facts
Presets: debug, asan, deb, release, windows, macos, macos-release. CI jobs: linux ASan -Werror, .deb, windows
MSVC, macos, appimage, snap, install checks, release (tags only). Lambdas with QVERIFY must have explicit
return type (MSVC/clang). Stacked PRs: a PR stacked on a branch that already merged lands in the dead branch.

## Paste keys per program (`PasteKeys.{h,cpp}`, roadmap 8, `paste_keys_per_app` on, `paste_keys_apps` up to 16)
`pastekeys::choose(global, perApp, userRules, PasteTarget)`: user rules, then `builtInRules()` (terminals; Windows consoles
shift+insert), then `paste_keys`. `PasteTarget` is Unsupported / Unknown / Known(ids): ids are names only (exe base name +
window class on Windows `SyntheticPaste.cpp`; WM_CLASS instance+class on X11, unsupported on a Wayland session; GNOME
extension `FocusedApp` D-Bus method -> `GnomeShellIntegration::pasteTarget`; macOS unsupported, always Cmd+V; KDE/wlroots
unsupported). Remembered at popup `aboutToShow` (`rememberPasteTarget()` + `DesktopIntegration::rememberPasteTarget`), used in
`Daemon::pasteIfWanted` (`DaemonOptions::pasteTarget` is the test hook next to `syntheticPaste`).
Windows and macOS also follow which other program was in front last (`watchPasteTarget()`, from main.cpp only), so a popup that
stayed open, or was opened from the tray, pastes into the right one; `isPassingWindow()` lists the Windows parts that never
count (taskbar, Alt+Tab, Windows Hello). Windows sends the keys only when that window is really in front, else a notice. Debug log: the matched rule only.
`paste_keys` is the global fallback: ctrl+v | shift+insert | ctrl+shift+v (for desktops that cannot tell the program, KDE/wlroots); rules and built-in terminals win where the program is known. Settings: Popup & pasting page "Paste keys:" combo and the editor; `updateOkButton()` is
shared by the three rule editors (password, auto-forget, paste keys). Tests: `tst_pastekeys`, plus config/settings/daemon/dbus.

## Settings window (sidebar + search)
`SettingsDialog`: a `QListWidget` sidebar (`sidebar()`) drives a `QTabWidget` whose tab bar is hidden (`tabs()`; tests and code
still use tab indexes/`tabText`, `pageIndex(title)` finds one), inside a `QStackedLayout` that swaps the pages for the search
results. Pages: General (look/start, help and support, updates), History & storage (what is kept, pictures, privacy), Popup &
pasting (the popup, pasting), Search (`createSearchPage`: scope, and the rows of `searchhelp::rows`), then Groups, Passwords, Backup, Sync, Paste as, Translation (only when language packs are
offered). A page is added with `addPage` in the constructor; add its widget to `m_pages` via `addPage` so search sees it.
Search (`updateSearch`, `searchEntries`) walks each page: group titles, a label + its buddy (name = label, text also holds the
buddy's tooltip), buttons/boxes with text, notes. Hidden widgets are skipped (the update section is hidden by `setUpdates` in the
Store build). Set a buddy on a label whose field is a layout (see Shortcut:) or the setting is found only by its label. Enter in
the box / results / sidebar is swallowed (it would press OK); Esc clears the box before closing (`keyPressEvent`).
Highlights are small painted outline widgets (`SearchOutline`, object name `searchHighlight`) parented to the page; on the page's Resize they are moved, not remade. The search reads the pages into `m_index` once when a search starts (case-folded text), not per keystroke; emptying the box or `setUpdates` drops it, and only matches are checked for still being shown.
