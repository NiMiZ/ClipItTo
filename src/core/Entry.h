#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace clipitto {

struct Entry {
    qint64 id = 0;
    QString content;
    QString note; // tag_or_note; empty when unset
    QString group; // group_name; empty when unset
    bool favorite = false; // starred: in its group (listed first), or in Favorites when ungrouped
    int pinPosition = -1; // order in the Pinned list; -1 when not pinned
    QDateTime createdAt;
    QDateTime lastUsed;

    // An image copy: `content` is its label ("Image 1920×1080", what search matches), the
    // picture itself stays in the database (Repository::imageData) except a small thumbnail.
    bool image = false;
    int imageWidth = 0;
    int imageHeight = 0;
    QByteArray thumbnail; // PNG, at most kThumbnailSize on each side
    QString contentHash; // content_hash: for images "image:<sha256 of the pixels>"

    // A password copy: `content` is only its label ("Password"); the password is stored sealed
    // (Repository::sealedSecret) and shown or pasted only after an unlock.
    bool secret = false;

    // A text copy that also has its formatted (HTML) version, which "Paste with formatting" puts back
    // (Repository::richText).
    bool rich = false;

    // Put in its group automatically (auto grouping), not by the user: shown with an "auto" tag.
    bool autoFiled = false;

    // Marked "Paste once": removed from the history right after it is pasted from ClipItTo (shown with a "once" tag).
    bool pasteOnce = false;

    // Removes itself some time after it was copied (a "forget" rule for its program, AppRules.h).
    bool forgets = false;

    // A snippet: {date}, {clipboard}, {ask:Name}… in its text are filled in when it is pasted (Snippet.h; "snippet" tag).
    bool snippet = false;

    bool pinned() const { return pinPosition >= 0; }
    // Saved items are immune to pruning and rank first in search.
    bool isSaved() const { return favorite || !group.isEmpty() || pinned(); }

    // The note is shown as the title when set; otherwise the clipboard text itself.
    QString displayTitle() const { return note.isEmpty() ? content : note; }
};

// A place in a list that is newest first: right behind this copy. It stays where it is when the copy itself is deleted or
// used again. The default is the top of the list.
struct ListPlace {
    QDateTime lastUsed;
    qint64 id = 0;
};

// How a new copy leaves the history again, decided when it arrives.
struct CopyMarks {
    bool once = false; // Paste once
    QDateTime forgetAt; // removed then; invalid = never
};

} // namespace clipitto
