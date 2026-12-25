#include "CapturePipeline.h"

#include "PasswordIgnore.h"
#include "RichText.h"
#include "SecretScan.h"
#include "PasswordVault.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QFutureWatcher>
#include <QLoggingCategory>
#include <QtConcurrent>

#include <utility>

Q_LOGGING_CATEGORY(lcCapture, "clipitto.capture")

namespace clipitto {

CapturePipeline::CapturePipeline(db::Repository& repo, int maxHistory, qint64 maxItemBytes, QObject* parent)
    : QObject(parent)
    , m_repo(repo)
    , m_filter(maxItemBytes)
    , m_maxHistory(maxHistory)
{
}

void CapturePipeline::setLimits(int maxHistory, qint64 maxItemBytes)
{
    m_maxHistory = maxHistory;
    m_filter.setMaxBytes(maxItemBytes);
}

void CapturePipeline::setImageLimits(int maxImages, qint64 maxImageBytes)
{
    m_maxImages = qMax(0, maxImages);
    m_filter.setMaxImageBytes(maxImageBytes);
    if (m_maxImages == 0) {
        m_waitingImages.clear(); // turned off: don't store what was waiting either
    }
}

void CapturePipeline::setKeepFormatting(bool on)
{
    m_keepFormatting = on;
    if (!on) {
        for (Text& waiting : m_waiting) {
            waiting.html.clear(); // turned off while paused: what is queued keeps no formatted version either
        }
    }
}

void CapturePipeline::setAutoGrouping(bool on)
{
    m_autoGroup = on;
    m_repo.setAutoGrouping(on);
}

void CapturePipeline::setPasswords(const PasswordVault* vault, bool keep, const QString& group)
{
    m_vault = vault;
    m_keepPasswords = keep;
    m_passwordGroup = group;
}

bool CapturePipeline::keepsPasswords() const
{
    return m_keepPasswords && m_vault && m_vault->isSetUp();
}

void CapturePipeline::setPaused(bool paused)
{
    m_paused = paused;
    if (paused) {
        return;
    }
    const QList<Text> waiting = std::exchange(m_waiting, {});
    for (const Text& copy : waiting) {
        store(copy);
    }
    const QList<SealedCopy> secrets = std::exchange(m_waitingSecrets, {});
    for (const SealedCopy& copy : secrets) {
        storeSecret(copy);
    }
    const QList<ImageClip> images = std::exchange(m_waitingImages, {});
    for (const ImageClip& image : images) {
        storeImage(image);
    }
}

bool CapturePipeline::inQuietPeriod()
{
    if (!m_quiet.isValid()) {
        return false;
    }
    if (m_quiet.elapsed() < m_quietMs) {
        return true;
    }
    m_quiet.invalidate();
    return false;
}

void CapturePipeline::discardPending(int quietMs)
{
    for (Text& copy : m_waiting) {
        copy.text.fill(QLatin1Char('\0'));
        copy.html.fill(QLatin1Char('\0'));
    }
    m_waiting.clear();
    for (ImageClip& image : m_waitingImages) {
        image.png.fill('\0');
    }
    m_waitingImages.clear();
    m_waitingSecrets.clear(); // sealed already
    if (quietMs > 0) {
        m_quietMs = quietMs;
        m_quiet.start();
    }
}

// The same answers processImage() gives before it looks at the picture. While a game holds copies, a picture still goes
// through when one of our own is expected back: the filter has to see it to tell an echo from another picture.
bool CapturePipeline::wantsImages()
{
    if (inQuietPeriod() || m_maxImages == 0) {
        return false;
    }
    return m_sentByUser || !m_hold || m_filter.expectsOwnImage() || !m_hold();
}

void CapturePipeline::processImage(const ImageClip& image, const QStringList& mimeTypes)
{
    if (inQuietPeriod()) {
        return;
    }
    if (m_maxImages == 0) {
        return; // pictures are turned off
    }
    const ClipFilter::Verdict verdict = m_filter.checkImage(image, mimeTypes);
    if (verdict != ClipFilter::Verdict::Accept) {
        qCDebug(lcCapture) << "skipped image, verdict" << int(verdict) << "bytes" << image.png.size();
        emit rejected(verdict);
        return;
    }
    if (!m_sentByUser && m_hold && m_hold()) {
        qCDebug(lcCapture) << "skipped image: a game is running";
        return;
    }
    if (m_paused) {
        constexpr qsizetype kMaxWaitingImages = 2; // pictures are big, and held unencrypted here
        m_waitingImages << image;
        while (m_waitingImages.size() > kMaxWaitingImages) {
            m_waitingImages.removeFirst();
        }
        return;
    }
    storeImage(image);
}

void CapturePipeline::storeImage(const ImageClip& image)
{
    try {
        const auto result = m_repo.ingestImage(image);
        if (result.inserted) {
            m_repo.pruneImages(m_maxImages);
        }
        emit stored(result.id, result.inserted);
    } catch (const db::DbError& e) {
        qCWarning(lcCapture) << "failed to store image:" << e.what();
    }
}

void CapturePipeline::process(const QString& rawText, const QStringList& mimeTypes, const QString& html)
{
    if (inQuietPeriod()) {
        return;
    }
    // Line ends are stored as LF, so the same text copied with CRLF and with LF is one entry. Windows and macOS already
    // deliver LF; this makes Linux (Qt and wl-paste) the same.
    QString text = rawText;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    ClipFilter::Verdict verdict = m_filter.check(text, mimeTypes);
    // What is only a guess (detect_passwords, password_rules) is dropped when the copy is clearly not a password: a path,
    // an environment variable, a URL, or one of the user's own ignore texts. Marked copies and secretscan::kindOf are
    // never asked.
    passwordignore::Verdict ignore;
    if (verdict == ClipFilter::Verdict::Accept && (m_detectPasswords || !m_passwordRules.isEmpty())) {
        ignore = passwordignore::check(m_ignoreBuiltin, m_passwordIgnore, text, m_ignoreOff);
    }
    const bool guessPassword = !ignore.ignored();
    // A key or token is never given a formatted version, whether it is kept as a password copy or not.
    // Each of the three tests reads the text once; both answers below come from them.
    const bool accepted = verdict == ClipFilter::Verdict::Accept;
    const QString kind = accepted && m_detectSecrets ? secretscan::kindOf(text) : QString();
    const bool ruleHit = accepted && guessPassword && passwordrules::matchesAny(m_passwordRules, text);
    const bool generated = accepted && guessPassword && m_detectPasswords && secretscan::looksLikeGeneratedPassword(text);
    const bool looksSecret = !kind.isEmpty() || generated || ruleHit;
    QString detected; // what an unmarked copy looks like, when it is kept as a password anyway
    if (accepted && (m_detectSecrets || m_detectPasswords || !m_passwordRules.isEmpty()) && keepsPasswords()) {
        detected = kind;
        if (detected.isEmpty() && ruleHit) {
            detected = QStringLiteral("Matches your password rule");
        }
        if (detected.isEmpty() && generated) {
            detected = QStringLiteral("Looks like a password"); // stored as is, like the kinds from secretscan::kindOf
        }
        if (detected.isEmpty() && ignore.ignored()) {
            // The class of reason only ("built-in shape: file path"), never the text.
            qCDebug(lcCapture).noquote() << "password guess: ignored by" << passwordignore::describe(ignore);
        }
        if (detected.isEmpty() && m_detectPasswords && text.size() >= 8 && text.size() <= 64
            && !text.contains(QLatin1Char('\n')) && !text.contains(QLatin1Char('\r'))) {
            // Say why a short single-line copy was not taken (the class of reason only, never the text). Debug level: it is
            // written for every such copy, so with the daemon's --verbose off nothing about when copies were made is kept.
            qCDebug(lcCapture).noquote() << "detect_passwords: not taken:" << secretscan::whyNotGeneratedPassword(text);
        }
        if (!detected.isEmpty()) {
            verdict = ClipFilter::Verdict::Sensitive; // an unmarked key, token or password: kept like a password copy
        }
    }
    const apprules::Outcome app =
        accepted && !m_appRules.isEmpty() ? apprules::outcomeFor(m_appRules, ClipFilter::sourceApp(mimeTypes)) : apprules::Outcome();
    if (app.password) {
        verdict = ClipFilter::Verdict::Sensitive; // the user said so: sealed, or not kept at all
    }
    if (verdict == ClipFilter::Verdict::Sensitive && m_keepPasswords && !keepsPasswords()) {
        // Backends don't even read the text then; say why nothing was kept.
        qCDebug(lcCapture) << "password copied: not kept, no master password is set";
        emit rejected(verdict);
        emit passwordSkipped();
        return;
    }
    // A password to keep. Tested without copying the text: only the sealing below makes a copy of it.
    const bool password = verdict == ClipFilter::Verdict::Sensitive && keepsPasswords() && !QStringView(text).trimmed().isEmpty();
    if (password && m_filter.tooLarge(text)) {
        qCDebug(lcCapture) << "password copied: not kept, too large";
        emit rejected(ClipFilter::Verdict::TooLarge); // the same cap as any copy (max_item_bytes)
        return;
    }
    if (password) {
        // Sealed right away: the password is never stored, queued or logged in clear.
        QByteArray plain = text.toUtf8();
        QString note = ClipFilter::sourceApp(mimeTypes);
        if (note.isEmpty()) {
            note = detected;
        }
        SealedCopy copy{m_vault->seal(plain), m_vault->match(plain), note};
        PasswordVault::wipe(plain);
        if (m_paused) {
            m_waitingSecrets << copy;
            while (m_waitingSecrets.size() > m_maxHistory) {
                m_waitingSecrets.removeFirst();
            }
            return;
        }
        storeSecret(copy);
        return;
    }
    if (verdict != ClipFilter::Verdict::Accept) {
        if (verdict == ClipFilter::Verdict::Sensitive) {
            qCDebug(lcCapture) << "password copied: not kept," << (keepsPasswords() ? "it had no text" : "password copies are off");
        } else {
            qCDebug(lcCapture) << "skipped clip, verdict" << int(verdict);
        }
        emit rejected(verdict);
        return;
    }
    if (!m_sentByUser && m_hold && m_hold()) {
        qCDebug(lcCapture) << "skipped clip: a game is running";
        return;
    }
    CopyMarks marks;
    marks.once = app.once || (m_onceCodes && apprules::isOneTimeCode(text));
    if (app.forgetMinutes > 0) {
        marks.forgetAt = QDateTime::currentDateTimeUtc().addSecs(qint64(app.forgetMinutes) * 60);
    }
    // Only a version that says more than the text, and fits the same size cap as a copy.
    QString rich;
    if (m_keepFormatting && !looksSecret && !html.isEmpty() && !m_filter.tooLarge(html)
        && richtext::hasFormatting(html) && richtext::matchesText(html, text)) {
        rich = html;
    }
    if (m_paused) {
        // The same text copied twice is one entry anyway. If one of the two is a copy to keep, it is kept.
        m_waiting.removeIf([&](const Text& w) {
            if (w.text != text) {
                return false;
            }
            if (!w.marks.once && !w.marks.forgetAt.isValid()) {
                marks = {};
            }
            return true;
        });
        constexpr qsizetype kMaxWaitingRich = 50; // HTML can be large and is held in memory while paused
        m_waiting << Text{text, m_waiting.size() < kMaxWaitingRich ? rich : QString(), looksSecret, marks};
        while (m_waiting.size() > m_maxHistory) {
            m_waiting.removeFirst(); // keep memory bounded: the oldest would be pruned anyway
        }
        return;
    }
    store({text, rich, looksSecret, marks});
}

void CapturePipeline::storeSecret(const SealedCopy& copy)
{
    try {
        const auto result = m_repo.ingestSecret(copy.sealed, copy.match, copy.note, m_passwordGroup);
        if (result.inserted) {
            m_repo.prune(m_maxHistory);
        }
        // That it happened, never the password or its note (the app it came from, or what it looks like). Debug level: with the
        // diagnostic log off, nothing about when passwords were copied is kept.
        qCDebug(lcCapture) << "password copied:" << (result.inserted ? "kept, encrypted" : "already kept");
        emit stored(result.id, result.inserted);
        if (result.inserted) {
            emit passwordStored(result.id, copy.note);
        }
    } catch (const db::DbError& e) {
        qCWarning(lcCapture) << "failed to store a password copy:" << e.what();
    }
}

void CapturePipeline::store(const Text& copy)
{
    try {
        const auto result = m_repo.ingestCopy(copy.text, copy.html, m_maxHistory, copy.marks);
        emit stored(result.id, result.inserted);
        // A copy that is to go again is not filed: a group would keep it.
        if (result.inserted && m_autoGroup && !copy.secretLike && !copy.marks.once && !copy.marks.forgetAt.isValid()) {
            autoFile(result.id, copy.text);
        }
    } catch (const db::DbError& e) {
        qCWarning(lcCapture) << "failed to store clip:" << e.what();
    }
}

void CapturePipeline::autoFile(qint64 id, const QString& text)
{
    const std::shared_ptr<const autogroup::Model> model = m_repo.autoModel(); // cached; rebuilt only after learning
    if (!model || model->empty()) {
        return;
    }
    ++m_autoPending;
    const quint64 forgets = m_repo.autoForgets();
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id, forgets] {
        const QString group = watcher->result();
        watcher->deleteLater();
        --m_autoPending;
        if (group.isEmpty() || !m_autoGroup || m_paused || forgets != m_repo.autoForgets()) {
            return; // no clear match (or turned off meanwhile): the copy stays in Recent
        }
        try {
            if (m_repo.setAutoGroup(id, group)) {
                qCDebug(lcCapture) << "auto-filed copy" << id;
                emit autoFiled(id, group);
            }
        } catch (const db::DbError& e) {
            qCWarning(lcCapture) << "failed to file a copy automatically:" << e.what();
        }
    });
    // The worker only reads its own copy of the text and the immutable snapshot.
    watcher->setFuture(QtConcurrent::run([model, text] { return model->classify(text); }));
}

} // namespace clipitto
