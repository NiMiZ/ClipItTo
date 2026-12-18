#pragma once

#include <QDateTime>
#include <QDialog>
#include <QStringList>
#include <QTimer>

#include <functional>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace clipitto::ui {

// The diagnostic log (core/DebugLog), read only: the newest lines, a filter, and a Copy button. It follows the log while it is
// open, unless the user scrolled up or selected text. Shown from Settings > General > View the log.
class LogWindow : public QDialog {
    Q_OBJECT

public:
    using TextCopier = std::function<void(const QString&)>;
    static constexpr qint64 kMaxBytes = 1024 * 1024; // read from the end of the log
    static constexpr int kMaxLines = 5000; // shown

    // `copyText` puts text on the clipboard as an own write, so the log is not recorded as a copy. Null: the plain clipboard.
    LogWindow(QString logPath, TextCopier copyText, QWidget* parent = nullptr);

    void refresh(); // shows what was added to the log; all of it again when the log was rotated, restarted or deleted

    QPlainTextEdit* view() const { return m_view; }
    QLineEdit* filterEdit() const { return m_filter; }
    QPushButton* copyButton() const { return m_copy; }
    QLabel* summaryLabel() const { return m_summary; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void follow();
    void reload(); // reads the end of the log again
    void append(const QStringList& added); // new lines go under the ones shown
    void render(); // all the lines again, for a new filter or a log read again
    void showSummary();
    void copy();

    QString m_path;
    TextCopier m_copyText;
    QStringList m_lines; // the log as read, split once
    qsizetype m_found = 0; // of them, how many the filter lets through
    qint64 m_end = -1; // how far the current file was read; -1 before the first read
    qint64 m_appended = 0; // bytes added since the last whole read
    qint64 m_rotatedSize = 0; // the older part as last seen: a change means the log was rotated
    QDateTime m_rotatedAt;
    quint64 m_generation = 0; // debuglog::generation() at the last whole read
    QTimer m_timer;
    QLabel* m_summary;
    QLineEdit* m_filter;
    QPlainTextEdit* m_view;
    QPushButton* m_copy;
};

} // namespace clipitto::ui
