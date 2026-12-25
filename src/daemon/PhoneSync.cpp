#include "PhoneSync.h"

#include "PasswordVault.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QScopedValueRollback>
#include <QSysInfo>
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

} // namespace

PhoneSync::PhoneSync(db::Repository& repo, std::shared_ptr<KeyStore> keys, Options options, QObject* parent)
    : QObject(parent), m_repo(repo), m_keys(std::move(keys)), m_options(std::move(options)),
      m_server([this](const Key& key, const QByteArray& request) { return answer(key, request); })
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

QByteArray PhoneSync::answer(const Key& key, const QByteArray& request)
{
    const QJsonObject o = QJsonDocument::fromJson(request).object();
    const QString op = o.value(QStringLiteral("op")).toString();
    const auto reply = [](const QJsonObject& json) { return QJsonDocument(json).toJson(QJsonDocument::Compact); };
    try {
        if (m_blocked && m_blocked()) {
            return reply({{QStringLiteral("error"), QStringLiteral("busy")}});
        }
        if (isPairing() && key == m_pairingKey) {
            return op == QLatin1String("pair") ? pair(o.value(QStringLiteral("name")).toString()) : QByteArray();
        }
        const auto phone = std::find_if(m_phones.begin(), m_phones.end(), [&](const Phone& p) { return p.key == key; });
        if (phone == m_phones.end() || op != QLatin1String("sync")) {
            return {};
        }
        QByteArray json = copies(o.value(QStringLiteral("have")).toString());
        phone->lastSync = QDateTime::currentDateTime();
        emit changed();
        return json;
    } catch (const db::DbError& e) {
        qCWarning(lcPhoneSync) << "answering a phone failed:" << e.what();
        return reply({{QStringLiteral("error"), QStringLiteral("failed")}});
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
        return QJsonDocument(QJsonObject{{QStringLiteral("error"), QStringLiteral("keyring")}}).toJson(QJsonDocument::Compact);
    }
    m_phones = std::move(phones);
    savePort(m_server.port());
    applyKeys();
    qCInfo(lcPhoneSync) << "a phone was paired;" << m_phones.size() << "now";
    emit phonePaired(m_phones.back().name);
    emit changed();
    return QJsonDocument(QJsonObject{{QStringLiteral("key"), key}, {QStringLiteral("pc"), QSysInfo::machineHostName()}})
        .toJson(QJsonDocument::Compact);
}

QByteArray PhoneSync::copies(const QString& known)
{
    QJsonObject o{{QStringLiteral("pc"), QSysInfo::machineHostName()},
                  {QStringLiteral("addresses"), QJsonArray::fromStringList(addresses())}};
    if (m_collectedAt != m_repo.changeCount() || known != m_fingerprint) {
        const QJsonObject data = collect();
        m_collectedAt = m_repo.changeCount();
        m_fingerprint = QString::fromLatin1(
            QCryptographicHash::hash(QJsonDocument(data).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
        if (known != m_fingerprint) {
            o[QStringLiteral("data")] = data;
        }
    }
    o[QStringLiteral("fingerprint")] = m_fingerprint;
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QJsonObject PhoneSync::collect()
{
    QJsonObject data;
    if (const auto vault = m_repo.loadVault()) {
        data[QStringLiteral("vault")] = QJsonObject{{QStringLiteral("salt"), base64(vault->salt)},
                                                    {QStringLiteral("blocks"), qint64(vault->kdfBlocks)},
                                                    {QStringLiteral("passes"), qint64(vault->kdfPasses)},
                                                    {QStringLiteral("public"), base64(vault->publicKey)},
                                                    {QStringLiteral("wrapped"), base64(vault->wrappedSecret)},
                                                    {QStringLiteral("open"), m_repo.vaultOpen()}};
    }
    qsizetype total = 0;
    int left = 0; // copies that stay on the PC because of their size
    QJsonArray passwords;
    for (const auto& [id, sealed] : m_repo.allSealedSecrets()) {
        const std::optional<Entry> e = m_repo.get(id);
        if (!e || e->pasteOnce) {
            continue;
        }
        if (sealed.size() > kMaxCopyBytes || total + sealed.size() > kMaxTotalBytes) {
            ++left;
            continue;
        }
        total += sealed.size();
        QJsonObject o = described(*e);
        o[QStringLiteral("sealed")] = base64(sealed);
        passwords.append(o);
    }
    QJsonArray texts;
    std::vector<Entry> entries;
    for (const auto& copy : m_repo.syncExportList(kMaxUnsaved, false, 0)) {
        if (const auto item = m_repo.syncItem(copy.id, false)) {
            entries.push_back(item->entry);
        }
    }
    // When not everything fits, it is the oldest unsaved copies that stay behind.
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.isSaved() != b.isSaved() ? a.isSaved() : a.lastUsed > b.lastUsed;
    });
    for (const Entry& e : entries) {
        const qsizetype size = e.content.toUtf8().size();
        if (size > kMaxCopyBytes || total + size > kMaxTotalBytes) {
            ++left;
            continue;
        }
        total += size;
        QJsonObject o = described(e);
        o[QStringLiteral("text")] = e.content;
        texts.append(o);
    }
    data[QStringLiteral("passwords")] = passwords;
    data[QStringLiteral("copies")] = texts;
    data[QStringLiteral("left")] = left;
    return data;
}

} // namespace clipitto
