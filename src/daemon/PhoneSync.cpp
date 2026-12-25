#include "PhoneSync.h"

#include "PasswordVault.h"
#include "RunOn.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QScopedValueRollback>
#include <QSysInfo>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

Q_LOGGING_CATEGORY(lcPhoneSync, "clipitto.daemon.phonesync")

namespace clipitto {

using phonelink::Key;

namespace {

constexpr int kRetryMs = 5 * 60 * 1000;
constexpr int kPortsToTry = 10;
constexpr int kMaxNameLength = 40;
constexpr int kSecretBytes = 16;
constexpr int kSliceMs = 8; // reading the copies for a phone: the window must stay smooth meanwhile
constexpr int kLastReplyMs = 2000; // an answer on its way is not cut off

QString base64(const QByteArray& data)
{
    return QString::fromLatin1(data.toBase64());
}

QByteArray toQt(const Key& key)
{
    return QByteArray(reinterpret_cast<const char*>(key.data()), qsizetype(key.size()));
}

std::optional<Key> toKey(const QByteArray& data)
{
    Key key;
    if (size_t(data.size()) != key.size()) {
        return std::nullopt;
    }
    std::copy(data.begin(), data.end(), key.begin());
    return key;
}

// RFC 4648 without padding: letters and digits that can also be typed by hand.
QString base32(const QByteArray& data)
{
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    QString out;
    quint32 bits = 0;
    int count = 0;
    for (const char c : data) {
        bits = (bits << 8) | quint8(c);
        count += 8;
        while (count >= 5) {
            count -= 5;
            out += QLatin1Char(kAlphabet[(bits >> count) & 31]);
        }
    }
    if (count > 0) {
        out += QLatin1Char(kAlphabet[(bits << (5 - count)) & 31]);
    }
    return out;
}

// What every copy on the phone has, a password too.
QJsonObject described(const Entry& e)
{
    QJsonObject o{{QStringLiteral("id"), e.id}, {QStringLiteral("time"), e.lastUsed.toMSecsSinceEpoch()}};
    if (!e.note.isEmpty()) {
        o[QStringLiteral("note")] = e.note;
    }
    if (!e.group.isEmpty()) {
        o[QStringLiteral("group")] = e.group;
    }
    if (e.favorite || e.pinned()) {
        o[QStringLiteral("saved")] = true;
    }
    return o;
}

QByteArray toJson(const QJsonObject& json)
{
    return QJsonDocument(json).toJson(QJsonDocument::Compact);
}

QByteArray refusal(const char* why)
{
    return toJson({{QStringLiteral("error"), QLatin1String(why)}});
}

// What a phone gets, as it was read from the history, and what is made of it.
struct Collected {
    QJsonObject vault;
    std::vector<std::pair<Entry, QByteArray>> passwords; // with the sealed bytes
    std::vector<Entry> texts;
};
struct Packed {
    QByteArray json;
    QString fingerprint;
};

// The slow part, on a worker: nothing here touches the database.
Packed pack(Collected in, QJsonObject reply, const QString& known)
{
    qsizetype total = 0;
    int left = 0; // copies that stay on the PC because of their size
    const auto fits = [&](qsizetype size) {
        if (size > PhoneSync::kMaxCopyBytes || total + size > PhoneSync::kMaxTotalBytes) {
            ++left;
            return false;
        }
        total += size;
        return true;
    };
    QJsonArray passwords;
    for (const auto& [e, sealed] : in.passwords) {
        if (fits(sealed.size())) {
            QJsonObject o = described(e);
            o[QStringLiteral("sealed")] = base64(sealed);
            passwords.append(o);
        }
    }
    // When not everything fits, it is the oldest unsaved copies that stay behind.
    std::sort(in.texts.begin(), in.texts.end(), [](const Entry& a, const Entry& b) {
        return a.isSaved() != b.isSaved() ? a.isSaved() : a.lastUsed > b.lastUsed;
    });
    QJsonArray texts;
    for (const Entry& e : in.texts) {
        if (fits(e.content.toUtf8().size())) {
            QJsonObject o = described(e);
            o[QStringLiteral("text")] = e.content;
            texts.append(o);
        }
    }
    QJsonObject data{{QStringLiteral("passwords"), passwords}, {QStringLiteral("copies"), texts}, {QStringLiteral("left"), left}};
    if (!in.vault.isEmpty()) {
        data[QStringLiteral("vault")] = in.vault;
    }
    Packed out;
    out.fingerprint = QString::fromLatin1(QCryptographicHash::hash(toJson(data), QCryptographicHash::Sha256).toHex());
    if (known != out.fingerprint) {
        reply[QStringLiteral("data")] = data;
    }
    reply[QStringLiteral("fingerprint")] = out.fingerprint;
    out.json = toJson(reply);
    return out;
}

} // namespace

// Reads the copies in short slices (the database belongs to the GUI thread) and packs them on a worker. A history that
// changes meanwhile is read again from the start: what was wiped or deleted must not go out any more.
class PhoneSync::Fetch : public QObject {
public:
    Fetch(PhoneSync& sync, const Key& key, QString known, Reply reply, QObject* caller)
        : QObject(caller), m_sync(sync), m_key(key), m_known(std::move(known)), m_reply(std::move(reply))
    {
        guarded([this] { begin(); });
    }
    ~Fetch() override { phonelink::wipe(m_key); }

private:
    void end(QByteArray reply)
    {
        deleteLater();
        m_reply(std::move(reply));
    }

    template <class Work>
    void guarded(Work work)
    {
        if (m_sync.m_blocked && m_sync.m_blocked()) {
            return end(refusal("busy"));
        }
        if (!m_sync.phoneWith(m_key)) {
            return end({}); // removed meanwhile
        }
        try {
            work();
        } catch (const db::DbError& e) {
            qCWarning(lcPhoneSync) << "answering a phone failed:" << e.what();
            end(refusal("failed"));
        }
    }

    bool unchanged() const { return m_before == m_sync.m_repo.changeCount(); }

    void begin()
    {
        db::Repository& repo = m_sync.m_repo;
        m_before = repo.changeCount();
        m_in = {};
        m_next = 0;
        if (m_sync.m_collectedAt == m_before && m_known == m_sync.m_fingerprint) {
            QJsonObject reply = head();
            reply[QStringLiteral("fingerprint")] = m_known;
            return finish(toJson(reply));
        }
        if (const auto vault = repo.loadVault()) {
            m_in.vault = QJsonObject{{QStringLiteral("salt"), base64(vault->salt)},
                                     {QStringLiteral("blocks"), qint64(vault->kdfBlocks)},
                                     {QStringLiteral("passes"), qint64(vault->kdfPasses)},
                                     {QStringLiteral("public"), base64(vault->publicKey)},
                                     {QStringLiteral("wrapped"), base64(vault->wrappedSecret)},
                                     {QStringLiteral("open"), repo.vaultOpen()}};
        }
        m_sealed = repo.allSealedSecrets();
        m_texts = repo.syncExportList(kMaxUnsaved, false, 0);
        m_in.passwords.reserve(m_sealed.size());
        m_in.texts.reserve(m_texts.size());
        later();
    }

    void later()
    {
        QTimer::singleShot(0, this, [this] { guarded([this] { step(); }); });
    }

    void step()
    {
        if (!unchanged()) {
            return begin();
        }
        QElapsedTimer slice;
        slice.start();
        for (; m_next < m_sealed.size() + m_texts.size(); ++m_next) {
            if (slice.elapsed() >= kSliceMs) {
                return later();
            }
            const bool secret = m_next < m_sealed.size();
            std::optional<Entry> e = m_sync.m_repo.get(secret ? m_sealed[m_next].first : m_texts[m_next - m_sealed.size()].id);
            if (!e || e->pasteOnce) {
                continue;
            }
            if (secret) {
                m_in.passwords.emplace_back(std::move(*e), m_sealed[m_next].second);
            } else {
                m_in.texts.push_back(std::move(*e));
            }
        }
        runOn<Packed>(QThreadPool::globalInstance(), this,
                      [in = std::move(m_in), reply = head(), known = m_known]() mutable { return pack(std::move(in), std::move(reply), known); },
                      [this](Packed packed) {
                          guarded([&] {
                              if (!unchanged()) {
                                  PasswordVault::wipe(packed.json);
                                  return begin();
                              }
                              m_sync.m_collectedAt = m_before;
                              m_sync.m_fingerprint = packed.fingerprint;
                              finish(std::move(packed.json));
                          });
                      });
    }

    void finish(QByteArray json)
    {
        m_sync.phoneWith(m_key)->lastSync = QDateTime::currentDateTime();
        emit m_sync.changed();
        end(std::move(json));
    }

    QJsonObject head() const
    {
        return {{QStringLiteral("pc"), QSysInfo::machineHostName()},
                {QStringLiteral("addresses"), QJsonArray::fromStringList(m_sync.addresses())}};
    }

    PhoneSync& m_sync;
    Key m_key;
    QString m_known; // the state the phone has
    Reply m_reply;
    qint64 m_before = -1; // the history's change count when reading began
    std::vector<std::pair<qint64, QByteArray>> m_sealed;
    std::vector<db::Repository::SyncCopy> m_texts;
    std::size_t m_next = 0; // over m_sealed, then m_texts
    Collected m_in;
};

PhoneSync::PhoneSync(db::Repository& repo, std::shared_ptr<KeyStore> keys, Options options, QObject* parent)
    : QObject(parent), m_repo(repo), m_keys(std::move(keys)), m_options(std::move(options)),
      m_server([this](const Key& key, const QByteArray& request, QObject* caller, const Reply& reply) { answer(key, request, caller, reply); })
{
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &PhoneSync::start);
    m_pairing.setSingleShot(true);
    connect(&m_pairing, &QTimer::timeout, this, &PhoneSync::stopPairing);
    if (m_repo.phoneSyncPort() != 0) {
        m_retry.start(m_options.startDelayMs);
    }
}

PhoneSync::~PhoneSync()
{
    for (Phone& phone : m_phones) {
        phonelink::wipe(phone.key);
    }
    phonelink::wipe(m_pairingKey);
}

void PhoneSync::start()
{
    if (m_blocked && m_blocked()) {
        m_retry.start(m_options.startDelayMs);
        return;
    }
    int port = 0;
    try {
        port = m_repo.phoneSyncPort();
    } catch (const db::DbError& e) {
        qCWarning(lcPhoneSync) << "reading the phones' port failed:" << e.what();
    }
    if (port == 0 || m_server.isListening()) {
        return;
    }
    if (!load() || (!m_phones.empty() && !listen(quint16(port), &m_problem))) {
        qCInfo(lcPhoneSync).noquote() << "paired phones can't connect for now:" << m_problem;
        m_retry.start(kRetryMs);
    } else if (m_phones.empty()) {
        savePort(0); // their keys are gone from the keyring
    } else {
        m_problem.clear();
        qCInfo(lcPhoneSync) << "listening for" << m_phones.size() << "paired phone(s)";
    }
    emit changed();
}

// The keyring's wait runs events, so a conversion of the history can have begun: the database is its worker's then.
void PhoneSync::savePort(int port)
{
    if (m_blocked && m_blocked()) {
        QTimer::singleShot(1000, this, [this, port] { savePort(port); });
        return;
    }
    try {
        m_repo.setPhoneSyncPort(port);
    } catch (const db::DbError& e) {
        qCWarning(lcPhoneSync) << "saving the phones' port failed:" << e.what();
    }
}

bool PhoneSync::load()
{
    if (m_loaded) {
        return true;
    }
    if (!m_keys) {
        m_problem = tr("There is no system keyring for the phones' keys.");
        return false;
    }
    QString error;
    std::optional<QByteArray> stored = m_keys->read(&error);
    if (!stored && !error.isEmpty()) {
        m_problem = error;
        return false;
    }
    if (m_loaded) {
        return true; // asked twice: the keyring's wait runs events
    }
    m_loaded = true;
    if (stored) {
        for (const QJsonValue& v : QJsonDocument::fromJson(*stored).array()) {
            const auto key = toKey(QByteArray::fromBase64(v[QStringLiteral("key")].toString().toLatin1()));
            if (key && m_phones.size() < kMaxPhones) {
                m_phones.push_back({v[QStringLiteral("name")].toString(), *key, {}});
            }
        }
        PasswordVault::wipe(*stored);
    }
    applyKeys();
    return true;
}

bool PhoneSync::save(const std::vector<Phone>& phones, QString* error)
{
    if (!m_keys || m_saving) { // the keyring's wait runs events: a second change would write back what the first one removed
        *error = tr("The keyring is still busy; try again in a moment.");
        return false;
    }
    const QScopedValueRollback saving(m_saving, true);
    if (phones.empty()) {
        return m_keys->remove(error);
    }
    QJsonArray list;
    for (const Phone& phone : phones) {
        list.append(QJsonObject{{QStringLiteral("name"), phone.name}, {QStringLiteral("key"), base64(toQt(phone.key))}});
    }
    QByteArray json = QJsonDocument(list).toJson(QJsonDocument::Compact);
    const bool ok = m_keys->write(json, error);
    PasswordVault::wipe(json);
    return ok;
}

bool PhoneSync::listen(quint16 port, QString* error)
{
    return m_server.isListening() || m_server.listen(m_options.listenOn, port, error);
}

void PhoneSync::applyKeys()
{
    std::vector<Key> keys;
    keys.reserve(m_phones.size() + 1);
    for (const Phone& phone : m_phones) {
        keys.push_back(phone.key);
    }
    if (isPairing()) {
        keys.push_back(m_pairingKey);
    }
    m_server.setKeys(std::move(keys));
}

QStringList PhoneSync::addresses() const
{
    QStringList out;
    for (const phone::Candidate& c : phone::lanCandidates(m_options.interfaces())) {
        out << c.address;
    }
    return out.mid(0, 4); // the best ones first; the phone tries them in turn
}

QString PhoneSync::startPairing(QString* error)
{
    if (!load()) {
        *error = m_problem;
        return {};
    }
    if (m_saving || (m_blocked && m_blocked())) {
        *error = tr("ClipItTo is busy with the history or the keyring; try again in a moment.");
        return {};
    }
    if (m_phones.size() >= kMaxPhones) {
        *error = tr("%1 phones are paired already. Remove one first.").arg(kMaxPhones);
        return {};
    }
    const QStringList reachable = addresses();
    if (reachable.isEmpty()) {
        *error = tr("This computer is not on a home network (Wi-Fi or cable).");
        return {};
    }
    if (!m_server.isListening()) {
        bool ok = false;
        if (m_phones.empty()) {
            for (int i = 0; i < kPortsToTry && !ok; ++i) {
                ok = listen(quint16(m_options.firstPort == 0 ? 0 : m_options.firstPort + i), error);
            }
        } else {
            try { // the phones that are paired know this port only
                ok = listen(quint16(m_repo.phoneSyncPort()), error);
            } catch (const db::DbError& e) {
                *error = QString::fromUtf8(e.what());
            }
        }
        if (!ok) {
            return {};
        }
        m_problem.clear();
    }
    QByteArray secret = PasswordVault::randomBytes(kSecretBytes);
    m_pairingKey = phonelink::pairingKey({reinterpret_cast<const phonelink::Byte*>(secret.constData()), size_t(secret.size())});
    m_pairing.start(m_options.pairingMs);
    applyKeys();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("a"), reachable.join(QLatin1Char(',')));
    query.addQueryItem(QStringLiteral("p"), QString::number(m_server.port()));
    query.addQueryItem(QStringLiteral("s"), base32(secret));
    PasswordVault::wipe(secret);
    emit changed();
    return QStringLiteral("clipitto://pair?") + query.toString(QUrl::FullyEncoded);
}

void PhoneSync::endPairing()
{
    m_pairing.stop();
    phonelink::wipe(m_pairingKey);
    applyKeys();
}

void PhoneSync::closeIfUnused()
{
    if (m_phones.empty() && !isPairing()) {
        m_server.close();
    }
}

void PhoneSync::stopPairing()
{
    endPairing();
    closeIfUnused();
    emit changed();
}

bool PhoneSync::remove(std::size_t index, QString* error)
{
    if (index >= m_phones.size()) {
        return false;
    }
    std::vector<Phone> rest = m_phones;
    rest.erase(rest.begin() + std::ptrdiff_t(index));
    if (!save(rest, error)) {
        return false;
    }
    m_phones = std::move(rest);
    applyKeys();
    if (m_phones.empty()) {
        savePort(0);
        closeIfUnused();
    }
    emit changed();
    return true;
}

PhoneSync::Phone* PhoneSync::phoneWith(const Key& key)
{
    const auto phone = std::find_if(m_phones.begin(), m_phones.end(), [&](const Phone& p) { return p.key == key; });
    return phone == m_phones.end() ? nullptr : &*phone;
}

void PhoneSync::answer(const Key& key, const QByteArray& request, QObject* caller, const Reply& reply)
{
    const QJsonObject o = QJsonDocument::fromJson(request).object();
    const QString op = o.value(QStringLiteral("op")).toString();
    if (m_blocked && m_blocked()) {
        reply(refusal("busy"));
    } else if (isPairing() && key == m_pairingKey) {
        reply(op == QLatin1String("pair") ? pair(o.value(QStringLiteral("name")).toString()) : QByteArray());
    } else if (phoneWith(key) && op == QLatin1String("sync")) {
        new Fetch(*this, key, o.value(QStringLiteral("have")).toString(), reply, caller);
    } else {
        reply({});
    }
}

QByteArray PhoneSync::pair(const QString& name)
{
    endPairing(); // the code works once, whatever comes of it
    QString shown;
    for (const QChar c : name.left(kMaxNameLength)) {
        shown += c.isPrint() ? c : QLatin1Char(' '); // it is shown in Settings
    }
    shown = shown.simplified();
    QByteArray random = PasswordVault::randomBytes(32);
    std::vector<Phone> phones = m_phones;
    phones.push_back({shown.isEmpty() ? tr("Phone") : shown, *toKey(random), {}});
    const QString key = base64(random);
    PasswordVault::wipe(random);
    QString error;
    if (!save(phones, &error)) {
        qCWarning(lcPhoneSync).noquote() << "the keyring did not keep a phone's key:" << error;
        QTimer::singleShot(kLastReplyMs, this, &PhoneSync::closeIfUnused);
        emit changed();
        return refusal("keyring");
    }
    m_phones = std::move(phones);
    savePort(m_server.port());
    applyKeys();
    qCInfo(lcPhoneSync) << "a phone was paired;" << m_phones.size() << "now";
    emit phonePaired(m_phones.back().name);
    emit changed();
    return toJson({{QStringLiteral("key"), key}, {QStringLiteral("pc"), QSysInfo::machineHostName()}});
}

} // namespace clipitto
