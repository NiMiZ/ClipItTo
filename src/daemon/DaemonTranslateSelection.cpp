// Translate selection: a shortcut (or `clipitto --translate-selection`) that shows the text selected in any program,
// translated on this computer. The text is never logged; a password manager's marked copy is never shown.

#include "Daemon.h"

#include "ClipFilter.h"
#include "PopupWindow.h"
#include "SyntheticPaste.h"
#include "db/Repository.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMimeData>
#include <QTimer>

#include <memory>

namespace clipitto {

namespace {

Q_LOGGING_CATEGORY(lcTranslateSelection, "clipitto.daemon.translateselection")

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
constexpr int kKeysUpWaitMs = 1000; // the shortcut's keys must be let go before Ctrl+C, or it becomes Ctrl+Alt+C
constexpr int kCopyWaitMs = 800; // how long the program in front gets to put the selection on the clipboard
constexpr int kPollMs = 15;

QStringList clipboardFormats()
{
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    return data ? data->formats() : QStringList();
}
#endif

} // namespace

void Daemon::translateSelection()
{
    if (!m_popup || m_translatingSelection) {
        return;
    }
    rememberPasteTarget(); // Paste in the window goes back to the program the text came from
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    m_translatingSelection = true;
    const qint64 before = clipboardChangeCount();
    auto* poll = new QTimer(this);
    poll->setInterval(kPollMs);
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto copied = std::make_shared<bool>(false);
    const auto finish = [this, poll](const QString& text, const QStringList& formats, const QString& problem) {
        poll->stop();
        poll->deleteLater();
        m_translatingSelection = false;
        if (!problem.isEmpty()) {
            m_popup->showTranslationNote(problem);
            return;
        }
        showSelectionTranslated(text, formats);
    };
    connect(poll, &QTimer::timeout, this, [=, this] {
        if (!*copied) {
            if (modifierKeysHeld() && clock->elapsed() < kKeysUpWaitMs) {
                return;
            }
            *copied = true;
            if (!copyWithSyntheticKeys()) {
#ifdef Q_OS_MACOS
                finish({}, {}, tr("Translate selection needs the Accessibility permission (System Settings › Privacy & "
                                  "Security › Accessibility), the same one pasting uses."));
#else
                finish({}, {}, tr("The selected text could not be copied."));
#endif
                return;
            }
            clock->restart();
            return;
        }
        const bool changed = clipboardChangeCount() != before;
        if (!changed && clock->elapsed() < kCopyWaitMs) {
            return;
        }
        if (!changed) {
            qCInfo(lcTranslateSelection) << "nothing was copied: no selection";
            finish({}, {}, tr("Nothing is selected. Select some text, then press the shortcut again."));
            return;
        }
        finish(QGuiApplication::clipboard()->text(), clipboardFormats(), QString());
    });
    poll->start();
#else
    // Linux: the selected text is the PRIMARY selection (X11; a Wayland program may not hand it over), else the latest copy.
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (clipboard->supportsSelection()) {
        const QString selected = clipboard->text(QClipboard::Selection);
        if (!selected.trimmed().isEmpty()) {
            showSelectionTranslated(selected, clipboard->mimeData(QClipboard::Selection)
                                                  ? clipboard->mimeData(QClipboard::Selection)->formats()
                                                  : QStringList());
            return;
        }
    }
    for (const Entry& entry : m_repo->recent(1, /*unsavedOnly=*/false)) {
        if (!entry.secret && !entry.image) {
            showSelectionTranslated(entry.content, {});
            return;
        }
    }
    m_popup->showTranslationNote(tr("Nothing is selected. Select some text (or copy it), then try again."));
#endif
}

void Daemon::showSelectionTranslated(const QString& text, const QStringList& formats)
{
    if (ClipFilter::isSensitive(formats)) {
        // A password manager marked it: never put on the screen, never sent to a translation engine.
        m_popup->showTranslationNote(tr("The selection was marked as a password: it is not translated."));
        return;
    }
    m_popup->showTranslationFor(text);
}

} // namespace clipitto
