#include "KeychainKeyStore.h"

#include "db/Sqlite.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QPointer>
#include <QSemaphore>
#include <QThread>
#include <QTimer>

#include <qt6keychain/keychain.h>

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace clipitto {

namespace {

const QString kService = QStringLiteral("io.github.nimiz.ClipItTo");
constexpr int kTimeoutMs = 10000; // a locked keyring may show an unlock prompt

const QString kNoAnswer = QStringLiteral("the system keyring did not answer");

// What a job brings back. Shared with the job, which can outlive the wait for it.
struct Reply {
    QSemaphore done; // released once the job is gone
    QKeychain::Error error = QKeychain::OtherError;
    QString errorString;
    QByteArray data; // the key: read, or to be written

    Reply() = default;
    Reply(const Reply&) = delete;
    Reply& operator=(const Reply&) = delete;
    ~Reply() { db::wipe(data); }
};

// Starts a job on the GUI thread, whichever thread asks: the library runs one job at a time for the whole program, and the
// keyring's answer arrives on the thread that asked. A worker that stopped waiting would never take it, and every later job
// would wait behind that one. The job is never deleted before its answer: the library still holds its address, and the
// answer may come when the user unlocks the keyring a minute later.
template <class JobT>
void startJob(const QString& entry, const std::shared_ptr<Reply>& reply, std::function<void()> finished)
{
    QMetaObject::invokeMethod(qApp, [entry, reply, finished = std::move(finished)] {
        auto* job = new JobT(kService);
        job->setAutoDelete(false);
        job->setKey(entry);
        if constexpr (std::is_same_v<JobT, QKeychain::WritePasswordJob>) {
            job->setBinaryData(reply->data);
        }
        QObject::connect(job, &QKeychain::Job::finished, job, [job, reply] {
            reply->error = job->error();
            reply->errorString = job->errorString();
            if constexpr (std::is_same_v<JobT, QKeychain::ReadPasswordJob>) {
                reply->data = job->binaryData();
            }
            // Not deleteLater(): libsecret answers from GLib's loop, outside any Qt event, where a deferred delete waits for
            // the whole event loop to end.
            QMetaObject::invokeMethod(qApp, [job] { delete job; }, Qt::QueuedConnection);
        });
        // Only when the job and its share of the key are gone: whoever wipes the key then wipes the only copy.
        QObject::connect(job, &QObject::destroyed, qApp, [reply, finished] {
            reply->done.release();
            if (finished) {
                finished();
            }
        });
        job->start();
    });
}

// Runs a job and waits for it. Returns false (with `error`) on failure or timeout.
template <class JobT>
bool runJob(const QString& entry, const std::shared_ptr<Reply>& reply, QString* error, bool notFoundIsError = true)
{
    bool answered = false;
    if (QThread::currentThread() == qApp->thread()) {
        QEventLoop loop;
        const QPointer<QEventLoop> waiting(&loop);
        startJob<JobT>(entry, reply, [waiting] {
            if (waiting) {
                waiting->quit();
            }
        });
        QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
        loop.exec();
        answered = reply->done.tryAcquire();
    } else {
        startJob<JobT>(entry, reply, {});
        answered = reply->done.tryAcquire(1, kTimeoutMs);
    }
    if (answered && (reply->error == QKeychain::NoError
                     || (!notFoundIsError && reply->error == QKeychain::EntryNotFound))) {
        return true;
    }
    if (error) {
        *error = answered ? reply->errorString : kNoAnswer;
        if (!answered && std::is_same_v<JobT, QKeychain::WritePasswordJob>) {
            *error += QStringLiteral("; if you unlock it later, it may still save the new key");
        }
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
        if (runJob<QKeychain::ReadPasswordJob>(m_entry, std::make_shared<Reply>(), &error, /*notFoundIsError=*/false)) {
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
    // `done` runs once: for the keyring's answer or for the timeout, whichever is first.
    auto answered = std::make_shared<bool>(false);
    const auto answer = [answered, done = std::move(done)](bool ok, const QString& why) {
        if (!std::exchange(*answered, true)) {
            done(ok, why);
        }
    };
    const auto reply = std::make_shared<Reply>();
    startJob<QKeychain::ReadPasswordJob>(m_entry, reply, [reply, answer] {
        const bool ok = reply->error == QKeychain::NoError || reply->error == QKeychain::EntryNotFound;
        answer(ok, ok ? QString() : reply->errorString);
    });
    QTimer::singleShot(kTimeoutMs, qApp, [answer] { answer(false, kNoAnswer); });
}

std::optional<QByteArray> KeychainKeyStore::read(QString* error)
{
    const auto reply = std::make_shared<Reply>();
    if (!runJob<QKeychain::ReadPasswordJob>(m_entry, reply, error, /*notFoundIsError=*/false)) {
        return std::nullopt;
    }
    if (reply->error == QKeychain::EntryNotFound) {
        if (error) {
            error->clear();
        }
        return std::nullopt;
    }
    return std::exchange(reply->data, QByteArray());
}

bool KeychainKeyStore::write(const QByteArray& key, QString* error)
{
    const auto reply = std::make_shared<Reply>();
    reply->data = QByteArray(key.constData(), key.size()); // its own bytes, wiped when the job is gone
    return runJob<QKeychain::WritePasswordJob>(m_entry, reply, error);
}

bool KeychainKeyStore::remove(QString* error)
{
    return runJob<QKeychain::DeletePasswordJob>(m_entry, std::make_shared<Reply>(), error, /*notFoundIsError=*/false);
}

} // namespace clipitto
