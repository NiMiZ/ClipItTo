#pragma once

#include "AppRules.h"
#include "ClipFilter.h"
#include "Entry.h"
#include "PasswordIgnore.h"
#include "PasswordRules.h"

#include <QElapsedTimer>
#include <QObject>

#include <functional>

namespace clipitto {

class PasswordVault;

namespace db {
class Repository;
}

// Captured text or picture -> filter -> store (dedupe) -> prune. Shared by every capture backend.
class CapturePipeline : public QObject {
    Q_OBJECT

public:
    CapturePipeline(db::Repository& repo, int maxHistory, qint64 maxItemBytes, QObject* parent = nullptr);

    void setLimits(int maxHistory, qint64 maxItemBytes);
    // maxImages = 0 records no pictures at all.
    void setImageLimits(int maxImages, qint64 maxImageBytes);
    int maxImages() const { return m_maxImages; }
    ClipFilter& filter() { return m_filter; }

    // Copies marked by a password manager are kept as password copies, sealed with `vault`
    // (owned by the caller), when `keep` and the vault has a master password; otherwise they
    // are rejected as before. `group` is where new ones go ("" for none).
    void setPasswords(const PasswordVault* vault, bool keep, const QString& group);
    // Whether marked copies are kept now: capture backends read their text only then.
    bool keepsPasswords() const;
    // Copies that look like a secret (secretscan) are kept as password copies when passwords are kept.
    void setDetectSecrets(bool on) { m_detectSecrets = on; }
    // Same for a copy that looks like a generated password (secretscan::looksLikeGeneratedPassword); off by default.
    void setDetectPasswords(bool on) { m_detectPasswords = on; }
    // The user's own rules (password_rules): a copy that fits one is kept as a password copy, like detect_passwords.
    void setPasswordRules(const QList<PasswordRule>& rules) { m_passwordRules = rules; }
    // What is never GUESSED to be a password (PasswordIgnore.h): the built-in shapes (paths, %VARIABLES%, URLs...) and the
    // user's own texts (password_ignore). Applies to detect_passwords and password_rules only, never to copies a password
    // manager marked or to keys, tokens and card numbers (detect_secrets).
    void setPasswordIgnore(bool builtin, const QStringList& rules, const QStringList& shapesOff = {})
    {
        m_ignoreOff = shapesOff;
        m_ignoreBuiltin = builtin;
        m_passwordIgnore = rules;
    }
    // What the user set for text copied from a program (app_rules). The backends report the program only while there are
    // rules (setReadSource); its name is used here and not stored, except as the note of a password copy.
    void setAppRules(const QList<AppRule>& rules) { m_appRules = rules; }
    // A new copy that is just a one-time code (apprules::isOneTimeCode) is marked Paste once.
    void setOnceCodes(bool on) { m_onceCodes = on; }
    // Keep the HTML of a copy that has formatting next to its text (keep_formatting).
    void setKeepFormatting(bool on);

    // "Ignore while gaming": asked when a copy arrives; while it says true, ordinary copies and pictures are not
    // recorded. Password copies are handled as usual. Null: never held.
    void setHold(std::function<bool()> hold) { m_hold = std::move(hold); }
    // While on, what is processed was sent by the user on purpose (Receive from phone): the hold does not apply.
    void setSentByUser(bool on) { m_sentByUser = on; }

    // Auto grouping (auto_group, off by default): a new plain text copy that matches what was learned from the
    // user's groups is filed in the best matching group, off the GUI thread (AutoGroup.h). Never for password
    // copies (marked, detected, or by a rule) or pictures. Turning it off keeps what was filed.
    void setAutoGrouping(bool on);
    // Copies being matched right now (0 when idle); for tests and shutdown.
    int autoGroupingPending() const { return m_autoPending; }

    // While paused (the database is busy elsewhere, e.g. being encrypted), accepted clips
    // wait in memory; resuming stores them in order.
    void setPaused(bool paused);
    bool isPaused() const { return m_paused; }

    // The panic key: drops what waits in memory while the pipeline is paused (overwritten first), and ignores whatever
    // is captured during the next `quietMs` milliseconds, so a copy that was already on its way (a queued call from a
    // capture helper) cannot put back what was just wiped. The clipboard itself is emptied by the caller.
    void discardPending(int quietMs);
    bool inQuietPeriod(); // discardPending() was called less than its quietMs ago: captures are ignored
    // Whether a picture copied now could be kept: false while pictures are off, in the quiet period, or held by a game. For
    // the capture backends, so a picture that would be dropped is not read, decoded and encoded first.
    bool wantsImages();

public slots:
    // `html`: the copy's formatted version when the backend has it; kept only if it has formatting (RichText.h).
    void process(const QString& text, const QStringList& mimeTypes, const QString& html = QString());
    void processImage(const clipitto::ImageClip& image, const QStringList& mimeTypes);

signals:
    void stored(qint64 id, bool inserted);
    void rejected(clipitto::ClipFilter::Verdict verdict);
    // A marked copy was dropped because no master password is set (with keeping turned on).
    void passwordSkipped();
    // A password copy that is new (not the same password copied again): its entry id and the
    // app it came from ("" when unknown), for "ask for a name after copying a password".
    void passwordStored(qint64 id, const QString& sourceApp);
    // A new copy was put in `group` automatically (it carries the "auto" tag).
    void autoFiled(qint64 id, const QString& group);

private:
    struct Text {
        QString text;
        QString html;
        bool secretLike = false; // looks like a key or password: never auto-filed
        CopyMarks marks;
    };
    void store(const Text& copy);
    void storeImage(const ImageClip& image);
    struct SealedCopy {
        QByteArray sealed;
        QString match;
        QString note;
    };
    void storeSecret(const SealedCopy& copy);
    void autoFile(qint64 id, const QString& text);

    db::Repository& m_repo;
    ClipFilter m_filter;
    int m_maxHistory;
    int m_maxImages = 100;
    bool m_paused = false;
    QElapsedTimer m_quiet; // running: captures are ignored until m_quietMs have passed (discardPending)
    qint64 m_quietMs = 0;
    QList<Text> m_waiting;
    QList<ImageClip> m_waitingImages; // a few at most: pictures are big
    QList<SealedCopy> m_waitingSecrets; // sealed already: never held in clear
    const PasswordVault* m_vault = nullptr;
    bool m_keepPasswords = false;
    bool m_detectSecrets = false;
    bool m_detectPasswords = false;
    QList<PasswordRule> m_passwordRules;
    bool m_ignoreBuiltin = true;
    QStringList m_passwordIgnore;
    QStringList m_ignoreOff;
    QList<AppRule> m_appRules;
    bool m_onceCodes = false;
    bool m_keepFormatting = true;
    bool m_autoGroup = false;
    int m_autoPending = 0;
    QString m_passwordGroup;
    std::function<bool()> m_hold;
    bool m_sentByUser = false;
};

} // namespace clipitto
