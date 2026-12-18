#include "LogWindow.h"

#include "DebugLog.h"

#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>

namespace clipitto::ui {

namespace {

QStringList linesOf(const QByteArray& log)
{
    return QString::fromUtf8(log).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

} // namespace

LogWindow::LogWindow(QString logPath, TextCopier copyText, QWidget* parent)
    : QDialog(parent)
    , m_path(std::move(logPath))
    , m_copyText(std::move(copyText))
    , m_summary(new QLabel(this))
    , m_filter(new QLineEdit(this))
    , m_view(new QPlainTextEdit(this))
    , m_copy(new QPushButton(tr("Copy"), this))
{
    setWindowTitle(tr("Diagnostic log"));
    setObjectName(QStringLiteral("logWindow"));
    m_summary->setWordWrap(true);
    m_filter->setPlaceholderText(tr("Show only lines with… (for example: warning, password)"));
    m_filter->setClearButtonEnabled(true);
    m_view->setReadOnly(true);
    m_view->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_view->setMaximumBlockCount(kMaxLines); // the view drops the oldest line itself when new ones are added
    m_view->setLayoutDirection(Qt::LeftToRight);
    m_view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_view->setPlaceholderText(tr("Nothing to show. If the log is off, tick \"Write a diagnostic log\" in Settings, press OK, "
                                  "repeat what went wrong, and open this window again."));
    m_copy->setToolTip(tr("Copies the selected text, or all the lines shown here. It is not added to your history."));
    // The view's own Copy (Ctrl+C, the right-click menu) would be recorded as a copy: both go through copy() instead.
    m_view->installEventFilter(this);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu menu(this);
        menu.addAction(tr("Copy"), this, &LogWindow::copy)->setEnabled(m_copy->isEnabled());
        menu.addAction(tr("Select all"), m_view, &QPlainTextEdit::selectAll);
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    });
    auto* privacy = new QLabel(tr("The log never contains what you copied, passwords, or their notes. It does contain file paths "
                                  "(with your user name), error messages and the times things happened, also when a password was "
                                  "copied. Look at it before you send it."),
                               this);
    privacy->setWordWrap(true);
    privacy->setEnabled(false); // dim

    auto* close = new QPushButton(tr("Close"), this);
    // Enter in the filter box must not press a button.
    m_copy->setAutoDefault(false);
    close->setAutoDefault(false);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_copy);
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_summary);
    layout->addWidget(privacy);
    layout->addLayout(buttons);
    resize(860, 560);

    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_copy, &QPushButton::clicked, this, &LogWindow::copy);
    connect(m_filter, &QLineEdit::textChanged, this, &LogWindow::render);
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &LogWindow::follow);
    refresh();
}

bool LogWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Cut)) {
            if (m_view->textCursor().hasSelection()) {
                copy();
            }
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void LogWindow::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    m_timer.start();
}

void LogWindow::hideEvent(QHideEvent* event)
{
    m_timer.stop();
    QDialog::hideEvent(event);
}

// A log read again replaces the text, so wait while the user is reading older lines or has selected some.
void LogWindow::follow()
{
    const QScrollBar* bar = m_view->verticalScrollBar();
    if (bar->value() >= bar->maximum() && !m_view->textCursor().hasSelection()) {
        refresh();
    }
}

// Once a second while the window is open, so the usual case (nothing new) must cost next to nothing: one look at the older
// part's size and time, and one at the current file's size. Only added lines are read, and only they are laid out.
void LogWindow::refresh()
{
    const QFileInfo rotated(debuglog::rotatedPath(m_path));
    if (m_end < 0 || m_appended > kMaxBytes || debuglog::generation() != m_generation || rotated.size() != m_rotatedSize
        || rotated.lastModified() != m_rotatedAt) {
        reload();
        return;
    }
    const std::optional<QByteArray> added = debuglog::readFrom(m_path, m_end, &m_end);
    if (!added) {
        reload(); // shorter than what was read: another log
        return;
    }
    m_appended += added->size();
    append(linesOf(*added));
}

void LogWindow::reload()
{
    const QFileInfo rotated(debuglog::rotatedPath(m_path));
    m_rotatedSize = rotated.size();
    m_rotatedAt = rotated.lastModified();
    m_appended = 0;
    m_generation = debuglog::generation(); // before the read: a change during it means one more whole read, never a missed one
    const bool first = m_end < 0;
    QStringList lines = linesOf(debuglog::tail(m_path, kMaxBytes, &m_end));
    if (first || lines != m_lines) {
        m_lines = std::move(lines);
        render();
    }
}

void LogWindow::append(const QStringList& added)
{
    if (added.isEmpty()) {
        return;
    }
    m_lines += added;
    const QString filter = m_filter->text().trimmed();
    const QStringList shown = filter.isEmpty() ? added : added.filter(filter, Qt::CaseInsensitive);
    if (!shown.isEmpty()) {
        m_found += shown.size();
        m_view->appendPlainText(shown.join(QLatin1Char('\n'))); // stays at the end when it was there
        m_copy->setEnabled(true);
    }
    showSummary();
}

void LogWindow::render()
{
    const QString filter = m_filter->text().trimmed();
    QStringList lines = filter.isEmpty() ? m_lines : m_lines.filter(filter, Qt::CaseInsensitive);
    m_found = lines.size();
    if (m_found > kMaxLines) {
        lines = lines.last(kMaxLines);
    }
    m_view->setPlainText(lines.join(QLatin1Char('\n')));
    m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
    m_copy->setEnabled(!lines.isEmpty());
    showSummary();
}

void LogWindow::showSummary()
{
    m_summary->setText(m_found > kMaxLines ? tr("The newest %1 of %2 lines.").arg(kMaxLines).arg(m_found)
                                           : tr("%1 of %2 lines.").arg(m_found).arg(m_lines.size()));
}

void LogWindow::copy()
{
    const QTextCursor cursor = m_view->textCursor();
    QString text = cursor.hasSelection() ? cursor.selectedText() : m_view->toPlainText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n')); // how a selection marks its line ends
    if (m_copyText) {
        m_copyText(text);
    } else {
        QApplication::clipboard()->setText(text);
    }
}

} // namespace clipitto::ui
