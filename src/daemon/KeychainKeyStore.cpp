#include "KeychainKeyStore.h"

#include <QEventLoop>
#include <QTimer>

#include <qt6keychain/keychain.h>

namespace clipitto {

namespace {

const QString kService = QStringLiteral("io.github.nimiz.ClipItTo");
constexpr int kTimeoutMs = 10000; // a locked keyring may show an unlock prompt

// Runs `job` to completion. Returns false (with `error`) on failure or timeout.
bool runJob(QKeychain::Job& job, const QString& entry, QString* error, bool notFoundIsError = true)
{
    job.setAutoDelete(false);
    job.setKey(entry);
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
    bool finished = false;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, [&finished] { finished = true; });
    job.start();
    if (!finished) {
        loop.exec();
    }
    if (!finished) {
        if (error) {
            *error = QStringLiteral("the system keyring did not answer");
        }
        return false;
    }
    if (job.error() == QKeychain::NoError || (!notFoundIsError && job.error() == QKeychain::EntryNotFound)) {
        return true;
    }
    if (error) {
        *error = job.errorString();
    }
    return false;
}

} // namespace

bool KeychainKeyStore::available(QString* why)
{
    // isAvailable() only says a backend library is present; a lookup proves a keyring
    // service actually answers (on Linux: a Secret Service such as GNOME Keyring).
    QString error;
    if (QKeychain::isAvailable()) {
        QKeychain::ReadPasswordJob probe(kService);
        if (runJob(probe, m_entry, &error, /*notFoundIsError=*/false)) {
            return true;
        }
    }
    if (why) {
        *why = error.isEmpty() ? QStringLiteral("no system keyring is available") : error;
    }
    return false;
}

void KeychainKeyStore::availableAsync(std::function<void(bool ok, const QString& why)> done)
{
    if (!QKeychain::isAvailable()) {
        done(false, QStringLiteral("no system keyring is available"));
        return;
    }
    auto* probe = new QKeychain::ReadPasswordJob(kService);
    probe->setAutoDelete(false);
    probe->setKey(m_entry);
    // Answered once: by the keyring or by the timeout, whichever is first. The job goes with the answer.
    auto answer = [probe, done = std::move(done)](bool ok, const QString& why) {
        probe->disconnect();
        probe->deleteLater();
        done(ok, why);
    };
    QObject::connect(probe, &QKeychain::Job::finished, probe, [probe, answer] {
        const auto reply = answer; // disconnecting below deletes this lambda and what it holds
        const bool ok = probe->error() == QKeychain::NoError || probe->error() == QKeychain::EntryNotFound;
        reply(ok, ok ? QString() : probe->errorString());
    });
    auto* timeout = new QTimer(probe);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, probe, [answer] {
        const auto reply = answer;
        reply(false, QStringLiteral("the system keyring did not answer"));
    });
    timeout->start(kTimeoutMs);
    probe->start();
}

std::optional<QByteArray> KeychainKeyStore::read(QString* error)
{
    QKeychain::ReadPasswordJob job(kService);
    if (!runJob(job, m_entry, error, /*notFoundIsError=*/false)) {
        return std::nullopt;
    }
    if (job.error() == QKeychain::EntryNotFound) {
        if (error) {
            error->clear();
        }
        return std::nullopt;
    }
    return job.binaryData();
}

bool KeychainKeyStore::write(const QByteArray& key, QString* error)
{
    QKeychain::WritePasswordJob job(kService);
    job.setBinaryData(key);
    return runJob(job, m_entry, error);
}

bool KeychainKeyStore::remove(QString* error)
{
    QKeychain::DeletePasswordJob job(kService);
    return runJob(job, m_entry, error, /*notFoundIsError=*/false);
}

} // namespace clipitto
