# AI tools and scripts (1.6.0)

Owner's rule (2026-12-19): **passwords are off limits for an AI tool. It can ask for a password and say where to paste
it; the user pastes it themself if they think it is the right place.** An earlier idea (the app pastes a password for
the tool into a "protected" field) was rejected: a tool that drives a browser can open its own page and read the field.

## What exists
- Setting `ai_access` (off by default), Settings > General > *AI tools and scripts*: the checkbox and *Create the AI
  guide file…* (`SettingsDialog::saveAiGuide`, same text as `clipitto --ai-guide`).
- CLI: `--list`, `--search`, `--get`, `--copy`, `--ask-password` (+ `--count`, `--where`), `--ai-guide`. All go out as
  one control-channel method, `Assistant(command, args)` → `{ok, json | error}` (D-Bus XML + `DbusControlChannel`,
  `LocalControlChannel::dispatch`).
- Logic: `src/core/AiAccess.{h,cpp}` (`ai::handle`, `ai::guide`, `ai::cleaned`). Daemon hooks:
  `Daemon::copyForAssistant`, `Daemon::showPasswordRequest`.

## Rules to keep
- Off means only `guide` answers.
- `Entry::secret`, `Entry::pasteOnce` and any text that `secretscan` takes for a key or a generated password are never in
  an answer: not listed, not found (their notes neither), not read, not copied. Every new command must go through
  `offLimits()`; `copyForAssistant` checks secret and Paste once again because it writes.
- Their ids answer exactly like unused ids (`noSuchCopy()`), and lists are filled past them (`visible()`), so a tool
  cannot count or locate them.
- `ai_access` going on through the file (not the Settings window) shows a notification (`Daemon::reload`); going off
  applies at once even while Settings is open (`Daemon::reloadConfig`).
- The notification puts ClipItTo's words first and the tool's words last, in quotes, short (40 + 90 characters) and
  without `<`, `>`, `&`; at most one in ten seconds.
- `--ask-password` is a notification only. It never unlocks, searches, copies, pastes, or opens the popup (a paste
  from the popup goes to the window in front, which may be the tool's own).
- The tool's words (`name`, `where`) are untrusted: cleaned to one line and cut (`ai::cleaned`), shown, never logged.
- Log lines say that a request came and which kind, never its arguments or a copy's text.
- Any program running as the user can call these while the setting is on (same trust as `--panic`, `--ingest`).
- No `--paste`: the CLI's caller is in front, so a paste would go to the caller.

## Tests
`tst_aiaccess` (the rules, against a real history), `tst_daemon::aiAccessIsOffByDefaultAndPasswordsStayOffLimits`,
`tst_localipc::cliAssistantOptionsReachTheProvider`, `tst_dbus::cliAssistantIsRefusedWhileOffAndPrintsTheGuide` (Linux),
`tst_config::aiAccess`, `tst_settings` (page, tooltip, guide file).
