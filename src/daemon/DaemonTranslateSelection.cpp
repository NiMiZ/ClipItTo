// Translate selection: a shortcut (or `clipitto --translate-selection`) that shows the text selected in any program,
// translated on this computer. The text is never logged; a copy a password manager marks is never read, shown or
// translated.

#include "Daemon.h"

#include "ClipFilter.h"
#include "NativeClipboard.h"
#include "PopupWindow.h"
#include "SelectionCheck.h"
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
#endif

} // namespace

void Daemon::translateSelection()
{
    // One at a time: a second press while the first is copying, translating or showing its answer would send another
    // Ctrl+C and change where that answer's Paste goes.
    if (!m_popup || m_translatingSelection || m_popup->isBusy() || m_popup->hasOpenDialog()) {
        return;
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (foregroundIsTerminal()) {
        // Ctrl+C in a terminal stops the program running there when nothing is selected.
        m_popup->showTranslationNote(tr("In a terminal, copy the text first, then press Ctrl+T in ClipItTo's popup on it."));
        return;
    }
    rememberPasteTarget(); // Paste in the window goes back to the program the text came from
    m_translatingSelection = true;
    const quint64 epoch = m_panicEpoch;
    const qint64 before = clipboardChangeCount();
    auto* poll = new QTimer(this);
    m_selectionPoll = poll;
    poll->setInterval(kPollMs);
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto copied = std::make_shared<bool>(false);
    const auto stop = [this, poll] {
        poll->stop();
        poll->deleteLater();
        m_translatingSelection = false;
    };
    connect(poll, &QTimer::timeout, this, [=, this] {
        if (m_panicEpoch != epoch) {
            stop(); // a panic came: nothing is copied or shown any more
            return;
        }
        if (!*copied) {
            if (modifierKeysHeld()) {
                if (clock->elapsed() < kKeysUpWaitMs) {
                    return;
                }
                stop(); // still held: Ctrl+C now would be another shortcut (Ctrl+Alt+C, Win+Ctrl+C)
                m_popup->showTranslationNote(tr("Let go of the shortcut's keys, and the selection is translated."));
                return;
            }
            *copied = true;
            if (!copyWithSyntheticKeys()) {
                stop();
#ifdef Q_OS_MACOS
                m_popup->showTranslationNote(tr("Translate selection needs the Accessibility permission (System Settings › "
                                                "Privacy & Security › Accessibility), the same one pasting uses."));
#else
                m_popup->showTranslationNote(tr("The selected text could not be copied."));
#endif
                return;
            }
            clock->restart();
            return;
        }
        if (clipboardChangeCount() == before) {
            if (clock->elapsed() < kCopyWaitMs) {
                return;
            }
            stop();
            qCInfo(lcTranslateSelection) << "nothing was copied: no selection";
            m_popup->showTranslationNote(tr("Nothing is selected. Select some text, then press the shortcut again."));
            return;
        }
        // Read straight from the system, markers first: a marked copy's text is never read (readMarkedText false).
        const qint64 count = clipboardChangeCount();
        const capture::NativeClipboardRead read = capture::readNativeClipboard(/*readMarkedText=*/false);
        const SelectionCheck check = checkSelection(read);
        if ((check == SelectionCheck::Busy || clipboardChangeCount() != count) && clock->elapsed() < kCopyWaitMs) {
            return; // the program is still writing it: read again on the next tick
        }
        stop();
        switch (check) {
        case SelectionCheck::Ok:
            m_popup->showTranslationFor(read.text);
            break;
        case SelectionCheck::Marked:
            m_popup->showTranslationNote(tr("The selection was marked as a password: it is not shown or translated."));
            break;
        case SelectionCheck::Busy:
        case SelectionCheck::Empty:
            m_popup->showTranslationNote(tr("The selection has no text to translate."));
            break;
        }
    });
    poll->start();
#else
    // Linux: the selected text is the PRIMARY selection (X11; a Wayland program may not hand it over), else the latest copy.
    rememberPasteTarget();
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (clipboard->supportsSelection()) {
        const QMimeData* data = clipboard->mimeData(QClipboard::Selection);
        const QStringList formats = data ? data->formats() : QStringList();
        // The markers first: a marked selection's text is not read.
        if (ClipFilter::isSensitive(formats) || ClipFilter::isTransient(formats)) {
            m_popup->showTranslationNote(tr("The selection was marked as a password: it is not shown or translated."));
            return;
        }
        const QString selected = data ? data->text() : QString();
        if (!selected.trimmed().isEmpty()) {
            m_popup->showTranslationFor(selected);
            return;
        }
    }
    runAutoForget(); // a copy that is due to be forgotten is not shown
    for (const Entry& entry : m_repo->recent(1, /*unsavedOnly=*/false)) {
        if (!entry.secret && !entry.image) {
            m_popup->showTranslationFor(entry.content);
            return;
        }
    }
    m_popup->showTranslationNote(tr("Nothing is selected. Select some text (or copy it), then try again."));
#endif
}

void Daemon::cancelTranslateSelection()
{
    if (m_selectionPoll) {
        m_selectionPoll->stop();
        m_selectionPoll->deleteLater();
    }
    m_translatingSelection = false;
}

} // namespace clipitto
