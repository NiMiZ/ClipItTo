#include "PasswordKeeper.h"

#include "KeyStore.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QLoggingCategory>
#include <QPointer>
#include <QThreadPool>

#include <unordered_set>
#include <utility>

Q_LOGGING_CATEGORY(lcPasswords, "clipitto.passwords")

namespace clipitto {

namespace {

constexpr int kKeySize = 32;

// Runs `work` on the global pool and hands its result to `then` on `context`'s thread,
// unless `context` is gone by then.
template <typename Result>
void runOffThread(QObject* context, std::function<Result()> work, std::function<void(Result)> then)
{
    QPointer<QObject> guard(context);
    QThreadPool::globalInstance()->start([guard, work = std::move(work), then = std::move(then)]() mutable {
        Result result = work();
        if (!guard) {
            return;
        }
        QMetaObject::invokeMethod(guard.data(), [guard, then = std::move(then), result = std::move(result)]() mutable {
            if (guard) {
                then(std::move(result));
            }
        });
    });
}

} // namespace

PasswordKeeper::PasswordKeeper(db::Repository& repo, std::shared_ptr<KeyStore> matchKeys, QObject* parent)
    : QObject(parent)
    , m_repo(repo)
    , m_matchKeys(std::move(matchKeys))
{
    m_lockTimer.setSingleShot(true);
    connect(&m_lockTimer, &QTimer::timeout, this, &PasswordKeeper::lock);
}

PasswordKeeper::~PasswordKeeper() = default;

void PasswordKeeper::reload()
{
    const bool wasUnlocked = isUnlocked();
    try {
        m_vault.load(m_repo.loadVault());
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not read the password vault:" << e.what();
        m_vault.load(std::nullopt);
    }
    ++m_generation;
    m_lockTimer.stop();
    setMatchKeyLazily();
    try {
        m_open = isSetUp() && m_repo.vaultOpen();
    } catch (const db::DbError&) {
        m_open = false;
    }
    if (wasUnlocked) {
        emit lockChanged(false);
    }
    if (m_open) {
        unlock(openPassword(), [](bool) {});
    }
}

// The key is read from the keyring when a password is first copied or searched, not at start (a locked keyring
// would ask for its password before ClipItTo has done anything that needs it).
void PasswordKeeper::setMatchKeyLazily()
{
    m_matchProblem.clear();
    if (isSetUp()) {
        m_vault.setMatchKeyProvider([this] { return matchKey(false); });
    } else {
        m_vault.setMatchKey({});
    }
}

QByteArray PasswordKeeper::matchKey(bool create)
{
    m_matchProblem.clear();
    QString error;
    if (!m_matchKeys) {
        m_matchProblem = QStringLiteral("no system keyring");
        return {};
    }
    // No separate availability probe: each keyring job may wait (Linux), so one read says it.
    std::optional<QByteArray> key = m_matchKeys->read(&error);
    if (key && key->size() == kKeySize) {
        return *key;
    }
    if (!error.isEmpty()) {
        m_matchProblem = error;
        return {};
    }
    if (!create) {
        m_matchProblem = QStringLiteral("the keyring has no match key");
        return {};
    }
    QByteArray fresh = PasswordVault::randomBytes(kKeySize);
    if (!m_matchKeys->write(fresh, &error)) {
        m_matchProblem = error;
        return {};
    }
    return fresh;
}

int PasswordKeeper::secondsLeft() const
{
    return isUnlocked() && m_lockTimer.isActive() ? qMax(1, m_lockTimer.remainingTime() / 1000) : 0;
}

void PasswordKeeper::setUnlockMinutes(int minutes)
{
    m_unlockMinutes = qBound(1, minutes, kMaxUnlockMinutes);
    if (m_lockTimer.isActive() && m_lockTimer.remainingTime() > m_unlockMinutes * 60 * 1000) {
        startLockTimer();
    }
}

void PasswordKeeper::startLockTimer()
{
    if (m_open) {
        return; // never locks
    }
    m_lockTimer.start(m_unlockMinutes * 60 * 1000);
}

void PasswordKeeper::unlock(QByteArray masterPassword, Done done)
{
    if (!m_vault.stored()) {
        PasswordVault::wipe(masterPassword);
        done(false);
        return;
    }
    const PasswordVault::Stored stored = *m_vault.stored();
    const quint64 generation = m_generation;
    runOffThread<QByteArray>(
        this,
        [password = std::move(masterPassword), stored]() mutable {
            QByteArray key = PasswordVault::deriveKey(password, stored);
            PasswordVault::wipe(password);
            return key;
        },
        [this, generation, done = std::move(done)](QByteArray key) {
            const bool ok = generation == m_generation && m_vault.unlockWithKey(key);
            PasswordVault::wipe(key);
            if (ok) {
                startLockTimer();
                emit lockChanged(true);
            }
            done(ok);
        });
}

void PasswordKeeper::lock()
{
    if (!m_open) {
        lockNow();
    }
}

void PasswordKeeper::lockNow()
{
    m_lockTimer.stop();
    ++m_generation;
    if (isUnlocked()) {
        m_vault.lock();
        emit lockChanged(false);
    }
}

void PasswordKeeper::setMasterPassword(QByteArray masterPassword, Done done)
{
    if (isSetUp()) {
        PasswordVault::wipe(masterPassword);
        done(false); // change it instead
        return;
    }
    runOffThread<PasswordVault::Stored>(
        this,
        [password = std::move(masterPassword), cost = m_cost]() mutable {
            PasswordVault::Stored stored = PasswordVault::create(password, cost);
            PasswordVault::wipe(password);
            return stored;
        },
        [this, done = std::move(done)](PasswordVault::Stored stored) {
            try {
                m_repo.saveVault(stored);
            } catch (const db::DbError& e) {
                qCWarning(lcPasswords) << "could not save the password vault:" << e.what();
                done(false);
                return;
            }
            m_vault.load(stored);
            m_vault.setMatchKey(matchKey(true));
            emit vaultChanged();
            done(true);
        });
}

void PasswordKeeper::useWithoutMasterPassword(Done done)
{
    setMasterPassword(openPassword(), [this, done = std::move(done)](bool ok) {
        if (!ok) {
            done(false);
            return;
        }
        try {
            m_repo.setVaultOpen(true);
        } catch (const db::DbError& e) {
            qCWarning(lcPasswords) << "could not save the vault mode:" << e.what();
        }
        m_open = true;
        unlock(openPassword(), done);
    });
}

void PasswordKeeper::changeMasterPassword(QByteArray oldPassword, QByteArray newPassword, Done done)
{
    if (!m_vault.stored()) {
        PasswordVault::wipe(oldPassword);
        PasswordVault::wipe(newPassword);
        done(false);
        return;
    }
    const PasswordVault::Stored current = *m_vault.stored();
    runOffThread<std::optional<PasswordVault::Rekeyed>>(
        this,
        [current, oldPassword = std::move(oldPassword), newPassword = std::move(newPassword), cost = m_cost]() mutable {
            auto rekeyed = PasswordVault::changePassword(current, oldPassword, newPassword, cost);
            PasswordVault::wipe(oldPassword);
            PasswordVault::wipe(newPassword);
            return rekeyed;
        },
        [this, current, done = std::move(done)](std::optional<PasswordVault::Rekeyed> rekeyed) {
            applyRekey(std::move(rekeyed), current, std::move(done));
        });
}

void PasswordKeeper::resetMasterPassword(QByteArray newPassword, Done done)
{
    QByteArray secret = m_vault.secretCopy();
    if (!m_vault.stored() || secret.isEmpty() || m_open) {
        PasswordVault::wipe(secret);
        PasswordVault::wipe(newPassword);
        done(false);
        return;
    }
    const PasswordVault::Stored current = *m_vault.stored();
    runOffThread<std::optional<PasswordVault::Rekeyed>>(
        this,
        [secret = std::move(secret), newPassword = std::move(newPassword), cost = m_cost]() mutable {
            std::optional<PasswordVault::Rekeyed> rekeyed = PasswordVault::rekeyUnlocked(secret, newPassword, cost);
            PasswordVault::wipe(secret);
            PasswordVault::wipe(newPassword);
            return rekeyed;
        },
        [this, current, done = std::move(done)](std::optional<PasswordVault::Rekeyed> rekeyed) {
            applyRekey(std::move(rekeyed), current, std::move(done));
        });
}

void PasswordKeeper::applyRekey(std::optional<PasswordVault::Rekeyed> rekeyed, const PasswordVault::Stored& current,
                                Done done)
{
        if (!rekeyed) {
            done(false);
            return;
        }
        bool ok = true;
        try {
            // Every password moves to the new key pair, or none does.
            std::vector<std::pair<qint64, QByteArray>> resealed;
            for (const auto& [id, sealed] : m_repo.allSealedSecrets()) {
                std::optional<QByteArray> moved = PasswordVault::reseal(
                    sealed, rekeyed->oldSecret, current.publicKey, rekeyed->stored.publicKey);
                if (!moved) {
                    ok = false;
                    break;
                }
                resealed.emplace_back(id, *moved);
            }
            if (ok) {
                m_repo.rekeyVault(resealed, rekeyed->stored);
            }
        } catch (const db::DbError& e) {
            qCWarning(lcPasswords) << "could not re-seal the password copies:" << e.what();
            ok = false;
        }
        PasswordVault::wipe(rekeyed->oldSecret);
        if (!ok) {
            done(false);
            return;
        }
        const bool matchAsked = m_vault.matchKeyLoaded(); // else it is still to be read when needed
        const QByteArray match = matchAsked && m_vault.canMatch() ? matchKey(false) : QByteArray();
        if (m_open) {
            m_open = false; // a real master password from now on
            try {
                m_repo.setVaultOpen(false);
            } catch (const db::DbError&) {
            }
        }
        lockNow();
        m_vault.load(rekeyed->stored);
        if (matchAsked) {
            m_vault.setMatchKey(match);
        } else {
            setMatchKeyLazily();
        }
        emit vaultChanged();
        done(true);
}

void PasswordKeeper::reset()
{
    m_open = false;
    lockNow();
    try {
        m_repo.resetVault();
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not remove the passwords:" << e.what();
    }
    if (m_matchKeys) {
        m_matchKeys->remove(nullptr);
    }
    m_vault.load(std::nullopt);
    m_vault.setMatchKey({});
    emit vaultChanged();
}

void PasswordKeeper::setHelloWrapped(const QByteArray& wrapped)
{
    if (!m_vault.stored()) {
        return;
    }
    PasswordVault::Stored stored = *m_vault.stored();
    stored.helloWrapped = wrapped;
    try {
        m_repo.saveVault(stored);
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not save the password vault:" << e.what();
        return;
    }
    m_vault.replaceStored(stored);
    emit vaultChanged();
}

bool PasswordKeeper::unlockWithHelloKey(const QByteArray& key)
{
    if (!helloEnabled() || !m_vault.unlockWithKey(key, /*hello=*/true)) {
        return false;
    }
    startLockTimer();
    emit lockChanged(true);
    return true;
}

std::optional<QByteArray> PasswordKeeper::reveal(qint64 id) const
{
    if (!isUnlocked()) {
        return std::nullopt;
    }
    try {
        const QByteArray sealed = m_repo.sealedSecret(id);
        return sealed.isEmpty() ? std::nullopt : m_vault.open(sealed);
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not read a password copy:" << e.what();
        return std::nullopt;
    }
}

std::optional<qint64> PasswordKeeper::unmark(qint64 id)
{
    std::optional<QByteArray> plain = reveal(id);
    if (!plain) {
        return std::nullopt;
    }
    QString text = QString::fromUtf8(*plain);
    PasswordVault::wipe(*plain);
    std::optional<qint64> holder;
    try {
        holder = m_repo.convertToText(id, text);
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not turn a password copy into text:" << e.what();
    }
    PasswordVault::wipe(text);
    return holder;
}

std::optional<qint64> PasswordKeeper::markAsPassword(qint64 id)
{
    if (!isSetUp()) {
        return std::nullopt;
    }
    try {
        const auto entry = m_repo.get(id);
        if (!entry || entry->secret || entry->image) {
            return std::nullopt;
        }
        QByteArray plain = entry->content.toUtf8();
        const QByteArray sealed = m_vault.seal(plain);
        const QString match = m_vault.match(plain);
        PasswordVault::wipe(plain);
        return m_repo.convertToSecret(id, sealed, match);
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not mark a copy as a password:" << e.what();
        return std::nullopt;
    }
}

std::optional<qint64> PasswordKeeper::keepNew(QByteArray password, const QString& name)
{
    if (!isSetUp()) {
        PasswordVault::wipe(password);
        return std::nullopt;
    }
    const QByteArray sealed = m_vault.seal(password);
    const QString match = m_vault.match(password);
    PasswordVault::wipe(password);
    if (sealed.isEmpty()) {
        return std::nullopt; // a damaged vault: nothing could ever open it again
    }
    try {
        const qint64 id = m_repo.ingestSecret(sealed, match, name, passwordsGroup()).id;
        qCDebug(lcPasswords) << "password made: kept, encrypted";
        return id;
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "could not keep a password that was made:" << e.what();
        return std::nullopt;
    }
}

std::vector<qint64> PasswordKeeper::searchFast(const QString& typed, bool* wholeMatchNeeded) const
{
    std::vector<qint64> found;
    if (wholeMatchNeeded) {
        *wholeMatchNeeded = false;
    }
    if (typed.isEmpty() || !isSetUp()) {
        return found;
    }
    try {
        // Part of a password, while unlocked.
        std::unordered_set<qint64> byPassword;
        if (isUnlocked()) {
            for (auto& [id, sealed] : m_repo.allSealedSecrets()) {
                std::optional<QByteArray> plain = m_vault.open(sealed);
                if (!plain) {
                    continue;
                }
                QString text = QString::fromUtf8(*plain);
                PasswordVault::wipe(*plain);
                if (text.contains(typed, Qt::CaseInsensitive)) {
                    byPassword.insert(id);
                }
                PasswordVault::wipe(text);
            }
        } else if (wholeMatchNeeded) {
            *wholeMatchNeeded = canMatch(); // locked: only the whole password, through its keyed hash
        }
        // Or its note (the name given to it, or the app it came from): notes are not secret, so this works locked
        // too. Newest first, as the notes are listed.
        const QString words = typed.simplified();
        for (const auto& [id, note] : m_repo.secretNotes()) {
            if (byPassword.count(id) > 0 || (!words.isEmpty() && note.contains(words, Qt::CaseInsensitive))) {
                found.push_back(id);
            }
        }
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "password search failed:" << e.what();
    }
    return found;
}

void PasswordKeeper::wholePasswordMatch(const QString& typed, QObject* context, std::function<void(QString match)> done) const
{
    QByteArray key = m_vault.matchKeyCopy(); // here: the first use may ask the keyring
    QPointer<const PasswordKeeper> self(this);
    if (key.isEmpty() || typed.isEmpty()) {
        PasswordVault::wipe(key);
        // Never answered from inside the call: the caller may still be building its list.
        QMetaObject::invokeMethod(
            context,
            [self, done] {
                if (self) {
                    done(QString());
                }
            },
            Qt::QueuedConnection);
        return;
    }
    QByteArray plain = typed.toUtf8();
    const VaultKdfCost cost = m_vault.matchCost();
    runOffThread<QString>(
        context,
        // Moved in, so that this is the only copy and wipe() zeroes the bytes themselves.
        [plain = std::move(plain), key = std::move(key), cost]() mutable {
            QString match = PasswordVault::matchWith(plain, key, cost);
            PasswordVault::wipe(plain);
            PasswordVault::wipe(key);
            return match;
        },
        [self, done = std::move(done)](QString match) {
            if (self) {
                done(std::move(match));
            }
        });
    PasswordVault::wipe(plain);
    PasswordVault::wipe(key);
}

std::vector<qint64> PasswordKeeper::idsForMatch(const QString& match) const
{
    std::vector<qint64> ids;
    try {
        for (const Entry& entry : m_repo.findSecrets(match)) {
            ids.push_back(entry.id);
        }
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "password search failed:" << e.what();
    }
    return ids;
}

std::vector<qint64> PasswordKeeper::search(const QString& typed) const
{
    bool wholeMatchNeeded = false;
    std::vector<qint64> found = searchFast(typed, &wholeMatchNeeded);
    if (!wholeMatchNeeded) {
        return found;
    }
    QByteArray plain = typed.toUtf8();
    const QString match = m_vault.match(plain);
    PasswordVault::wipe(plain);
    const std::vector<qint64> whole = idsForMatch(match);
    if (whole.empty()) {
        return found;
    }
    // Merged in the order of the notes list (newest first).
    std::unordered_set<qint64> wanted(found.begin(), found.end());
    wanted.insert(whole.begin(), whole.end());
    std::vector<qint64> merged;
    try {
        for (const auto& [id, note] : m_repo.secretNotes()) {
            if (wanted.count(id) > 0) {
                merged.push_back(id);
            }
        }
    } catch (const db::DbError& e) {
        qCWarning(lcPasswords) << "password search failed:" << e.what();
        return found;
    }
    return merged;
}

} // namespace clipitto
