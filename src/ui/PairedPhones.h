#pragma once

#include <QDialog>
#include <QStringList>

#include <functional>

class QLabel;
class QListWidget;
class QPushButton;

namespace clipitto::ui {

// What the window needs from PhoneSync (the daemon).
struct PairedPhonesSupport {
    std::function<QStringList()> phones; // one line each: name and last sync
    std::function<QString()> problem; // why they can't connect; empty when they can
    std::function<bool(int index, QString* error)> remove;
    std::function<QString(QString* error)> startPairing; // the link for the QR code; empty with an error
    std::function<void()> stopPairing;
    std::function<bool()> pairing; // the code still works
    std::function<void(QWidget* window, std::function<void()> proceed)> authorize; // asks for the master password, if one is set
    std::function<void(QObject* context, std::function<void()> changed)> onChange;
    std::function<void(QObject* context, std::function<void(const QString& name)> paired)> onPaired;
};

// Settings > Sync > Android phones: the paired phones, and pairing one with a QR code (docs/android-design.md). The code
// is shown here and nowhere else, and stops working when the window closes.
class PairedPhonesDialog : public QDialog {
    Q_OBJECT

public:
    explicit PairedPhonesDialog(PairedPhonesSupport support, QWidget* parent = nullptr);
    ~PairedPhonesDialog() override;

    using Confirm = std::function<bool(QWidget* parent, const QString& question)>;
    void setConfirm(Confirm confirm) { m_confirm = std::move(confirm); } // tests

    QListWidget* list() const { return m_list; }
    QLabel* qrLabel() const { return m_qr; }
    QLabel* codeLabel() const { return m_code; }
    QLabel* statusLabel() const { return m_status; }
    QPushButton* pairButton() const { return m_pair; }
    QPushButton* removeButton() const { return m_remove; }

private:
    void refresh();
    void pair();
    void showCode();
    void removeSelected();
    void clearCode();

    PairedPhonesSupport m_support;
    Confirm m_confirm;
    QListWidget* m_list;
    QLabel* m_qr;
    QLabel* m_code;
    QLabel* m_status;
    QPushButton* m_pair;
    QPushButton* m_remove;
};

} // namespace clipitto::ui
