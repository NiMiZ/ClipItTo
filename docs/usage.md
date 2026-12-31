# Using ClipItTo

Back to the [README](../README.md).

| Key | Action |
|---|---|
| type | filter history (note, group and text) |
| `↓` / `↑` | move the selection (it starts on the latest copy: `↓` next copy, `↑` the Groups row); `↑` on the top row returns to the search bar |
| `Shift+Enter` | **Paste as…** a menu of changes to the text for this paste only: UPPER, lower, Title Case, trim, collapse spaces, one line, JSON pretty / minified, URL and Base64 encode / decode, and **keyboard layout** (below). Press the underlined letter. The stored copy is not changed. On a password copy, a group, the Groups row and Favorites it opens that row's own menu instead (the one a right-click gives) |
| `Enter` / click | copy the entry back to the clipboard and close (on a group: open/close it) |
| `Ctrl+1` … `Ctrl+9` | **Quick paste:** paste the copy that wears that number (see below) |
| `Ctrl+Shift+Enter` | **Paste once:** paste the selected copy and forget it, marked or not (see *Paste once* below) |
| `→` / `←` | open / close a group; `→` in the empty search box opens **Groups** |
| `Ctrl+S` / `Ctrl+P` | star / pin to the top (again to undo) |
| `Ctrl+G` / `Ctrl+E` | assign group (on a group: rename) / edit the note and the text of a copy (see below) |
| `F2` | rename: on a group its name (same as `Ctrl+G` there), on a copy its note (same as `Ctrl+E`); also from the search box |
| `Alt+↑` / `Alt+↓` | move a group, or a pinned copy, up or down |
| `Del` | delete the entry (on a group: delete the group, its copies are kept); in the search box too, when the cursor is at the end |
| right-click or `Menu` | the same actions in a menu, plus new group / sub-group on groups |
| `Space` (in the list, empty search box) | **Preview:** the whole copy in a large window; nothing is pasted (see below) |
| `Ctrl+N` | make a **new password** (see [below](#make-a-new-password)) |
| `Ctrl+,` or ⚙ | settings |
| `Esc` | close |

**Editing a copy (Ctrl+E).** One dialog with two boxes: **Note** (Enter saves) and **Text** (Ctrl+Enter saves,
Enter adds a line). Pictures and password copies have only the Note box. Saving the text changes the copy in
place: its note, group, star, pin, position in Recent and "last used" time stay. The text can't be empty, over
`max_item_bytes`, or the same as another copy's; the dialog says so and nothing changes. If the edited copy is
the most recent one, the new text is also put on the system clipboard (no new entry is made from it) and a
notification says so (the desktop's notification service on Linux, the tray message on Windows and macOS, or a
line in the popup if neither works). Esc cancels.

**Quick paste.** While the popup is open, the first copies wear a small number, and `Ctrl` with that number pastes the copy
at once, from the search box or the list. **The history keeps its order:** after `Ctrl+3`, copy 3 is still copy 3 (Enter
makes a copy the latest; quick paste never does, whatever *Make it the latest copy* says). During a search the results
are numbered instead. Settings › Popup & pasting:
- *Quick paste* turns it on or off (`quick_paste`, on by default); off, there are no numbers.
- *Quick paste shortcut* (`quick_paste_key`): `Ctrl`, `Alt` or `Ctrl+Alt` with the number (⌘ and ⌥ on a Mac). The keys work in the
  popup only: they are not taken from other programs.
- *Copies with a number* (`quick_paste_count`): 1 to 9.
- *Number the* (`quick_paste_from`): the **latest** copies (*Recent*, without the pinned ones above it), the **pinned** ones, or
  the **starred** ones (Favorites first, then the starred copies in your groups; the popup then opens those groups).

A password copy asks for the master password as always, a copy marked *Paste once* is forgotten after it, and with *Paste it
into the window I came from* off the copy only goes to the clipboard. If that window is gone (Windows, macOS), nothing is
pasted into another one: the copy is on the clipboard, to paste with `Ctrl+V`.

**Snippets.** A text copy can be a template that is filled in each time you paste it. Write it (copy any text, then Ctrl+E),
right-click it and choose *Snippet*; it wears a small **snippet** tag. A copy that was in no group goes into the group
*Snippets*, so it is not pruned.

| In the text | Pasted as |
|---|---|
| `{date}`, `{time}` | today's date and the time, in your system's short form |
| `{date:yyyy-MM-dd}`, `{time:HH:mm}` | the same in your own form (`yyyy` `MM` `dd` `dddd` `MMMM` · `HH` `mm` `ss` `AP`) |
| `{clipboard}` | the text on the clipboard at that moment |
| `{ask:Name}` | a value ClipItTo asks for; the same name is asked once, up to 10 names; `{ask}` without a name works too |

Only a marked copy is filled in, and anything else in braces stays as it is, so code and JSON are safe. The stored copy never
changes, and what was filled in is not kept in the history. If the clipboard holds a copy that a password manager marked,
`{clipboard}` does not read it: nothing is pasted and the popup says so. Cancelling the question pastes nothing. The filled text does go through the system clipboard, so another clipboard
manager, or Windows' own history (Win+V) if it is on, can keep it. *Paste as…* works on the text as
it is written. The mark is kept in a backup and travels with a sync (a ClipItTo older than 1.4.0 ignores it); a snapshot keeps the text
only. Pictures and password copies cannot be snippets.

**Keyboard layout (Paste as…).** Text typed with the wrong layout becomes the other language on the same keys:
copy `xccv`, press Shift+Enter, and *As Hebrew keyboard: סבבה* pastes `סבבה` (and `סבבה` → `xccv`). Choose the
languages you type in at Settings › Popup & pasting › *Keyboard layouts for Paste as…* (Hebrew, Russian, Greek; empty
means the language of your system). With one language the menu offers the opposite of the text's language
(English ⇄ that language); with several it shows a submenu of them, each with a preview of the result. Russian
and Greek keep capital letters. It works key for key, with no dictionary and no network.

**Numbers (Paste as… › Number).** For a copy that is one number the menu has a *Number* submenu, grouped by how the text is read.
A `0x` prefix or hex letters (`2c`) mean hex only; digits only (`123`) can be both, so you get a **Read as hex** group and a
**Read as decimal** group, each with the number in the other base, *As bits* (padded to whole bytes: `2c` becomes `00101100`) and a
grey *Bits set* line (0-based, highest first: `0x123` gives `8 5 1 0`). Click a line to paste it; the grey lines are information.
Numbers above 64 bits are ignored.

**Choosing the Paste as… items.** Settings › *Paste as* lists the menu's items, one list for text and one for
pictures: tick an item to show it, untick to hide it, move it with *Move up* / *Move down* (or drag it), and
*Reset to default* restores the built-in list and order. The menu ends with *Others*, a submenu with the unticked items (turn it off with *Show the other items in the menu*; `paste_as_others` in the config). Shift+Enter opens the menu with the first item selected, so Enter picks it. The right-click *Paste as* submenu follows the same
list. When two shown items would use the same underlined letter, the later one loses it. With every item hidden
the menu shows only "No items selected". Stored as `paste_as_text` and `paste_as_picture` in the config: a
comma list of item ids in menu order, `-` before an id hides it (`"lower,upper,-title"`); empty or missing is
the built-in list, unknown ids are ignored, and items added in later versions appear at the end, shown. Text
ids: `upper`, `lower`, `title`, `trim`, `collapse`, `oneline`, `json_pretty`, `json_minify`, `url_encode`,
`url_decode`, `base64_encode`, `base64_decode`, `layout` (keyboard layout), `translate`, `once` (Paste once). Picture ids:
`pic_text`, `pic_changed`, `pic_translate`, `pic_paste`, `once`.

**Paste with formatting.** ClipItTo keeps plain text, which is what is pasted by default. When a copy also has
formatting (bold, italics, links, lists, tables, headings, pictures in the page), the formatted (HTML) version is kept
next to its text, and *Shift+Enter › With formatting* (also in the right-click *Paste as* menu) pastes it as it was,
with the plain text alongside for programs that take only that. Copies whose HTML only wraps plain text (what a
browser adds to everything) keep nothing extra, and the item is not offered for them. Settings › History & storage › *Keep formatting of
copied text* (`keep_formatting`) turns it off and deletes the formatted versions kept so far. Copies marked by a
password manager never keep one. Editing a copy's text drops its formatted version. Not included in a backup.
On GNOME (Wayland) it needs the updated extension (log out and in once after the update).

**Colours and files in the list.** A copy that is one colour (`#ff8800`, `#f80`, `#ff880080`, `rgb(255, 136, 0)`,
`rgba(0, 0, 0, 0.5)`) shows a swatch of it before the text. A copy that is a list of files (one path per line, or
`file://` links) shows a file icon and, for several files, the names (`report.pdf, notes.txt, +1 more`); a single path is shown in
full (cut in the middle if long), since it may be just text copied from a chat or a terminal. The paths are still the text, so
search and paste work on them. Files copied in a file manager that gives no text (Windows Explorer, macOS Finder) are
recorded as their paths, which is what pasting them into a text box gives. On GNOME (Wayland and X11) the shell extension
also records files copied in Files (Nautilus): it hands the daemon the file list the clipboard holds
(`x-special/gnome-copied-files`, or `text/uri-list` when the copy has no text of its own), and the daemon keeps only plain
`file://` links to this computer, decoded to paths; a list with a remote location (`smb://`, another host), a `..` part, a
control character in a name, more than 200 files or paths over 4096 characters is not recorded. Update the extension and the
daemon together (log out and in again for the extension).

**Thumbnails of picture files.** When a file list holds a picture (PNG, JPEG, GIF, BMP, WebP... whatever this computer's Qt
reads; not SVG), its row shows a small thumbnail in place of the file icon, and hovering the row shows it larger (up to
128 pixels). The thumbnail is made in the background from the file as it is when the popup opens, kept in memory only (the
last 64, forgotten when the popup opens again) and never saved or stored in the history. Only the picture files themselves are
opened (for a list, the first picture among the first eight files): a file that is missing, moved, not really a picture, over 50 MB or
over 80 megapixels, or on a network share (`\\server\share`, `smb://`, a mounted NFS/CIFS/sshfs folder) keeps the file icon.
Nothing about the files is logged. Without a picture file in the list, the files are not opened or read, and the disk is not
touched to draw the list.

**QR code.** Right-click a text copy › *Show as QR code…* shows it as a QR code you scan with your phone's camera:
a link to open there, Wi-Fi details (`WIFI:T:WPA;S:name;P:password;;`), a short note. It is drawn on this computer
and goes nowhere else. About 2,900 characters fit at most; a longer copy says so. Not offered for password copies
(their text is never put on the screen) or pictures. A code is on the screen like any text: a screenshot or screen
sharing can capture it, so close it when done (Esc), especially for Wi-Fi details.

**What fits the copy.** The *Paste as* menu (Shift+Enter) starts with what makes sense for that text:
- a web address (`http://` or `https://`, the whole copy, one line): *Open the link* in your browser. No other kind of
  address is ever opened, so a copy cannot start a program this way;
- an e-mail address: *Write to this address* opens your mail program;
- the path of a file or folder on this computer: *Open its folder* in the file manager (it says so when the file is not
  there any more). Not for a path on another computer (`\\server\share`);
- a colour: *As rgb(255, 136, 0)* for `#ff8800`, and the other way round, pasted;
- a sum: `12*1.17` offers *Result: 14.04*, pasted. Numbers, `+ - * /` and parentheses. A date (`19/12/2026`), a
  phone number or a range (`5-3`, without spaces) is not taken for a sum; write `5 - 3` for that.

Nothing is looked up or sent anywhere to decide this; a file's folder is only looked at when you choose the item. Like
every *Paste as* item, it can be hidden or moved in Settings › Paste as (*What fits the copy*).

**Edit, then paste.** Shift+Enter › *Edit, then paste…* opens the text in an edit box: fix a typo or cut a line, then
*Paste* (Ctrl+Enter). The copy in the history stays as it was. Tick *Keep the changed text as a new copy* to also add
the result to the history. To change the stored copy itself, use Ctrl+E instead. Not offered for pictures or password
copies.

**Preview (Space).** With the selection in the list and the search box empty, Space shows the whole copy in a large
window: all of a long text, or a picture at its full size (a larger one is fitted to the screen). Space or Esc closes it;
nothing is pasted and the popup stays open. Also *Preview* in the right-click menu. While you are searching, Space types
a space in the search box. A password copy has no preview.

**Compare two copies.** Right-click a text copy › *Compare: remember this copy*, then right-click another ›
*Compare with the remembered copy…*: the two are shown side by side, the lines only the first has marked on the left,
the lines only the second has on the right, and the same lines at the same height. Lines are compared whole, and
Windows and Unix line ends count as the same. Up to 3,000 lines each. Not offered for pictures or password copies.

**Type it out** (Windows). Shift+Enter › *Type it out* types the text into the window you came from key by key instead
of pasting it, for places where paste is blocked: a remote desktop, a virtual machine's console, some sign-in fields.
The clipboard is not touched. A line end is typed as Enter and a tab as Tab, so in a chat window a text of several lines
is sent line by line, and a terminal runs each line without its paste warning. Typing stops when another window comes
to the front, and on *Panic*; nothing is typed if the window you came from is gone, or while Ctrl, Alt or Shift stays
held. Texts up to 10,000 characters. Not on Linux or macOS yet, and not for password copies.

**Similar copies.** Right-click a text copy › *Show similar copies* lists only the copies that are the same text or
very close to it. Two texts are close when, after trimming, turning every run of spaces, tabs and line breaks (any
kind) into one space and ignoring upper and lower case, they are equal, or their lengths differ by at most 10% and at most
10% of the longer text would have to be changed to make them equal. So "Hello  World\r\n" and "hello world" are the
same, and a sentence with a word swapped or a few characters added is close. Pictures and password copies are never
compared (and the menu entry is not offered for them). To stay quick the scan reads the newest 5,000 text copies, looks at
the first 5,000 characters of each, and stops after 200 ms of work; it runs in small slices, so the popup stays usable,
and if time runs out the list shows what was found so far with a note saying how many copies were checked. Esc, typing
in the search box or closing the popup leaves the view. Nothing is stored or logged but counts.
In that view, the button at the bottom (or right-click › *Keep this one, delete the others*) keeps the copy you selected
and deletes the other copies shown, after asking: "Delete N similar copies and keep this one?". Pinned, starred,
grouped and noted copies are never deleted; they are skipped and the question and the result say how many. *Undo*
(the button, or Ctrl+Shift+Z, for 10 seconds) puts all of them back.
Deleting here is the same as the ordinary Delete: the deleted texts can stay in the database's free pages until its next cleanup.

**Search inside pictures.** ClipItTo reads the text in each copied picture in the background (on your computer,
with the same recognition as *Paste text from picture*) and keeps it with the picture, so typing a word finds the
screenshot that shows it, together with `img:`. Pictures copied before are read a few seconds after the start.
Turn it off with Settings › History & storage › *Search inside pictures* (`index_pictures = false`): the text that was read is deleted.
If recognition is not available (for example no language data on Linux) the reading stops quietly.

**Translation.** Shift+Enter › *Translate* translates a copy, or the text in a picture, with a language pack you
add in Settings › Translation. It runs on your computer only; see [Translation](translation.md).
To read a translation without pasting it, press **Ctrl+T** on a copy or a picture (its text is read first), or choose *Show the translation only* in the *Translate*
submenu; the result opens in a window and is pasted only if you choose *Paste* there.

**Translate selected text in any program.** Settings › Translation › *Translate selected text in any program* sets a
shortcut (`translate_hotkey`, none by default). Select text in any program and press it: ClipItTo copies the selection
(as Ctrl+C or ⌘C would, so it is also added to the history), translates it with the first installed pack that fits its
language, and shows the result; *Paste* there puts the translation into that program. With nothing selected it says so.
It waits until you let go of the shortcut's keys (so they don't mix with Ctrl+C), and does nothing in a terminal, where
Ctrl+C would stop the running program: copy the text there and use Ctrl+T in the popup. A selection a password manager
marks is never read, shown or translated, and a panic cancels a translation that is still waiting. On macOS it needs the Accessibility permission, the
same one pasting uses. On GNOME the same setting adds it to your keyboard shortcuts. On other Linux desktops, bind the
command `clipitto --translate-selection` to a shortcut in your desktop's keyboard settings: it translates the selected text on X11, and on Wayland, where a program may not share its selection,
the latest copy (copy the text first). Step by step for GNOME, KDE, Xfce and Cinnamon, a mouse button, and a right-click
entry for text files in Files, Dolphin or Thunar: [Translate from anywhere](translation.md#translate-from-anywhere).

**How far the list goes.** The popup lists the 50 newest copies (*Copies listed*, `recent_count`, 1-500). Scroll to the end of
the list, with the wheel or the arrow keys, and older ones are added, up to 200 (*Scrolling loads up to*, `scroll_count`, 1-2,000).
Both are in Settings › Popup & pasting. Older copies than that are found by searching.

**What is searched.** The whole history: also the copies too old to be in the list. The 100 newest matches are listed
(*Matches listed*, `search_results`, 10-1,000: Settings › Search); scroll to the end and older ones are added, up to 2,000 (not
for close matches and password searches). To search only what the list shows (*Pinned* and *Recent*, as
far as it scrolls), untick *Settings › Search › Search the whole history* (`search_all = false`). Password
searches and `clipitto --search` always look through everything. The Search page also lists every filter and key below;
*Search shortcuts…* under the popup's shortcut opens it.

**Search filters.** Type these next to your words to narrow the list (a filter alone works too):

| Filter | Shows |
|---|---|
| `img:` | pictures only |
| `text:` | text copies only (no pictures, no passwords) |
| `pin:` / `star:` | pinned / starred copies |
| `group:work` | copies in a group whose name contains "work" (`group:` alone: in any group) |
| `note:todo` | copies whose note contains "todo" (`note:` alone: has a note) |
| `today:` | copied or used today |
| `since:3d` | copied or used in the last `30m`, `2h`, `3d`, `2w`, or since `yesterday` or a date like `2026-10-01` |

Example: `star: budget since:1w`. Words and filters are all required. Anything else with a colon (a URL,
`foo:bar`) is searched as ordinary text.

**Typing mistakes.** When nothing holds your words as typed, the list shows the copies that hold them with a typing
mistake, under the heading *Nothing matches exactly. Close matches:*. `recieve` finds *receive*. A word of 5 to 8
characters is forgiven one mistake (a wrong, missing or extra character, or two neighbours swapped), a longer one two;
shorter words must be there as typed. It works best on longer words: a short word with the mistake in its middle can be
missed. Searches with filters, `re:` and password searches are always exact.

Close matches cost a few milliseconds in a history of a few thousand copies. They look at the 20,000 newest copies;
older ones are found only when typed exactly. In a very large history they can still take a moment while you type:
*Settings › Search › Faster close matches: look only at the newest copies* (`close_matches_newest_only`,
off by default) limits them to the 5,000 newest. With 5,000 copies or fewer the setting changes nothing.

**Help in the search box.** Type exactly `/?` (spaces around it are ignored) and the list shows what the box understands:
the filters above, `re:`, password search with `pw:` or your own keyword, and the quoting rules. It is not a search: it reads
nothing from your history, and Esc or any edit of the text brings the normal list back.

**Regular expressions.** `re:` followed by a pattern searches with a regular expression (Qt / PCRE syntax), for example
`re:^https?://.*\.pdf$` or `group:work re:invoice\s+\d{4}`. It combines with the filters and words above, which narrow the copies
the pattern is tried on, in the same way. Details:

- Like the filters, the pattern ends at the first space: write `\s` or `[ ]` for a space, or put the pattern in double quotes:
  `re:"error \d+ at"`. Only one `re:` per search. `re:` alone, or `Re:` in a word, is ordinary text.
- Not case sensitive. Start the pattern with `(?-i)` to match case. `^` and `$` mean the start and the end of the copy;
  `(?m)` makes them mean each line.
- The pattern may have 200 characters at most. Only the first 20,000 characters of each copy are tried (the rest is ignored).
- The matching can never freeze the popup: it runs in small steps and every key you type cancels it. It stops for good after
  0.3 s and then shows what it found so far with the note "stopped after 0.3 s: simplify the pattern" (a pattern such as
  `(a+)+$` that backtracks forever on a long copy). On a very long history a harmless pattern can also reach 0.3 s; the note then
  says how many of the newest copies were searched.
- A pattern that is not complete or not valid (for example `re:(` while you are typing) shows a note, "not a valid pattern: ...",
  instead of results. Patterns starting with `(*` are not supported.
- Results are listed newest first, like every other search. Matches are not highlighted.
- Password copies are never searched inside: only their note and group can match (like an ordinary search). Use `pw:` (or your password
  keyword, `p[]` by default; see *Passwords*) to search passwords: type `pw: ` with a space, then the text, which is hidden.
  It matches the notes of password copies as well as the passwords.
  A password search is its own mode: it ignores filters and `re:`. A picture is matched by its label ("Image 1920×1080"), note and group, not by the text read from it.
- Nothing about the pattern or the copies it matched is written to the log, only that a regex search ran and whether it
  was ok, invalid or timed out.

**Groups** sit collapsed right under the search box. Open them to browse your groups as a
tree: each group lists its sub-groups, then its copies. Put a copy in a group with `Ctrl+G`
and a path such as `Work/Servers` (missing groups are created). Groups appear in the order
you give them (`Alt+↑/↓`, or Move up/down in Settings); new ones go last.

**Snapshots.** A snapshot is a named set of text copies ("project X") that you can put back into the history later. Right-click a
group › *Save group as snapshot…* (the group and its sub-groups), or right-click a copy › *Save as snapshot* › *New snapshot with this
copy…* or *Add to "name"*. *Snapshots…* (in the *Clear* button's menu, and in the menu of a group or of the Groups row) lists them with
their number of copies: *Restore*, *Rename…*, *Delete…* (asks first). Restoring puts the copies back at the top of the history, the one
copied last on top (*as copied*) or the first of the snapshot on top (*as saved*); a copy that is in the history already is not doubled,
only moved up. Tick *Put them in a group named after the snapshot* to file them (copies already in another group stay there). A
snapshot keeps its own copies, so it stays when the history is pruned or cleared (also *Clear everything*); the panic action and *Wipe
everything now…* remove snapshots with the rest. **Passwords, pictures and Paste once copies are never put in a snapshot**; the message
after saving says how many were skipped. Limits: 50 snapshots, 500 copies each, 1 MB per copy. If the history is encrypted, so are the
snapshots (they are inside the same file). Snapshots are **not** in a backup and are not synced. There is no "paste one after another"
yet (it needs the paste queue).

**Auto grouping** (Settings › *Groups*, off by default; `auto_group`). ClipItTo learns from the copies you put in
your groups, and files a *new* copy in the group it matches best, with a small **auto** tag on its group chip. It
uses only words and shapes of the text (a link's site and first folder, a path's folders, a command's first word),
locally: no model, no network, and what it learns (hashed words, never the copies) stays in the history file, encrypted with it when history encryption is on; deleting one copy does not unlearn it, *Forget what was learned* does. It never creates a group,
never files password copies or pictures, and leaves a copy in Recent when no group clearly matches (a copy matches
one group, the best). Moving an auto-filed copy to another group, or out of its group, teaches it the other way, and
counts more than a first example. Turning it off keeps the copies already filed; *Forget what was learned* clears the
examples (Settings › Groups shows how many each group has). Copies already in Recent are not filed, only new ones.

**Stars** (`Ctrl+S`): a starred copy that is in no group is kept in **★ Favorites**, which is
always the first group (up to 10 copies; Settings allows up to 20). A starred copy in a group
is listed first in that group, up to 10 per group. Moving a starred copy into a group, or out
of one, takes its star along; ClipItTo tells you when the target is full.

**Paste keys per program.** ClipItTo pastes by typing keys into the program you came from, and terminals do not
paste with Ctrl+V. With *Choose the paste keys by the program* (Settings › Popup & pasting, `paste_keys_per_app`, on by default) it
looks at which program had the focus when the popup opened and types **Ctrl+Shift+V** for the well-known terminals
(Windows Terminal, GNOME Terminal, Konsole, xterm, Alacritty, kitty, WezTerm, Tilix, Terminator, foot, Ghostty, and more),
**Shift+Insert** for Windows consoles (cmd, PowerShell in the classic console, mintty), and the global **Paste keys** (Settings › Popup & pasting, `paste_keys`: Ctrl+V unless you
changed it) for everything else. *Programs* in the same place lists your own rules, up to 16, tried before the built-in
ones: a program name, which is its executable name (Windows, `.exe` optional), its window class (X11, `WM_CLASS`) or its
app id (GNOME), in any letter case with `*` for any text, and one of `ctrl+v`, `shift+insert`, `ctrl+shift+v`. In the
config file: `paste_keys_apps = ["Code = ctrl+shift+v", "xterm = shift+insert"]`. A rule can also turn a terminal back to
`ctrl+v`. To find a program's name on X11 run `xprop WM_CLASS` and click its window. ClipItTo only reads these names
(never a window title) and, with the diagnostic log on, writes which rule decided, not the program.
Where it works: **Windows** (executable name and window class), **X11** (`WM_CLASS`), **GNOME Wayland** with the ClipItTo
extension (log out and back in once after updating it; an older extension cannot say, then `paste_keys` is used).
Where it cannot: **macOS** always pastes with Cmd+V (terminals included, so there is nothing to choose), and **other Wayland
desktops** (KDE, wlroots) let no program ask which window has the focus; there the global **Paste keys** are used for every program (choose Ctrl+Shift+V there if you paste into a terminal; `paste_keys = "ctrl+shift+v"`) and
auto-paste itself needs the GNOME extension anyway. Program names are matched whole (`xterm` does not match `xterm-256color`), a program can name its own window class, and the names in the config file are not secret. A terminal inside another program (VS Code's) is the program: add a
rule for it.

**Pinned** (`Ctrl+P`): up to 10 copies listed at the top, above *Recent*, in the order you
pin them (`Alt+↑/↓` reorders them). Pinned, starred and grouped copies are never pruned.

**Recent** is your copy history: each text once, the one you last copied first, starred and
grouped copies included. Only pinned copies are left out, as they are listed right above.
Pasting a copy from ClipItTo moves it to the top of Recent (`latest_after_paste`), except starred,
pinned and grouped copies, which stay where they are. Quick paste (`Ctrl+1` … `Ctrl+9`) never moves a copy.

- *Delete* on a starred or grouped copy in Recent only takes it off Recent: it stays in its
  group (and comes back to Recent when you copy it again). In a group, in search results, in *Similar
  copies*, or on an unfiled copy, Delete deletes it.
- Right-click a group (or the *Favorites* row) › *Keep out of Recent*: its copies, and those of
  its sub-groups, don't appear in Recent. The Passwords group has this as the *Show passwords entries in
  Recent* setting.

**Duplicates:** each text is one copy; copying it again moves it to the top. With *Ignore letter
case* (Settings › History & storage, `ignore_case`, off by default) "ABC" and "abc" are the same copy and the wording you
copied last is the one kept; turning it on merges the copies already there (notes, groups and stars
move to the one that stays). A password is one copy too, whatever its note; with *Keep the same
password separately when its note differs* (Passwords, `passwords_per_note`, on by default) the
same password under another note (say, copied from another app) is its own copy, and only the same
password with the same note is merged.

**Generated passwords:** a copy from a browser's "new password" field has no marker, so it is plain
text. *Keep copies that look like generated passwords as password copies* (Passwords,
`detect_passwords`, off by default; needs a master password or *Use without one…*) keeps a
single-line copy of 8 to 64 characters without spaces that mixes three of lower case, upper case,
digits and symbols as a password copy. It is a guess by shape and will take some ordinary copies
(*Not a password* in the right-click menu undoes it); see [passwords.md](passwords.md). A copy from an actual password field is not detected by where it came from: browsers set no marker for it, and the focus-based signals of Windows and macOS are not reliable (see [password-field-research.md](password-field-research.md)).

**Your own password rules:** Settings › Passwords › *Password rules* (`password_rules`, up to 5)
keeps a copy as a password copy when it fits a rule you define: a length range, minimum counts of
lower case, upper case, digits and symbols ("at least 2 digits", not "only 2 digits"), and
optionally *digits at the end*. Rules add to the detection above. The *Try it* box tests a sample
(not saved or logged). Needs a master password or *Use without one…*, like the checkbox above.

**Password ignore:** the guesses (`detect_passwords`, your password rules) never take what is clearly not a
password: environment variables (`%AppData%\rig`, `$HOME/bin`), file paths, URLs, email addresses, `host:port`,
registry keys and dotted names like `com.example.Thing` (`password_ignore_builtin`, on by default). Settings ›
Passwords › *Password ignore* › *Edit rules…* also takes your own texts (`password_ignore`, up to 16, `*` = any text,
the whole copy must match, e.g. `C:\work\*`) and a *Try it* box. Copies a password manager marked, keys, tokens and card numbers are
never ignored. If something was stored as a password by mistake, use *Not a password* in the right-click menu. See
[passwords.md](passwords.md).

**Auto-forget:** Settings › Passwords › *Auto-forget* (`auto_forget`, up to 8 rules, none by default) makes copies
remove themselves, quietly (no message; the log gets only a count). A rule is one of: *Older than N days* (since the
copy was last used; any copy, text only or pictures only), *Text containing …* (any letter case, at least 3
characters) removed N minutes after the copy, or *Looks like a secret* (an access token, a key, a card number, or
any of them) removed N minutes after the copy. It runs at start, once a minute, when the popup opens and when you
save the rules. Pinned, starred, grouped and password copies are never removed, and a password copy's text is never
looked at. For one program, see the rules below. In the file the rules are strings:
`auto_forget = ["age 30d", "age 1d picture", "match 5m contains \"Bearer \"", "match 10m token"]`. Removed copies are
deleted for good, like *Clear history* (nothing is left in the history file).

**Copies from a program:** Settings › Passwords › *Copies from a program* › *Edit rules…* (`app_rules`, up to 16, none by
default) says what happens to text copied from a program you name:
- *Paste once*: the copy is marked as described below.
- *Forget after* N minutes: it removes itself, unless you did something with it meanwhile (below), or copied the same text
  from somewhere else.
- *Keep as a password*: for a password app that does not mark its copies. Without a master password, or with password copies
  turned off, such a copy is not kept at all.

The whole name counts, in any letter case: the one Task Manager shows in Windows (*Google Chrome*), the window class or app name
on Linux, the name in the menu bar on macOS. On Wayland it needs GNOME with ClipItTo's extension. ClipItTo looks the program up
only while there are rules (GNOME's extension always tells ClipItTo, which then ignores it), and does not store it (a password
copy gets it as its name, as always). A program that closes or hides itself right after the copy can be missed, so a password app
that marks its copies is always the safer choice. Pictures are not affected, a picture of a QR code included. Copies that will be
forgotten wear a small **forgets** tag and are not in backups or snapshots and not synced; a note, a pin, a star, a group or an
edit keeps such a copy for good. In the file:
`app_rules = ["once \"Slack\"", "forget 10m \"Slack\"", "password \"My Vault\""]`.

**One-time codes:** with Settings › Passwords › *Paste a copied 6-digit code only once* (`paste_once_codes`, off by default) a new
copy that is just six digits (also `123 456` or `123-456`) is marked *Paste once* by itself.

**Paste once.** For a one-time code, or a password you type into a stranger's form: a copy marked *Paste once* is removed
from the history right after you paste it from ClipItTo, and taken off the system clipboard if it still holds it.
- *Mark it* with *Paste once* in the **Paste as** menu (Shift+Enter, or the right-click › *Paste as* submenu; a toggle: choose it
  again to unmark). It is an item of the Paste as list like the others, so Settings › *Paste as* decides whether it is shown in the
  menu, under *Others*, or not at all, and where it comes first, last or between (id `once`; at the end by default). A password
  copy has no Paste as menu: its right-click menu has *Paste once* at the top level. The
  row then wears a small **once** tag. Or press `Ctrl+Shift+Enter` on any copy: it is pasted and forgotten in one go,
  marked or not. Undo shortcut: `Ctrl+Shift+Z`.
- A copy is stored like any other (encrypted with the history when that is on) and survives a restart until it is used.
  It is never in a backup (export leaves it out, import ignores it) and never found by search once used, because it is deleted:
  like *Clear history*, with nothing left in the history file.
- It is deleted only after the paste keys were really sent. If they were not (*Paste on Enter* is off, the session cannot
  type them, a key was blocked) the copy stays marked and the popup says so; the clipboard is left alone so you can paste by hand.
  ClipItTo only knows its own paste: a Ctrl+V you press later does not count, so the clipboard is emptied a few seconds after
  ClipItTo's paste (Settings › Passwords › *Clear a Paste once copy after*, `paste_once_clear_seconds`, 2 s by default, 0 = never,
  up to 60), only if it still holds that paste; something you copied meanwhile stays. The clearing is not stored as a copy and
  a clear still waiting when ClipItTo quits is done at once.
- **Password copies:** it pastes first, then asks *Delete this password copy?* **every time**; *No* keeps it (and it is not
  marked any more). A password copy is never deleted without that answer.
- **Pinned and starred copies are not deleted:** the mark is just removed and the popup says so quietly. Copies in a group
  (not starred) and pictures are deleted.
- **Undo:** for 10 seconds after a deletion the popup shows *Pasted and forgotten* with an **Undo** button (or `Ctrl+Shift+Z`)
  that puts the copy back as it was (text or picture, group, note, times; a password copy as its sealed copy), without the mark.
- The *Paste as* transforms and *With formatting* do not use up a marked copy; only pasting the copy itself does.

**A pasted password leaves the clipboard:** Settings › Passwords › *Clear a pasted password after* (`password_clear_seconds`,
2 seconds by default, 0 = never, up to 60) empties the clipboard that long after you paste a password copy from
ClipItTo, but only if the clipboard still holds that password: if you copied something else meanwhile it stays. The clear
is not stored as a copy, and a clear still waiting when ClipItTo quits is done at once.

**Passwords lock with the screen:** Settings › Passwords › *Lock the passwords when the screen locks or the PC sleeps*
(`lock_on_screen_lock`, on by default) locks the password copies when the screen locks or the PC goes to sleep (Windows,
macOS, and Linux through systemd-logind or the GNOME / freedesktop screensaver), like `clipitto --lock`. `clipitto --status`
shows `lock_on_screen_lock: on (watching)`, `on (unsupported here)` or `off`. See [passwords.md](passwords.md).

**Backup** (Settings › Backup): *Export…* writes your copies (with notes, stars, pins, groups and
pictures) and/or your settings to one JSON file; *Import…* adds a file's contents to what is here
(copies already in the history are left alone). Tick *Copies* and/or *Settings* when exporting;
when you import a file that has both, ClipItTo asks which to import. With a master password set,
both ask for it first. Password copies are encrypted in the file with your master password
(Argon2id + XChaCha20-Poly1305), not with anything of this computer, so the file opens on another
PC with that password; importing re-seals them with that PC's own master password (set one there
first). Everything else in the file is plain text: keep it private. Imported settings leave this
computer's shortcut, backend, history encryption and Windows Hello choices as they are.

**Sync your PCs through a folder you already sync** (Settings › Sync, off by default). ClipItTo makes **no network
connection** of its own: it keeps the history of several PCs in step through a folder that Syncthing, Nextcloud,
OneDrive, Dropbox or a network share already carries between them. The design and its limits are in
[sync-design.md](sync-design.md).

- **How it works.** Each PC writes **one small encrypted file of its own** into the folder
  (`<random id>.clipitto-sync`) and reads the files of the others. A PC never edits another PC's file, so the sync
  program never sees two writers of one file. The history file (`history.db`) is **never** put in that folder: a sync
  program copying a database that is open on two PCs corrupts it.
- **Set it up** (the same on each PC; do the first PC completely before the second):
  1. Make a folder inside the one your sync program shares (for example `~/Syncthing/clipitto`) and let it
     appear on every PC. Use a folder only ClipItTo files go in.
  2. Settings › Sync: choose the **Folder** (*Browse…*), give this PC a name if you like, then **Set…** the **sync
     passphrase** (at least 10 characters, typed twice). It is not your master password and is never stored: ClipItTo
     makes a key from it (Argon2id) and keeps only the key in the system keyring, so syncing runs without asking.
  3. Tick *Keep my PCs in step through this folder* and press **Sync now** (or run `clipitto --sync`). The first PC
     writes its file. Wait until that file is in the folder on the second PC, then repeat steps 2 and 3 there **with the
     same passphrase**: ClipItTo finds the first PC's file, checks the passphrase against it (a wrong one is refused
     right away), and joins it.
  4. After that it runs by itself: about once a minute, and a few seconds after the folder changes. The Sync tab shows
     the last sync, the PCs it sees, and any file it had to ignore, with the reason.
- **Syncthing:** share the folder in "Send & Receive" mode on all PCs. **Nextcloud / OneDrive / Dropbox:** a normal
  synced folder; make it "always keep on this device" so the files are really there. **Network share:** any
  folder both PCs can write to. ClipItTo never creates the folder: if it is missing (an unplugged drive or share) it waits,
  tries again less and less often, and tells you in Settings.
- **What is synced:** text copies and pictures (pictures only up to *Share pictures too, up to* … KB), with their pins,
  stars, groups and notes; and what you delete (as a deletion notice kept for *Announce deletions for* days, 30
  by default). Each PC shares its newest *Copies shared* (2000) unsaved copies and all its pinned, starred and
  grouped ones.
- **What is never synced:** password copies (they are sealed to each PC's own master password), copies kept as secrets
  by the detection of keys, tokens and card numbers, and Paste once copies. Formatted (HTML) versions travel as plain
  text. The order of the Pinned list and of the groups is each PC's own. The settings are not synced.
- **If two PCs disagree:** the newest change wins, for a copy's pin, star, group and note together. A copy you
  used again after another PC deleted it is kept and comes back there. A copy that is new on another PC arrives with
  the time it was last used there, so it does not jump to the top of your list. PCs with a wrong clock can win or lose
  by mistake: keep clocks on network time.
- **If the passphrase differs:** a file made with another passphrase is ignored, and Settings says so ("N file(s) made
  with a different sync passphrase"). Two PCs that both set the passphrase before either had a file in the folder
  each made their own group: press **Change…** on both and type the passphrase again; they then find the same one.
  To change the passphrase for everybody: *Change…* on one PC (answer *Start a new sync group*), then *Change…* with the
  same new passphrase on the others, once its file is in the folder. Files of the old group stay in the folder and are
  ignored; delete them by hand.
- **Taking a PC out:** *Remove…* the passphrase on it (or turn sync off) and delete its `.clipitto-sync` file from the
  folder on another PC. Its copies stay in the other PCs' histories.
- **Keep in mind:** anyone who has both the folder and the passphrase can read the synced copies. Do not put the
  passphrase in the folder. The deletion notices hold a hash (not the text) of each copy you deleted, for 30 days; copies
  that look like keys or tokens leave none. Real sync programs on Windows and macOS have not been tried yet (see
  [untested.md](untested.md)); if the sync program makes a "conflicted copy" of a sync file, delete the copy: ClipItTo
  reads only the files that end in `.clipitto-sync` and are not its own.

**Clear** (the button next to ⚙) empties Recent: unfiled copies are deleted, starred and grouped
ones only leave Recent and stay in their groups; pinned ones stay pinned. Its menu (the arrow)
also offers *Clear everything, also in groups*, which deletes those as well and leaves the groups
empty. Both ask first and can't be undone.

**Panic key** (off by default; Settings › Passwords › *Panic key*, or `panic_key` and `panic_hotkey` in the config file):
one shortcut that, at once and **without asking**, (1) deletes the whole history, (2) locks the password copies and (3) empties the
system clipboard. It cannot be undone, so it does nothing until you turn it on and choose a shortcut (not the one that opens the
popup). `clipitto --panic` does the same from a terminal or a script, prints `done` when it is over, and works whatever the setting
says (the setting only gates the shortcut).
*What it deletes:* exactly what *Clear everything, also in groups* deletes: every copy, including pinned, starred, grouped and
password copies, pictures and the formatted versions; what auto grouping learned; the search index of them; the space they used is
overwritten and the database's log folded in, so nothing is left in the file. A pending Paste once *Undo* and a clear still waiting
on the clipboard are dropped too. *What stays:* your groups (now empty), your settings, the *Passwords* vault itself and the master
password: the vault is only **locked**, and the master password unlocks it again (there are no password copies left in it). In the
"no master password" mode there is nothing to lock, and its password copies are deleted with the rest. *With sync on*, the wipe is
shared like *Clear everything*: every other computer in the sync folder deletes the same copies at its next sync, pinned, starred
and grouped ones too (a copy used there after the panic stays). *The clipboard* is emptied
whatever it holds (text, a picture, files, something another program copied, a password); on X11 the primary selection too. Where a
system does not let ClipItTo empty it (Wayland without the GNOME extension or focus), the log says so, in words only, never the
contents. After a panic the popup (if open) closes and shows an empty history; whatever was being translated or read from a picture
is thrown away when it finishes; copies that were already on their way are ignored for half a second; `--status` shows nothing
special and no notification or log line has any content in it. If the history is being encrypted at that moment, the clipboard is
emptied and the passwords locked at once, and the history is wiped as soon as the conversion is over.
*Shortcut:* Windows and macOS register it themselves; on GNOME ClipItTo adds a second custom shortcut ("ClipItTo panic") running
`clipitto --panic` and removes it when the key is turned off; on other desktops bind `clipitto --panic` yourself in the keyboard
settings. A shortcut another program already owns is reported like the main one (`clipitto --status`, line `panic_hotkey`). Importing
a backup never changes the panic settings. Limits: Windows' own clipboard history (Win+V) and cloud clipboard are not
ClipItTo's to empty; any program in your session that may call `clipitto --panic` (D-Bus or the local socket, the same trust as
`--quit` and `--lock`) can trigger it; `done` means the daemon ran the steps, so check `clipitto --status` / the log if the clipboard
matters on Wayland without the GNOME extension; on a very large history the wipe takes a moment, during which ClipItTo does not respond.

**Text from a picture:** select a picture and press Shift+Enter (or right-click it › *Paste as*) for its choices: *Paste text from picture* first, *Text from picture, changed* (on one line, trimmed, collapsed spaces, upper / lower / Title case), and *Paste the picture*. *Paste text from picture* reads the text in it and puts it
on the clipboard and into the window you came from. It runs on your computer only, with no network or cloud
service: Windows uses its built-in text recognition (languages installed in Settings › Time & language), macOS
uses the Vision framework, and Linux uses Tesseract (the `.deb` recommends `tesseract-ocr-eng`; the AppImage
and snap carry English). For other languages on Linux install `tesseract-ocr-<language>` (for Hebrew,
`tesseract-ocr-heb`; ClipItTo adds the language of your locale to English), or put `*.traineddata` files in
`~/.local/share/clipitto/tessdata`. Choose the languages in Settings › History & storage › *Read pictures in* (`ocr_languages`, e.g. `en, he`; empty is
automatic: Windows uses the languages installed for your account and the first you list that it has, macOS
detects the language by itself, Linux reads English plus your locale's language). A language that isn't
installed is reported by name. Where text recognition isn't available the entry is greyed out and says why.

**Pictures:** copied images (screenshots, "Copy Image" in a browser, ...) are kept too, shown
as a thumbnail with their size; hover a row for a larger preview, and choose it to put the
picture back on the clipboard. A copy that has both text and a picture is kept as text.
Pictures have their own limit, *Pictures kept in history* in Settings (`max_images`, default
100 unsaved pictures; 0 records none), and pictures larger than 50 MB (`max_image_bytes`) are
skipped. They are stored, and encrypted when that's on, in the same history file. Search
finds them by note, group or "image".

**Settings** (⚙): the options are explained in the dialog's tooltips and in
[config.example.toml](../data/config.example.toml). The ones worth knowing about:

- **Shortcut:** default Ctrl+Alt+V (Ctrl+` works too). On Windows and macOS ClipItTo registers
  it; on GNOME it becomes the GNOME keyboard shortcut, set again at every start; on KDE, Sway and
  other desktops bind `clipitto --toggle` yourself (`clipitto --status` reminds you).
  **Win+V (Windows)** belongs to Windows' own clipboard history. Choose it and ClipItTo asks, then turns that one off for
  your Windows user (the letter V in the registry value `DisabledHotkeys` under
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced`). Sign out of Windows and in again; until then
  the shortcut you had keeps working, and a note under the shortcut box says so. Choosing another shortcut (turn *+ Win* off, then press it) or uninstalling ClipItTo gives Win+V back to Windows, again
  from the next sign-in. `hotkey = "Win+V"` in the config file does the same without asking. Not in the Microsoft Store version.
- **Start on:** where the selection starts when the popup opens and after a search (the first
  pinned copy, the first copy in a group, or the first unsaved one).
- **Popup position:** near the pointer, centered, a corner, or where it was last (drag it by its name).
  **Wayland:** applications cannot place their own windows there. On GNOME the ClipItTo extension does it for
  the popup (all positions, and "where it was last" while the session lasts) and centers Settings over the popup;
  log out and back in after an update so the shell loads the new extension. On KDE, Sway and other Wayland
  desktops the desktop decides, and the setting has no effect.
- **Groups:** new, sub-group, rename/move, delete, move up/down; saved immediately.
- **Sync**, **History encryption**, **Backup** and [password copies](passwords.md#password-copies) have
  their own sections.

Saving keeps your own comments and layout in `config.toml`.

## Make a new password

Press `Ctrl+N` in the popup, or choose *New password…* in the tray menu or in the right-click menu of a password or of the
Passwords group. It needs a master password (Settings › Passwords), but the passwords do not have to be unlocked.

- ClipItTo shows a random password: 20 characters with letters, digits and symbols. Choose a length from 8 to 64, leave out
  digits or symbols if a site refuses them, or press *Make another*. *Look-alikes* adds the characters that are easy to mix up
  when you type a password by hand (I l 1 O 0). Your choices stay until ClipItTo closes.
- Give it a **name**, such as the site. If another password has that name, ClipItTo asks whether to replace it.
- **Keep** (Enter) stores it encrypted, always in the *Passwords* group, so that it is never cleared away with old copies.
  **Keep and paste** also pastes it into the window you came from, and asks for the master password first if the passwords are
  locked.

The password in this window cannot be selected or copied on purpose: a copy of it from there would be ordinary text to every
program. Paste it from ClipItTo instead.

## Ignore while gaming

While a game is running, ClipItTo does not add ordinary copies to the history (on by default; Settings › History &
storage › *Don't record copies while a game is running*, `ignore_while_gaming` in the settings file). A game is running
when either of these says so:

- **Windows** reports a full-screen Direct3D program. Other full-screen windows (a browser on F11, a remote desktop, a
  video) do not count, and neither does a game in a borderless window: copies are recorded there.
- **zNiM**, if it is running, names a game it found. This holds for as long as the game runs, also while you have
  switched to another window, unless zNiM is set to count a game only while its window is in front.

Password copies are handled as usual, and pasting from the history works as usual. The tray icon's tooltip says when
ClipItTo is not recording, and `clipitto --status` has an *ignore_while_gaming* line. Windows only: on Linux and macOS
every copy is recorded.

## A sound when something is copied

*Settings > General > Play a sound when something is copied* (`copy_sound`, off by default) plays a short knock each time
ClipItTo records a copy: text, a picture or a password copy, also one that is already in the history. A copy that is not
recorded (ignored, too large, or made while recording is paused or a game is running) makes no sound, so the knock also
tells you that the copy arrived. Several copies recorded at the same moment make one knock.

On Linux the sound is played with `paplay`, or `canberra-gtk-play` when that is missing; with neither, and on any
computer where the sound cannot be played, you hear the system beep instead.

## The latest copy after a restart

*Settings > General > After a restart, put the latest copy back on the clipboard* (`restore_clipboard`, off by default).
A restart of the computer empties the clipboard. With this on, when ClipItTo starts and finds the clipboard empty, it
puts the latest copy of the history back, so Ctrl+V pastes it at once. A clipboard that holds something is never
replaced. The latest copy or nothing: when it is a password copy, a text that looks like a password or matches one of
your password rules, a *Paste once* copy or a snippet, nothing is put back. If the last thing you copied was not
recorded (recording was paused, or the copy was ignored), the latest recorded copy is the one that comes back.

Windows only for now: on Linux and macOS ClipItTo cannot tell an empty clipboard from one it may not read, and it never
replaces what might be there.

## The Settings window

The pages are listed down the left (use the arrow keys, or Tab and Enter, to move between them); the settings of the
chosen page are on the right. **General** holds the shortcut, theme, the copy sound, start-up, *Donate…*, *Contact support…*, *Check this
installation…*, *Receive from phone…*, the diagnostic log (with *View the log…*) and the update check (not in the Microsoft Store build);
**History & storage** what is kept (how many copies and pictures, formatting, letter case, reading text in pictures) and
*Encrypt the history on disk*; **Popup & pasting** how the popup looks and opens, and what happens after you choose a copy
(paste keys, per-program rules, keyboard layouts); **Search** what a search looks through, and everything you can type or press in
the search box. Then Groups, Passwords, Backup, Sync, Paste as and Translation.

The box at the top (**Ctrl+F**) searches the names, tooltips and section titles of every setting. Pages without a match are
dimmed in the list; the results list below names the page of each match. Choose one (click it, or press Enter) to open its
page, with the matches outlined and the setting focused. **Esc** clears the box first; press it again to close the window.

## Send a picture or text from your phone

Take a picture of a page, a sign or a screen with your phone and have its **text** on the computer, with no app on the phone,
no account and no server in between. For the other direction see [Your copies on an Android phone](#your-copies-on-an-android-phone).

1. On the computer: Settings › General › **Receive from phone…** (or run `clipitto --phone`). A window shows a QR code and the
   address under it.
2. On the phone (**on the same Wi-Fi** as the computer): scan the code with the camera and open the link. iPhone (Safari) and
   Android (Chrome, Firefox) both work.
3. Press **Take a picture** or **Choose from the gallery** (several pictures at once are sent one after another), or type or paste
   text in the box and press **Send text**. Each line on the phone says *Sent*, *Reading the text…* and *Done: N characters*.
4. In the window each item has a thumbnail, the recognized text (select it, read it), **Copy text** and **Paste** (it goes to the
   program you were in). The picture is kept in the history as a picture, and its text is added as a separate text copy, so
   a search finds it and you can paste it later. Text you typed on the phone is added to the history the same way.

What the phone sends is only the picture or the text. iPhone photos in HEIC format are turned into JPEG on the phone (largest
side 2400 pixels) before they are sent; if that fails, the original is sent and the computer says whether it can read it.

**The rules**
- Nothing listens until you open the window. The address works for **5 minutes** (a countdown is shown; *Extend 5 minutes* adds
  more, never more than 30 minutes in all) and stops when you press *Stop*, close the window, quit ClipItTo or use the
  panic key. After that the address does nothing.
- The address contains a random secret (128 bits). Only computers on your own network are answered (home network addresses such
  as 192.168.x.x, 10.x.x.x, 172.16-31.x.x; anything else is dropped without an answer). Nothing goes to the internet and
  no other computer or server is involved.
- **It is plain HTTP, not encrypted.** Anyone on your Wi-Fi who sees the address (it is on your screen and in the QR code)
  could send you a picture or text until it stops working. Do not use it on a network you do not trust.
- Limits: 4 connections at once, a picture up to 20 MB (and under 80 megapixels), typed text up to 100 KB, 30 pictures or
  texts per session. A picture is only data: it is decoded, kept in the history and never opened or run.
- If **no text recognition** is available on the computer, the picture is still kept and the phone and the window say why
  (the same reason as *Paste text from picture*; on Linux install Tesseract).
- Copies that look like a secret are handled by the usual rules (kept as a password copy with a master password, otherwise not kept).

**Your computer may ask once** to allow incoming connections (Windows Defender Firewall, macOS). Allow it **for private
networks only**. If you refuse, the phone cannot connect. On Linux with a firewall (ufw, firewalld) the random port is blocked
unless you allow the program; temporarily allowing the local network is enough.

**When it does not work**
- *The phone cannot open the address:* the phone must be on the same Wi-Fi. A **guest network** or a router setting called
  *client isolation* / *AP isolation* blocks phone-to-computer traffic: use the main network. A **VPN** on either device often
  routes around the local network: switch it off for this. If the computer has several networks (a VM, docker, WSL), pick
  another address in the list under the QR code.
- *"Failed: this address has stopped working":* the 5 minutes are over; open the window again (it makes a new code).
- *Text is empty or wrong:* take the picture straight on and in good light; the text is read by the same engine as
  *Paste text from picture* (Settings › History & storage › *Read pictures in*).

## Your copies on an Android phone

**ClipItTo for Android** (Android 11 and later) shows this computer's text copies and passwords on your phone, also when you are
away from home. It is a list to look things up and copy from: Android does not let an app record what you copy on the phone.

**Pair the phone (once).**
1. Install the app on the phone. On the computer open Settings › Sync › **Phones…** › **Pair a phone…**
   (it asks for your master password, if you set one).
2. In the app's menu choose **Pair with a PC** › **Scan the code** and point the phone at the screen (Android asks once whether the app
   may use the camera), or type the address and the code shown under the picture. Scan it only in ClipItTo: whoever has the code
   could fetch your copies. It works for one phone, for 5 minutes.

**Sync.** Each time you open the app on the same network as the computer, it fetches what changed; **Sync now** does it at any
moment. If you want it only then, tick **Sync only with Sync now** in the app's menu (off by default). It goes one way: nothing you
do on the phone changes the history on the computer, and what you delete on the computer goes from the phone at the next sync.

**Passwords.** The first time you open one, the app asks for your master password. After that your **fingerprint, face or the phone's
PIN** opens each password, every time. (On some phones the face is not secure enough for this and Android asks for the PIN.) The
phone needs a screen lock. A password is shown for 30 seconds at most, not in screenshots, and a copied one leaves the clipboard
after a minute or two (also when it is no longer the password: Android does not let the app look). After you change the master password on the computer, the app asks for it once more.

**What is on the phone:** every text copy that is pinned, starred or in a group, the 500 newest others, and the password copies.
Not: pictures, *Paste once* copies, copies that will be forgotten, and copies over 256 KB. When it is more than 4 MB of text, the oldest stay on the computer.

**Safety.** The phone and the computer talk directly over your home network, encrypted with a key that only the two have; no server
is involved. While a phone is paired, the computer listens for it (port 48211 or one of the next); if the firewall asks, allow it for
**private networks only**. On the phone the copies are encrypted and kept out of Android's backup.

**A lost phone:** remove it in *Phones…*. It gets nothing more, but it keeps what it has, so change your important passwords.
Text copies on it are protected by the phone's screen lock only. After the panic key, the phone
keeps its copies until its next sync. *Forget the PC* in the app's menu deletes everything it fetched.

If the app says *The PC was not found*: the computer must be on with ClipItTo running, the phone on the same Wi-Fi (not a guest
network), and the firewall must let ClipItTo through.

## AI tools and scripts

An AI tool (an assistant that can run commands on your computer) or a script of your own can work with your history through
the `clipitto` command. It is off until you turn it on: *Settings > General > Let AI tools and scripts use ClipItTo*
(`ai_access`). While it is off, every command below answers "AI access is off".

| Command | What it does |
|---|---|
| `clipitto --list [--count N]` | the latest copies, newest first, as JSON (20 unless you say, at most 100) |
| `clipitto --search "<words>" [--count N]` | the copies that match; the words work as in the search box, filters included |
| `clipitto --get <id>` | the whole text of one copy |
| `clipitto --copy <id>` | puts that copy on the clipboard |
| `clipitto --ask-password "<name>" [--where "<place>"]` | asks you to paste a password yourself (below) |
| `clipitto --ai-guide` | prints the guide for the tool (works while the setting is off too) |

**Passwords are off limits.** Password copies are never listed, found, read or put on the clipboard this way, and neither
are copies marked *Paste once*, nor ordinary copies that look like a key, a token, a card number or a generated password.
Their notes are not given either, and a tool cannot tell that they exist. When a tool needs a password it can only ask:
`--ask-password` shows you a notification that says which password the tool asks for and where it wants it. Nothing is
unlocked, and nothing is pasted. If you think it is the right place, go to that field, open ClipItTo and paste the
password yourself. The tool is not told whether you did, and it can ask at most once in ten seconds. The words in
quotation marks in that notification are the tool's own, so read
them as a request, not as a fact: check the window and the field yourself, and never paste a password into the tool's
own chat or terminal.

**The guide file.** *Settings > General > Create the AI guide file…* saves a Markdown file with these commands and rules.
Give it to the tool, or put it where the tool reads its instructions (for example a project's instructions file).
The file is the same for everyone; nothing of yours is in it.

**What to know before turning it on.**
- What an AI tool reads from your history, it may send to the company that runs it. ClipItTo itself sends nothing.
- The commands are open to every program that runs as you while the setting is on, not only to the tool you had in mind.
- The setting is your consent, not a wall: a program that runs as you could turn it on by editing the configuration
  file. ClipItTo shows a notification when that happens ("AI access was turned on in the configuration file").
- A password typed or copied as plain text that does not look like one (a short word, a phrase) is an ordinary copy,
  and a tool can read it. Only what ClipItTo keeps or recognises as a password is protected.
- A picture is listed by its label only; `--copy` can still put it on the clipboard.

## Donate and contact support

ClipItTo is free; donating is optional. *Settings › General › Donate…* only opens a web page in your browser when you
click it; ClipItTo itself makes no connection.

*Settings › General › Contact support…* opens a new e-mail to **support@cohenzco.com** in your mail program, with the ClipItTo
version and your system in the subject. It also copies the address, and a short note says so: with no mail program set
up, paste it into any mail. Nothing is sent until you send it yourself, and ClipItTo adds no copies, settings or
logs; if you want to include the [diagnostic log](#when-something-does-not-work-the-diagnostic-log), attach it yourself (look
through it first). You can also write to that address directly, or open an issue on
[GitHub](https://github.com/NiMiZ/ClipItTo/issues).

## Check for updates

Where: *Settings › General › Check for updates…*, and the tray menu on Windows, macOS and the Linux desktops that show tray
icons (KDE, Xfce, Ubuntu's top bar). Plain GNOME shows no tray icons, so there it is in Settings.

*Settings › General › Check for updates…* (on Windows and macOS also the tray / menu-bar menu) asks whether a newer ClipItTo
exists. ClipItTo makes **no connection at all unless you click it**, or turn on *Look for a new version when ClipItTo starts*
(off by default; then it asks at most once a day, shortly after start, and says something only if a newer version is out and you
have not already chosen *Later* for that version; the choice is kept in a small file next to the history and never sent).

- **What is sent:** one HTTPS request to `https://cohenzco.com/api/apps/clipitto/latest` with the ClipItTo **version** (for example
  `0.18.0`) and the **platform** (`windows`, `linux` or `macos`) in the address, and `ClipItTo/<version>` as the program name, plus the ordinary headers every HTTP request has (host, accept).
  The server necessarily sees your **IP address**, as any web server does.
- **What is not sent:** nothing you copied, no computer or user id, no cookies, no settings, no list of programs.
- **What happens:** the request runs in the background (it gives up after 8 seconds, is never repeated, and does not follow
  redirects). If a newer version exists you see *ClipItTo X is available (you have Y)* with **Download** (opens the download
  page on `cohenzco.com` in your browser, only if the address is on `cohenzco.com`) and **Later**; otherwise *You are up to
  date (Y)*, or *Could not check for updates. Try again later.* ClipItTo never downloads, installs or runs anything itself.
- The log says only that a check ran and how it ended (update available, up to date, failed).
- In the config file: `update_check_auto = false` (the default).
- In the Microsoft Store version (an MSIX package, see [microsoft-store.md](microsoft-store.md)) there is no update check at all:
  the Store updates the app, the menu item and the Settings rows are not shown, and nothing connects to the internet.

## When something does not work: Check this installation

Start here. *Check this installation* tells you what works and what does not, one line per check, each with **PASS**, **WARN**,
**FAIL** or **SKIPPED**, a plain reason and what to do about it.

- **In Settings:** *General › Check this installation…* opens a window with the results and a *Copy report* button (it puts the
  report text on the clipboard, without ClipItTo recording it as a copy). Here the paste check also works: it types the paste keys
  into the small test box in the window and looks whether the text arrived.
- **From a command line:** `clipitto --selftest` prints the same report and exits with 1 when any check FAILed (warnings and
  skipped checks do not count), 0 otherwise. It needs the daemon to be running; it does not test typing a paste (no box), so that
  line says SKIPPED.

What it checks: the program and session; the capture backend and whether it is degraded (with the fix, for example the GNOME
extension); that capture really sees a copy (a short test text is put on the clipboard, must appear in the history, and is then
deleted again, securely); the global shortcut and the reason if it is taken; paste; the history database (opens, integrity check,
schema, writable, free disk space); the settings file (the same warnings the daemon logs); the diagnostic log (can be written, its
path); the keyrings (history key, password match key, sync key), asking the real keyring only where encryption, a master password
or sync is on; the password chain (name box, match key, master password state, the `detect_*` switches, the last name box); which
paste keys a program in front gets (only the rule that matched); the GNOME extension answering; the screen-lock watcher;
translation packs and text recognition; sync (folder, passphrase, last result); auto-forget and the panic key; Windows Hello /
Touch ID. A check that does not apply on your system says SKIPPED and why. Every check has a time limit: one that does not answer
(a locked keyring waiting for you, a network folder that is gone) shows as FAIL *did not answer in N s*, and the others go on.

**Privacy.** The report holds versions, the platform, on/off settings, counts, language-pack ids and the paths of ClipItTo's
own files (settings, history, log). It never holds what you copied, window titles, passwords, keys or the names of copies, so it
is meant to be pasted into a bug report. The test copy is taken out of the history right away; the clipboard may still hold it
(short text starting "ClipItTo self-test copy"). The diagnostic log below is separate.

## When something does not work: the diagnostic log

(Run *Check this installation* above first; the log is for what it cannot tell you.)
`clipitto --status` shows the daemon's state in a few lines (the password feature has its own `password_feature` line:
which settings are on, whether the key that recognises copied passwords is available, and what the last "name this
password" box did).

For the reason behind a missing box or a copy that was not kept, turn the diagnostic log on. Normally ClipItTo writes almost
nothing to a log; with the log on it writes what it does (its debug lines), each with the time, to a file you can send.

- **In Settings:** tick *Write a diagnostic log (for troubleshooting)* (`debug_log = true` in `config.toml`), repeat what went
  wrong, and send the file. Unticking it stops the log and **deletes** the file. No restart is needed.
- **To read it:** Settings › General › *View the log…* shows the newest lines (up to 5,000, from the last 1 MB) and follows the log while it is
  open; scroll up or select text and it waits. Type a word to see only the lines with it, such as `warning` or `password`.
  *Copy* copies the selected text, or all the lines shown, without adding it to your history.
- **From a command line**, for one run, including the start-up: `clipitto-daemon --verbose` (on Windows quit ClipItTo first, then in
  PowerShell `& "C:\Program Files\ClipItTo\bin\clipitto-daemon.exe" --verbose`, with the path of your installation; on macOS
  `/Applications/ClipItTo.app/Contents/MacOS/clipitto-daemon --verbose`). The lines also appear in the terminal on Linux and macOS.

The file is `debug.log` in the same folder as the history: `%LOCALAPPDATA%\clipitto\` on Windows,
`~/.local/share/clipitto/` on Linux, `~/Library/Application Support/clipitto/` on macOS.

The file is created readable by you only (Linux and macOS; on Windows your user folder's permissions apply, as for the history), a
symbolic link at its path is refused, and it is emptied each time the log is switched on. At 2 MB it becomes `debug.log.1` and a new
`debug.log` starts, so the newest lines are always there (at most 4 MB in all). It does **not** contain what you copied (text,
pictures, passwords, notes, group names). It **does** contain file paths (with your user name), error messages and the times things happened,
for example when a password was copied and whether it was kept (*password copied: kept, encrypted*; never the password, its note or
the app it came from), so look at it before sending it to anyone. Unticking the
setting deletes both files; quitting ClipItTo leaves them, and `--verbose` never deletes them.
