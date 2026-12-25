#include "PairedPhones.h"

#include "QrImage.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace clipitto::ui {

namespace {

constexpr int kQrSide = 220;

// What to type instead of scanning: the addresses, and the code in groups of four.
QString typedForm(const QString& link)
{
    const QUrlQuery query{QUrl(link)};
    const QString port = query.queryItemValue(QStringLiteral("p"));
    QStringList addresses = query.queryItemValue(QStringLiteral("a")).split(QLatin1Char(','));
    for (QString& address : addresses) {
        address += QLatin1Char(':') + port;
    }
    QString code = query.queryItemValue(QStringLiteral("s"));
    for (qsizetype i = code.size() - code.size() % 4; i > 0; i -= 4) {
        if (i < code.size()) {
            code.insert(i, QLatin1Char(' '));
        }
    }
    return QObject::tr("Address: %1\nCode: %2").arg(addresses.join(QObject::tr(" or ")), code);
}

} // namespace

PairedPhonesDialog::PairedPhonesDialog(PairedPhonesSupport support, QWidget* parent)
    : QDialog(parent)
    , m_support(std::move(support))
    , m_confirm([](QWidget* owner, const QString& question) {
        return QMessageBox::question(owner, tr("Android phones"), question) == QMessageBox::Yes;
    })
    , m_list(new QListWidget(this))
    , m_qr(new QLabel(this))
    , m_code(new QLabel(this))
    , m_status(new QLabel(this))
    , m_pair(new QPushButton(tr("Pair a phone…"), this))
    , m_remove(new QPushButton(tr("Remove…"), this))
{
    setWindowTitle(tr("Android phones"));
    setObjectName(QStringLiteral("pairedPhones"));
    auto* intro = new QLabel(
        tr("The ClipItTo app for Android shows this computer's text copies and passwords. It fetches them over your home "
           "network, encrypted, straight from this computer; nothing goes to a server, and nothing on the phone changes this "
           "history.\n\nPasswords stay locked on the phone until you unlock them there. While a phone is paired, this computer "
           "listens for it on your network; if the system's firewall asks, allow it for private networks."),
        this);
    intro->setWordWrap(true);
    m_list->setMaximumHeight(110);
    m_qr->setAlignment(Qt::AlignCenter);
    m_code->setAlignment(Qt::AlignCenter);
    m_code->setTextFormat(Qt::PlainText);
    m_code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText); // it can hold a phone's name

    auto* close = new QPushButton(tr("Close"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_pair);
    buttons->addWidget(m_remove);
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_list);
    layout->addWidget(m_qr);
    layout->addWidget(m_code);
    layout->addWidget(m_status);
    layout->addStretch(1);
    layout->addLayout(buttons);
    setMinimumWidth(460);

    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_pair, &QPushButton::clicked, this, &PairedPhonesDialog::pair);
    connect(m_remove, &QPushButton::clicked, this, &PairedPhonesDialog::removeSelected);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) { m_remove->setEnabled(row >= 0); });
    m_support.onChange(this, [this] { refresh(); });
    m_support.onPaired(this, [this](const QString& name) {
        clearCode();
        m_status->setText(tr("%1 is paired. It gets the copies as soon as its app asks.").arg(name));
    });
    clearCode();
    refresh();
}

PairedPhonesDialog::~PairedPhonesDialog()
{
    disconnect();
    m_support.stopPairing();
}

void PairedPhonesDialog::refresh()
{
    const int row = m_list->currentRow();
    m_list->clear();
    m_list->addItems(m_support.phones());
    m_list->setCurrentRow(row < m_list->count() ? row : -1);
    m_remove->setEnabled(m_list->currentRow() >= 0);
    if (!m_code->isHidden() && !m_support.pairing()) { // its time is over, or the phone that used it could not be saved
        clearCode();
        m_status->setText(tr("The code no longer works, and no phone was paired with it. Choose Pair a phone for another one."));
    }
    if (const QString problem = m_support.problem(); !problem.isEmpty()) {
        m_status->setText(tr("The phones can't connect now: %1").arg(problem));
    }
}

void PairedPhonesDialog::pair()
{
    m_support.authorize(this, [self = QPointer<PairedPhonesDialog>(this)] {
        if (self) { // not closed while the password was checked
            self->showCode();
        }
    });
}

void PairedPhonesDialog::showCode()
{
    QString error;
    const QString link = m_support.startPairing(&error);
    if (link.isEmpty()) {
        clearCode();
        m_status->setText(error);
        return;
    }
    m_qr->setPixmap(QPixmap::fromImage(qrImage(link, kQrSide)));
    m_qr->show();
    m_code->setText(typedForm(link));
    m_code->show();
    m_status->setText(tr("In ClipItTo on the phone choose Pair with a PC in the menu, then scan the code there, not with another "
                         "app. You can also type the address and the code. The code works for one phone, for 5 minutes. "
                         "Don't show it to anyone."));
    adjustSize();
}

void PairedPhonesDialog::removeSelected()
{
    const int row = m_list->currentRow();
    if (row < 0
        || !m_confirm(this, tr("Remove this phone? It gets nothing more from this computer. What it already has stays on it until "
                               "the app is reset or uninstalled there; if the phone is lost, change your important passwords."))) {
        return;
    }
    QString error;
    if (!m_support.remove(row, &error)) {
        m_status->setText(tr("The phone could not be removed: %1").arg(error));
    }
}

void PairedPhonesDialog::clearCode()
{
    m_qr->clear();
    m_qr->hide();
    m_code->clear();
    m_code->hide();
}

} // namespace clipitto::ui
