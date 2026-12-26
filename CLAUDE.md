# Clipboard History Manager

C++20, Qt 6 (Widgets), CMake. Targets Windows 10+ and Linux (X11 and Wayland).

## Layout
- `src/core/` platform-independent history logic (dedupe, storage, search). No OS headers here.
- `src/platform/` `ClipboardBackend` interface plus `clipboard_win.cpp`, `clipboard_x11.cpp`, `clipboard_wayland.cpp`.
- `src/ui/` Qt widgets: tray icon, history popup, settings.
- `src/phonelink/` the encrypted link to the Android app; no Qt, compiled on both sides. `android/` (Kotlin) and `ios/` (Swift) are the apps, each with its own version.
- `tests/` unit tests against a fake backend.

## Build
- `cmake --preset debug && cmake --build --preset debug`
- Windows: `cmake --preset windows && cmake --build --preset windows`
- Tests: `ctest --preset <preset> --output-on-failure`

## Rules
- Never log clipboard contents.
- Content marked by password managers is never stored in clear: it is skipped, or, once a master password is set, kept only as a sealed password copy (see the clipboard-backends skill). Backends read its text only while password copies are kept.
- Use the build-runner agent for builds, and the privacy-reviewer agent after touching capture, storage, or logging.

## Working notes (read when touching these areas)
- `.claude/notes/display-and-search.md` — popup, Recent rules, search
- `.claude/notes/settings-groups-backend.md` — storage, groups, duplicates, config, backup, CI facts
- `.claude/notes/passwords.md` — password copies: intent and implementation
- `.claude/notes/translation.md` — offline translation (CTranslate2), language packs, build script
- `.claude/notes/phone.md` — Receive from phone (`--phone`): the local web server, upload handling, threat model, rules
- `.claude/notes/android.md` — the Android app and its PC side: files, rules, build, how to try it in the emulator
- `.claude/notes/ios.md` — the iPhone app: files, rules, how it is built and tested without a Mac
- `.claude/notes/ai-access.md` — AI tools and scripts (`ai_access`, `--list`/`--get`/`--ask-password`): the rules, passwords off limits
- `.claude/notes/selftest.md` — Check this installation (`--selftest`, the checks, privacy rules)
- `docs/releasing.md` — how a release is made (version bump, notes, tag), and why CI fails
