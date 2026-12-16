#pragma once

#include <QByteArray>
#include <QString>

#include <future>

class QClipboard;

namespace clipitto {

class ClipFilter;
class DesktopIntegration;

// Puts a history entry back on the system clipboard. The capture filter is told first,
// so the resulting clipboard-change echo is not recorded as a new copy.
class ClipboardWriter {
public:
    // `integration` may be null. When available it owns the clipboard on our behalf, which
    // works without focus and survives daemon restarts.
    ClipboardWriter(QClipboard* clipboard, ClipFilter& filter, DesktopIntegration* integration = nullptr);

    // Without an integration on Wayland, this must run while one of our windows has focus.
    void setText(const QString& text);
    void setFilledSnippet(const QString& text); // like setText; see ClipFilter::noteOwnFilled
    // A password copy (or a Paste once text, which is handled the same way: it is taken off the clipboard again
    // by clearPasted()): the text with the markers password managers set, so other clipboard
    // managers (and Windows' clipboard history) skip it too. Through the GNOME extension the
    // markers can't be added (the shell takes one format per write); the text goes alone.
    void setPassword(const QString& text);
    // A copy with its formatted (HTML) version too. Always through the Qt clipboard: the GNOME extension
    // takes one format per write, so it can't carry both. (Without an integration on Wayland this needs focus, as
    // for every write; the popup still has it when a copy is chosen.)
    void setRich(const QString& text, const QString& html);
    enum class ClearResult {
        Cleared, // the clipboard was emptied
        NothingPending, // no password of ours is waiting (none pasted, or a newer copy was captured since)
        Changed, // the clipboard holds something else now (or we no longer own it): left alone
        Unsupported, // the system did not let us empty it (a Wayland client without focus or helper)
    };
    // A pasted password's time is up: empties the clipboard, but only if it still holds that very paste. Never
    // clears something newer. Per system: macOS compares the pasteboard's change count; Windows and X11/Wayland
    // (Qt) read the clipboard back and clear it only if it still holds the password (compared by hash); through
    // the GNOME extension (which cannot be read back) a newer copy seen by the capture is the only check.
    // The clearing itself is not recorded: an empty clipboard is never a copy.
    ClearResult clearPassword() { return clearPasted(); }
    // The same for whatever was pasted last as a password or a Paste once copy (text or picture).
    ClearResult clearPasted();
    // The panic key: empties the system clipboard whatever it holds (text, a picture, files, a password, something
    // another program put there), and forgets any pending paste clear. Cleared, or Unsupported when the system did not let
    // us (a Wayland client without focus or helper: the content is still offered after the call). Through the GNOME
    // extension (which cannot be read back) the answer is Cleared once the extension was asked. Also empties the
    // X11 primary selection where there is one. Never reads or logs the content.
    ClearResult clearAll();
    // A picture (PNG) from the history; `pixelHash` lets the capture filter ignore its echo. With `once` (a Paste once
    // picture) clearPasted() takes it off the clipboard again, if the clipboard still holds that picture.
    void setImage(const QByteArray& png, const QString& pixelHash, bool once = false);

private:
    QClipboard* m_clipboard;
    ClipFilter& m_filter;
    DesktopIntegration* m_integration;
    void writeText(const QString& text);
    ClearResult clearPastedImage();
    // The hash of the pixels of a pasted Paste once picture, made on a worker thread; not valid = none.
    std::shared_future<QByteArray> m_pendingImage;
    long m_macChangeCount = -1; // the pasteboard's change count after our password paste (macOS), -1 = none
};

} // namespace clipitto
