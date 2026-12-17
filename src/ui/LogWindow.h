#pragma once

#include <QDialog>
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

    void refresh(); // reads the log again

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
    void render();
    void copy();

    QString m_path;
    TextCopier m_copyText;
    QByteArray m_log;
    QTimer m_timer;
    QLabel* m_summary;
    QLineEdit* m_filter;
    QPlainTextEdit* m_view;
    QPushButton* m_copy;
};

} // namespace clipitto::ui
