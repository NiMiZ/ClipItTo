#include "SearchBar.h"

#include "PasswordVault.h"
#include "SearchHelp.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>

namespace clipitto::ui {

SearchBar::SearchBar(QWidget* parent) : QLineEdit(parent)
{
    setPlaceholderText(tr("Search clipboard history…"));
    setClearButtonEnabled(true);
    setToolTip(tr("Type /? for the list of what this box understands.\n"
                  "Words and filters: img: text: pin: star: group:work note:todo today: since:3d\n"
                  "Regular expression: re:^https?://.*\\.pdf$ (ignores case; start the pattern with "
                  "(?-i) to match case; use \\s for a space or put the pattern in quotes). Only the first 20,000 "
                  "characters of each copy are tried, and the search stops after 0.3 s. Passwords are never "
                  "searched inside by these: type pw: and a space to search them (what you type is hidden)."));
    connect(this, &QLineEdit::textChanged, this, &SearchBar::onTextChanged);
}

void SearchBar::setPasswordKeyword(const QString& keyword)
{
    if (keyword.isEmpty() || keyword == m_keyword) {
        return;
    }
    if (m_passwordMode) {
        leavePasswordMode();
    }
    m_keyword = keyword;
}

void SearchBar::leavePasswordMode()
{
    if (!m_passwordMode) {
        return;
    }
    m_passwordMode = false;
    clipitto::PasswordVault::wipe(m_secret);
    setAcceptDrops(true);
    emit passwordQueryChanged(QString(), false);
    if (text().startsWith(m_activePrefix)) {
        m_updating = true;
        setText(m_activePrefix.chopped(1)); // the prefix without its space
        m_updating = false;
    }
}

QString SearchBar::matchPrefix(const QString& text) const
{
    const QString keyword = m_keyword + QLatin1Char(' ');
    if (text.startsWith(keyword)) {
        return keyword;
    }
    const QString pw = clipitto::searchhelp::passwordPrefix() + QLatin1Char(' ');
    if (text.startsWith(pw, Qt::CaseInsensitive)) {
        return text.left(pw.size()); // as typed
    }
    return QString();
}

void SearchBar::onTextChanged(const QString& text)
{
    if (m_updating) {
        return;
    }
    if (m_passwordMode) {
        // Cleared or edited past the keyword (the clear button, select-all + type, ...).
        if (!text.startsWith(m_activePrefix)) {
            m_passwordMode = false;
            clipitto::PasswordVault::wipe(m_secret);
            setAcceptDrops(true);
            emit passwordQueryChanged(QString(), false);
        }
        return;
    }
    if (const QString entered = matchPrefix(text); !entered.isEmpty()) {
        // Typed, or pasted in one go ("p[] hunter2"): what follows goes out of the line edit.
        m_passwordMode = true;
        m_activePrefix = entered;
        startSecret();
        QString rest = text.mid(entered.size());
        m_secret.append(rest.constData(), rest.size());
        clipitto::PasswordVault::wipe(rest);
        setAcceptDrops(false);
        showMasked();
        emit passwordQueryChanged(m_secret, true);
    }
}

void SearchBar::startSecret()
{
    // Room up front: a buffer that grows leaves its old, unwiped copy behind.
    clipitto::PasswordVault::wipe(m_secret);
    m_secret.reserve(1024);
}

void SearchBar::showMasked()
{
    m_updating = true;
    setText(m_activePrefix + QString(m_secret.size(), QLatin1Char('*')));
    setCursorPosition(int(text().size()));
    m_updating = false;
}

void SearchBar::appendSecret(const QString& typed)
{
    QString clean = typed;
    clean.remove(QLatin1Char('\n')).remove(QLatin1Char('\r'));
    if (clean.isEmpty()) {
        return;
    }
    m_secret.append(clean.constData(), clean.size());
    clipitto::PasswordVault::wipe(clean);
    showMasked();
    emit passwordQueryChanged(m_secret, true);
}

void SearchBar::inputMethodEvent(QInputMethodEvent* event)
{
    if (!m_passwordMode) {
        QLineEdit::inputMethodEvent(event);
        return;
    }
    appendSecret(event->commitString()); // never shown as a preedit string
    event->accept();
}

void SearchBar::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_passwordMode) {
        event->accept(); // no copy/paste menu over a hidden password
        return;
    }
    QLineEdit::contextMenuEvent(event);
}

void SearchBar::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_passwordMode && event->button() == Qt::MiddleButton) {
        event->accept(); // X11 would insert the primary selection in clear
        return;
    }
    QLineEdit::mouseReleaseEvent(event);
}

void SearchBar::keyPressEvent(QKeyEvent* event)
{
    if (!m_passwordMode && event->matches(QKeySequence::Paste)) {
        // Pasting "p[] hunter2" (or "hunter2" after a typed "p[] "): straight into the hidden
        // text, so the password never enters the line edit.
        const int start = hasSelectedText() ? selectionStart() : cursorPosition();
        const QString pasted = QGuiApplication::clipboard()->text();
        QString combined = text().left(start) + pasted;
        if (const QString entered = matchPrefix(combined); !entered.isEmpty()) {
            m_passwordMode = true;
            m_activePrefix = entered;
            startSecret();
            setAcceptDrops(false);
            m_updating = true;
            setText(m_activePrefix);
            m_updating = false;
            appendSecret(combined.mid(entered.size()));
            clipitto::PasswordVault::wipe(combined);
            if (m_secret.isEmpty()) {
                emit passwordQueryChanged(m_secret, true);
            }
            return;
        }
    }
    if (m_passwordMode) {
        // Only typing, Backspace and paste edit the hidden text; the cursor stays at the end.
        if (event->matches(QKeySequence::Paste)) {
            appendSecret(QGuiApplication::clipboard()->text());
            return;
        }
        if (event->key() == Qt::Key_Backspace) {
            if (m_secret.isEmpty()) {
                leavePasswordMode(); // back to "p[]" / "pw:", a normal search
            } else {
                m_secret[m_secret.size() - 1] = QChar(); // what is erased does not stay behind in the buffer
                m_secret.chop(1);
                showMasked();
                emit passwordQueryChanged(m_secret, true);
            }
            return;
        }
        const QString typed = event->text();
        const bool control = event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
        if (!typed.isEmpty() && typed.at(0).isPrint() && !control) {
            appendSecret(typed);
            return;
        }
        switch (event->key()) {
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Home:
        case Qt::Key_End:
        case Qt::Key_Delete:
            return; // no moving into, or editing inside, the hidden text
        default:
            break;
        }
        if (control && event->key() != Qt::Key_A) {
            return; // no cut/copy/undo of the masked text either
        }
    }
    if ((event->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier) {
        // The list's shortcuts, for the copy selected below, while the search box has the focus.
        switch (event->key()) {
        case Qt::Key_E:
            emit editNoteRequested();
            return;
        case Qt::Key_G:
            emit editGroupRequested();
            return;
        case Qt::Key_S:
            emit toggleFavoriteRequested();
            return;
        case Qt::Key_P:
            emit togglePinRequested();
            return;
        default:
            break;
        }
    }
    if (event->key() == Qt::Key_F2 && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
        emit renameRequested();
        return;
    }
    switch (event->key()) {
    case Qt::Key_Down:
        emit stepRequested(1);
        return;
    case Qt::Key_Up:
        emit stepRequested(-1);
        return;
    case Qt::Key_PageDown:
        emit focusListRequested();
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if ((event->modifiers() & ~Qt::KeypadModifier) == (Qt::ControlModifier | Qt::ShiftModifier)) {
            emit pasteOnceRequested();
        } else if (event->modifiers() & Qt::ShiftModifier) {
            emit pasteAsRequested();
        } else {
            emit activateRequested();
        }
        return;
    case Qt::Key_Delete:
        // With nothing to delete after the cursor (an empty box, or at its end), Delete acts
        // on the copy selected below; elsewhere it edits the text as usual.
        if (event->modifiers() == Qt::NoModifier && cursorPosition() == text().size() && !hasSelectedText()) {
            emit deleteCurrentRequested();
        } else {
            QLineEdit::keyPressEvent(event);
        }
        return;
    case Qt::Key_Right:
        if (text().isEmpty()) {
            emit openGroupsRequested();
            return;
        }
        [[fallthrough]];
    default:
        QLineEdit::keyPressEvent(event);
    }
}

} // namespace clipitto::ui
