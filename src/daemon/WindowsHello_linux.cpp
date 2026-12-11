// A fingerprint as the Linux counterpart of Windows Hello (see WindowsHello.h).
//
// fprintd (the fingerprint service of GNOME, KDE and most distributions, with libfprint's drivers: Lenovo readers
// included) only says whether a finger matched; it holds no key. So, as with Touch ID on macOS, a random 32-byte key
// that wraps the vault's secret key lives in the system keyring (Secret Service: entry "fingerprint-key"), and
// ClipItTo reads it only after fprintd has confirmed a fingerprint. That is a gate in front of the key, not a key only
// the reader can release: anything that can read your unlocked login keyring can read it without a finger. The
// Settings text says so, and the feature is off until the user turns it on.
#include "PasswordVault.h"
#include "SystemKeyStore.h"
#include "WindowsHello.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QEventLoop>
#include <QMetaObject>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <mutex>

namespace clipitto::hello {

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("clipitto::Daemon", text);
}

constexpr int kKeySize = 32;
constexpr int kAttempts = 3; // fingers that did not match before giving up
constexpr int kWaitMs = 30000; // for one finger

const QString kService = QStringLiteral("net.reactivated.Fprint");
const QString kManagerPath = QStringLiteral("/net/reactivated/Fprint/Manager");
const QString kManagerInterface = QStringLiteral("net.reactivated.Fprint.Manager");
const QString kDeviceInterface = QStringLiteral("net.reactivated.Fprint.Device");

std::mutex g_mutex;
QEventLoop* g_waiting = nullptr; // the loop waiting for a finger, so cancelPending() can end it
std::atomic<bool> g_cancelled{false};

std::shared_ptr<KeyStore> keyStore()
{
    return createSystemKeyStore(QStringLiteral("fingerprint-key"));
}

// What fprintd's VerifyStatus signals say; `done` ends a try, the rest ("retry") only ask for the finger again.
class VerifyReceiver : public QObject {
    Q_OBJECT
public:
    QString result;
    bool done = false;

public Q_SLOTS:
    void onStatus(const QString& status, bool isDone)
    {
        result = status;
        if (isDone) {
            done = true;
            Q_EMIT finished();
        }
    }

Q_SIGNALS:
    void finished();
};

// The reader's D-Bus path, or the reason there is none.
QString findDevice(QString* why)
{
    QDBusInterface manager(kService, kManagerPath, kManagerInterface, QDBusConnection::systemBus());
    if (!manager.isValid()) {
        if (why) {
            *why = tr("The fingerprint service (fprintd) is not installed or not running.");
        }
        return {};
    }
    const QDBusReply<QDBusObjectPath> device = manager.call(QStringLiteral("GetDefaultDevice"));
    if (!device.isValid()) {
        if (why) {
            *why = tr("No fingerprint reader was found.");
        }
        return {};
    }
    return device.value().path();
}

// Whether the current user has a fingerprint enrolled on the reader.
bool hasEnrolledFinger(const QString& devicePath, QString* why)
{
    QDBusInterface device(kService, devicePath, kDeviceInterface, QDBusConnection::systemBus());
    const QDBusReply<QStringList> fingers = device.call(QStringLiteral("ListEnrolledFingers"), QString());
    if (fingers.isValid() && !fingers.value().isEmpty()) {
        return true;
    }
    if (why) {
        *why = tr("No fingerprint is enrolled (add one in your system settings, or with fprintd-enroll).");
    }
    return false;
}

bool canUse(QString* why)
{
    QString problem;
    const QString device = findDevice(&problem);
    if (device.isEmpty() || !hasEnrolledFinger(device, &problem)) {
        if (why) {
            *why = problem;
        }
        return false;
    }
    return keyStore()->available(why); // the key sits in the keyring
}

QString describe(const QString& status)
{
    if (status == QLatin1String("verify-no-match")) {
        return tr("the fingerprint was not recognised");
    }
    if (status == QLatin1String("verify-disconnected")) {
        return tr("the fingerprint reader was disconnected");
    }
    return tr("the fingerprint reader reported an error");
}

// Waits for one finger on the reader; true when it matched. Blocks, with a local event loop for the D-Bus signal.
bool askFingerprint(QString* error)
{
    const auto fail = [error](const QString& reason) {
        if (error) {
            *error = reason;
        }
        return false;
    };
    QString why;
    const QString path = findDevice(&why);
    if (path.isEmpty()) {
        return fail(why);
    }
    QDBusConnection bus = QDBusConnection::systemBus();
    QDBusInterface device(kService, path, kDeviceInterface, bus);
    const QDBusMessage claimed = device.call(QStringLiteral("Claim"), QString()); // "" = the current user
    if (claimed.type() == QDBusMessage::ErrorMessage) {
        return fail(tr("the fingerprint reader is busy or not allowed (%1)").arg(claimed.errorMessage()));
    }
    VerifyReceiver receiver;
    bus.connect(kService, path, kDeviceInterface, QStringLiteral("VerifyStatus"), &receiver,
                SLOT(onStatus(QString,bool)));

    bool matched = false;
    QString reason = tr("cancelled");
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        receiver.done = false;
        receiver.result.clear();
        const QDBusMessage started = device.call(QStringLiteral("VerifyStart"), QStringLiteral("any"));
        if (started.type() == QDBusMessage::ErrorMessage) {
            reason = tr("the fingerprint reader could not be started (%1)").arg(started.errorMessage());
            break;
        }
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&receiver, &VerifyReceiver::finished, &loop, &QEventLoop::quit);
        QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_cancelled) {
                device.call(QStringLiteral("VerifyStop"));
                break;
            }
            g_waiting = &loop;
        }
        timeout.start(kWaitMs);
        loop.exec();
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_waiting = nullptr;
        }
        device.call(QStringLiteral("VerifyStop")); // the try is over either way
        if (!receiver.done) {
            reason = g_cancelled ? tr("cancelled") : tr("no finger was put on the reader in time");
            break;
        }
        if (receiver.result == QLatin1String("verify-match")) {
            matched = true;
            break;
        }
        reason = describe(receiver.result);
        if (receiver.result != QLatin1String("verify-no-match")) {
            break; // an error: another try would not help
        }
    }
    bus.disconnect(kService, path, kDeviceInterface, QStringLiteral("VerifyStatus"), &receiver,
                   SLOT(onStatus(QString,bool)));
    device.call(QStringLiteral("Release"));
    return matched ? true : fail(reason);
}

} // namespace

QString displayName()
{
    return tr("Fingerprint");
}

bool available(QString* why)
{
    return canUse(why);
}

QByteArray unlockKey(bool create, QString* error)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_cancelled = false; // a new prompt: an earlier cancel was for the one before
    }
    if (!canUse(error) || !askFingerprint(error)) {
        return {};
    }
    const std::shared_ptr<KeyStore> store = keyStore();
    QString problem;
    if (create) {
        QByteArray fresh = PasswordVault::randomBytes(kKeySize);
        if (!store->write(fresh, &problem)) {
            PasswordVault::wipe(fresh);
            if (error) {
                *error = problem;
            }
            return {};
        }
        return fresh;
    }
    const std::optional<QByteArray> key = store->read(&problem);
    if (!key || key->size() != kKeySize) {
        if (error) {
            *error = problem.isEmpty()
                ? tr("ClipItTo's fingerprint key is missing; turn the fingerprint off and on again in Settings")
                : problem;
        }
        return {};
    }
    return *key;
}

void removeKey()
{
    keyStore()->remove(nullptr);
}

void cancelPending()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_cancelled = true;
    if (g_waiting) {
        QMetaObject::invokeMethod(g_waiting, "quit", Qt::QueuedConnection);
    }
}

} // namespace clipitto::hello

#include "WindowsHello_linux.moc"
