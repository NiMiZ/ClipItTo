#include "WlPasteBackend.h"

#include "ClipFilter.h"
#include "ImageCodec.h"

#include <QLoggingCategory>
#include <QProcess>
#include <QDateTime>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <utility>

Q_LOGGING_CATEGORY(lcWlPaste, "clipitto.capture.wlpaste")

namespace clipitto::capture {

namespace {

constexpr int kMaxBackoffMs = 30000;

bool hasText(const QStringList& mimeTypes)
{
    static const QStringList x11TextTargets = {QStringLiteral("UTF8_STRING"), QStringLiteral("STRING"),
                                               QStringLiteral("TEXT")};
    return std::any_of(mimeTypes.begin(), mimeTypes.end(), [](const QString& type) {
        return type.startsWith(QLatin1String("text/")) || x11TextTargets.contains(type);
    });
}

// Plain text, as opposed to e.g. text/html only (what a browser offers for a copied picture).
bool hasPlainText(const QStringList& mimeTypes)
{
    static const QStringList plain = {QStringLiteral("UTF8_STRING"), QStringLiteral("STRING"), QStringLiteral("TEXT")};
    return std::any_of(mimeTypes.begin(), mimeTypes.end(), [](const QString& type) {
        return type.startsWith(QLatin1String("text/plain"), Qt::CaseInsensitive) || plain.contains(type);
    });
}

} // namespace

QString WlPasteBackend::imageType(const QStringList& mimeTypes)
{
    // Only formats with a known, well-tested decoder (see isSupportedImageType), PNG first.
    static const QStringList preferred = {QStringLiteral("image/png"), QStringLiteral("image/bmp"),
                                          QStringLiteral("image/jpeg"), QStringLiteral("image/gif")};
    for (const QString& type : preferred) {
        if (mimeTypes.contains(type, Qt::CaseInsensitive)) {
            return type;
        }
    }
    return {};
}

QString WlPasteBackend::textType(const QStringList& mimeTypes)
{
    // UTF-8 first: the legacy X11 "STRING" target is Latin-1, so Hebrew, Cyrillic, emoji...
    // would arrive as '?'. wl-paste's own "text" pick takes whichever text type comes first.
    static const QStringList preferred = {QStringLiteral("text/plain;charset=utf-8"), QStringLiteral("UTF8_STRING"),
                                          QStringLiteral("text/plain")};
    for (const QString& type : preferred) {
        for (const QString& offered : mimeTypes) {
            if (offered.compare(type, Qt::CaseInsensitive) == 0) {
                return offered;
            }
        }
    }
    return QStringLiteral("text");
}

WlPasteBackend::WlPasteBackend(QString program, QObject* parent)
    : CaptureBackend(parent)
    , m_program(std::move(program))
{
    m_restart.setSingleShot(true);
    connect(&m_restart, &QTimer::timeout, this, &WlPasteBackend::spawnWatcher);
}

WlPasteBackend::~WlPasteBackend()
{
    stop();
}

bool WlPasteBackend::probe(const QString& program, int timeoutMs)
{
    QProcess process;
    process.start(program, {QStringLiteral("--watch"), QStringLiteral("true")});
    if (!process.waitForStarted(1000)) {
        return false; // not installed
    }
    if (process.waitForFinished(timeoutMs)) {
        return false; // exited: "Watch mode requires a compositor that supports ... data-control"
    }
    process.kill();
    process.waitForFinished(1000);
    return true;
}

void WlPasteBackend::start()
{
    m_running = true;
    m_backoffMs = 500;
    spawnWatcher();
}

void WlPasteBackend::stop()
{
    m_running = false;
    m_restart.stop();
    if (m_watcher) {
        m_watcher->disconnect(this);
        m_watcher->kill();
        m_watcher->waitForFinished(1000);
        delete m_watcher;
        m_watcher = nullptr;
    }
}

void WlPasteBackend::spawnWatcher()
{
    if (!m_running) {
        return;
    }
    delete m_watcher;
    m_watcher = new QProcess(this);
    m_watcher->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(m_watcher, &QProcess::readyReadStandardOutput, this, &WlPasteBackend::onWatcherOutput);
    connect(m_watcher, &QProcess::finished, this, &WlPasteBackend::onWatcherFinished);
    connect(m_watcher, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            onWatcherFinished();
        }
    });
    // `echo` prints one line per clipboard change (and once at startup for the current content).
    m_watcher->start(m_program, {QStringLiteral("--watch"), QStringLiteral("echo")});
}

void WlPasteBackend::onWatcherOutput()
{
    m_watcher->readAllStandardOutput(); // content is irrelevant: one line = one change
    m_backoffMs = 500;
    fetch();
}

void WlPasteBackend::onWatcherFinished()
{
    if (!m_running) {
        return;
    }
    qCWarning(lcWlPaste) << m_program << "--watch stopped; restarting in" << m_backoffMs << "ms";
    m_restart.start(m_backoffMs);
    m_backoffMs = std::min(m_backoffMs * 2, kMaxBackoffMs);
}

void WlPasteBackend::fetch()
{
    if (m_fetching) {
        m_changedWhileFetching = true; // coalesce bursts into one more fetch
        return;
    }
    m_fetching = true;
    auto* types = new QProcess(this);
    connect(types, &QProcess::finished, this, [this, types](int exitCode, QProcess::ExitStatus status) {
        types->deleteLater();
        const QStringList mimeTypes = status == QProcess::NormalExit && exitCode == 0
            ? ClipFilter::withoutSource( // an app can't name itself
                  QString::fromUtf8(types->readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            : QStringList();
        // Never read the content of secrets unless password copies are kept (it is sealed
        // right away then; the source app is unknown here). Plain text first, then a
        // picture, then any other text (e.g. only text/html).
        if (ClipFilter::isSensitive(mimeTypes)) {
            if (readMarkedText() && (hasPlainText(mimeTypes) || hasText(mimeTypes))) {
                fetchText(mimeTypes);
            } else {
                emit captured(QString(), mimeTypes); // only the markers: the pipeline drops it
                fetchDone();
            }
        } else if (hasPlainText(mimeTypes)) {
            fetchText(mimeTypes);
        } else if (!imageType(mimeTypes).isEmpty()) {
            if (wantsImages()) {
                fetchImage(mimeTypes);
            } else {
                fetchDone(); // it would be dropped: not fetched
            }
        } else if (hasText(mimeTypes)) {
            fetchText(mimeTypes);
        } else {
            fetchDone();
        }
    });
    connect(types, &QProcess::errorOccurred, this, [this, types](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            types->deleteLater();
            fetchDone();
        }
    });
    // A clipboard owner that never answers must not stop capture for good: m_fetching stays set until this
    // request ends, so a request that hangs would swallow every later copy.
    auto* typesTimeout = new QTimer(types);
    typesTimeout->setSingleShot(true);
    connect(typesTimeout, &QTimer::timeout, types, [types] { types->kill(); });
    typesTimeout->start(5000);
    types->start(m_program, {QStringLiteral("--list-types")});
}

void WlPasteBackend::fetchText(const QStringList& mimeTypes)
{
    auto* text = new QProcess(this);
    connect(text, &QProcess::finished, this, [this, text, mimeTypes](int exitCode, QProcess::ExitStatus status) {
        text->deleteLater();
        if (m_running && status == QProcess::NormalExit && exitCode == 0) {
            const QString plain = QString::fromUtf8(text->readAllStandardOutput());
            // The formatted version too, for an ordinary copy; never for one marked as a password.
            if (readRichText() && !m_changedWhileFetching && !ClipFilter::isSensitive(mimeTypes)
                && mimeTypes.contains(QStringLiteral("text/html"), Qt::CaseInsensitive)) {
                fetchHtml(plain, mimeTypes);
                return;
            }
            emit captured(plain, mimeTypes);
        }
        fetchDone();
    });
    connect(text, &QProcess::errorOccurred, this, [this, text](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            text->deleteLater();
            fetchDone();
        }
    });
    auto* textTimeout = new QTimer(text); // same: an owner that stops halfway through serving the text
    textTimeout->setSingleShot(true);
    connect(textTimeout, &QTimer::timeout, text, [text] { text->kill(); });
    textTimeout->start(15000);
    text->start(m_program, {QStringLiteral("--no-newline"), QStringLiteral("--type"), textType(mimeTypes)});
}

void WlPasteBackend::fetchHtml(const QString& plain, const QStringList& mimeTypes)
{
    auto* html = new QProcess(this);
    // A source that offers HTML but never serves it must not stop capture: the text is reported without it.
    auto* timeout = new QTimer(html);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, html, [html] { html->kill(); });
    timeout->start(5000);
    connect(html, &QProcess::finished, this, [this, html, plain, mimeTypes](int exitCode, QProcess::ExitStatus status) {
        html->deleteLater();
        if (m_running) {
            const bool ok = status == QProcess::NormalExit && exitCode == 0 && !m_changedWhileFetching;
            QByteArray bytes = html->readAllStandardOutput();
            emit captured(plain, mimeTypes, ok && bytes.size() <= 4 * 1024 * 1024 ? QString::fromUtf8(bytes) : QString());
        }
        fetchDone();
    });
    connect(html, &QProcess::errorOccurred, this, [this, html, plain, mimeTypes](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            html->deleteLater();
            emit captured(plain, mimeTypes); // the text is still a copy
            fetchDone();
        }
    });
    html->start(m_program, {QStringLiteral("--no-newline"), QStringLiteral("--type"), QStringLiteral("text/html")});
}

void WlPasteBackend::fetchImage(const QStringList& mimeTypes)
{
    const QString type = imageType(mimeTypes);
    // The picture as the source offers it: allowed somewhat more than the PNG limit (BMP is
    // uncompressed), and only for a while, so a huge or stuck source can't hold us up.
    const qint64 limit = 4 * maxImageBytes();
    constexpr int kTimeoutMs = 15000;
    const QDateTime copiedAt = QDateTime::currentDateTimeUtc();
    auto* image = new QProcess(this);
    auto data = std::make_shared<QByteArray>(); // shared by the handlers below
    auto* timeout = new QTimer(image);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, image, [image] { image->kill(); });
    connect(image, &QProcess::readyReadStandardOutput, image, [image, data, limit] {
        data->append(image->readAllStandardOutput());
        if (data->size() > limit) {
            image->kill();
        }
    });
    connect(image, &QProcess::finished, this,
            [this, image, data, limit, type, mimeTypes, copiedAt](int exitCode, QProcess::ExitStatus status) {
                image->deleteLater();
                data->append(image->readAllStandardOutput());
                const QByteArray bytes = std::exchange(*data, {});
                if (!m_running || status != QProcess::NormalExit || exitCode != 0 || bytes.size() > limit) {
                    fetchDone();
                    return;
                }
                // Still "fetching" until encoded: a burst of copies coalesces into one more
                // fetch instead of piling up decodes.
                encodeImageDataAsync(bytes, type, maxImageBytes(), this,
                                     [this, mimeTypes, copiedAt](std::optional<ImageClip> clip) {
                                         if (m_running && clip) {
                                             clip->copiedAt = copiedAt;
                                             emit capturedImage(*clip, mimeTypes);
                                         }
                                         fetchDone();
                                     });
            });
    connect(image, &QProcess::errorOccurred, this, [this, image](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            image->deleteLater();
            fetchDone();
        }
    });
    image->start(m_program, {QStringLiteral("--type"), type});
    timeout->start(kTimeoutMs);
}

void WlPasteBackend::fetchDone()
{
    m_fetching = false;
    if (m_changedWhileFetching && m_running) {
        m_changedWhileFetching = false;
        fetch();
    }
}

} // namespace clipitto::capture
