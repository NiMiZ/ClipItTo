#include "QtClipboardBackend.h"

#include "ClipFilter.h"
#include "ImageCodec.h"
#include "SourceApp.h"

#include <QDir>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMimeData>
#include <QUrl>

#include <algorithm>
#include <utility>

Q_LOGGING_CATEGORY(lcQtClipboard, "clipitto.capture.qt")

namespace clipitto::capture {

QtClipboardBackend::QtClipboardBackend(QClipboard* clipboard, bool capturePrimary, QObject* parent,
                                       NativeReader nativeReader, ChangeCounter changeCounter)
    : CaptureBackend(parent)
    , m_clipboard(clipboard)
    , m_capturePrimary(capturePrimary)
    , m_nativeReader(std::move(nativeReader))
    , m_changeCounter(std::move(changeCounter))
{
    const QString platform = QGuiApplication::platformName();
    if (!m_nativeReader && (platform == QLatin1String("windows") || platform == QLatin1String("cocoa"))) {
        m_nativeReader = [this] { return readNativeClipboard(readMarkedText(), [this] { return wantsImages(); }); };
    }
    if (!m_changeCounter && platform == QLatin1String("cocoa")) {
        m_changeCounter = clipboardChangeCount;
    }
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &QtClipboardBackend::readNative);
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &QtClipboardBackend::poll);
}

void QtClipboardBackend::start()
{
    stop();
    // What is on the clipboard now is not a new copy: only changes after this count.
    m_lastCount = m_changeCounter ? m_changeCounter() : -1;
    if (m_lastCount >= 0) {
        m_poll.start(); // no change event on this platform (macOS)
    } else {
        m_clipboardConn = connect(m_clipboard, &QClipboard::dataChanged, this,
                                  [this] { read(QClipboard::Clipboard); });
    }
    if (m_capturePrimary && m_clipboard->supportsSelection()) {
        m_selectionConn = connect(m_clipboard, &QClipboard::selectionChanged, this,
                                  [this] { read(QClipboard::Selection); });
    }
}

void QtClipboardBackend::stop()
{
    disconnect(m_clipboardConn);
    disconnect(m_selectionConn);
    m_retry.stop();
    m_poll.stop();
}

void QtClipboardBackend::poll()
{
    const qint64 count = m_changeCounter();
    if (count < 0 || count == m_lastCount) {
        return;
    }
    m_lastCount = count;
    read(QClipboard::Clipboard);
}

void QtClipboardBackend::read(QClipboard::Mode mode)
{
    if (mode == QClipboard::Clipboard && m_nativeReader) {
        m_retries = 0; // a new copy replaces one still being retried
        m_retry.stop();
        readNative();
        return;
    }
    const QMimeData* data = m_clipboard->mimeData(mode);
    if (!data) {
        return;
    }
    // Files copied in a file manager: their paths, unless the copy offers plain text of its own.
    const auto offersPlainText = [](const QStringList& formats) {
        return std::any_of(formats.begin(), formats.end(), [](const QString& f) {
            return f.startsWith(QLatin1String("text/plain"), Qt::CaseInsensitive) || f == QLatin1String("UTF8_STRING");
        });
    };
    if (mode == QClipboard::Clipboard && !offersPlainText(data->formats()) && emitFiles(data, data->formats())) {
        return;
    }
    if (data->hasText()) {
        const QStringList formats = data->formats();
        if (ClipFilter::isSensitive(formats) && (!readMarkedText() || mode != QClipboard::Clipboard)) {
            // Never fetched: only the markers (a marked primary selection isn't a password copy).
            emit captured(QString(), formats);
        } else {
            const QString text = data->text(); // once: each read can be a round trip to the owner
            emitText(text, formats, mode == QClipboard::Clipboard ? htmlOf(data, text, /*sameRead=*/true) : QString(),
                     mode == QClipboard::Selection);
        }
    } else if (mode == QClipboard::Clipboard && data->hasImage()) {
        readImage(data->formats()); // text wins when a copy offers both
    }
}

// Files copied in a file manager carry no text (Windows Explorer, Finder): their local paths, one per line, are
// recorded as the copy, so the list shows the files and pasting gives the paths.
bool QtClipboardBackend::emitFiles(const QMimeData* data, const QStringList& formats)
{
    // Checked on what is read now as well: the clipboard may have changed since a native read.
    if (!data || !data->hasUrls() || ClipFilter::isSensitive(formats) || ClipFilter::isSensitive(data->formats())) {
        return false;
    }
    QStringList paths;
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile()) {
            paths << QDir::toNativeSeparators(url.toLocalFile());
        }
    }
    if (paths.isEmpty()) {
        return false;
    }
    emitText(paths.join(QLatin1Char('\n')), formats);
    return true;
}

void QtClipboardBackend::readImage(const QStringList& formats)
{
    if (ClipFilter::isSensitive(formats)) {
        return; // never read what a password manager marked
    }
    if (!wantsImages()) {
        return; // it would be dropped: not fetched from its owner, not encoded
    }
    const QMimeData* data = m_clipboard->mimeData(QClipboard::Clipboard);
    // Checked again on what is read now: on Windows this is a second look at the clipboard
    // after the native read, and it may have changed in between.
    if (!data || !data->hasImage() || ClipFilter::isSensitive(data->formats())) {
        return;
    }
    if (m_clipboard->ownsClipboard()) {
        return; // our own paste: its echo is ignored anyway, no need to encode it
    }
    // X11/Wayland: the PNG as the source sent it, decoded off the GUI thread. Otherwise the
    // picture as Qt converts it.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (data->hasFormat(QStringLiteral("image/png"))) {
        encode({QImage(), data->data(QStringLiteral("image/png")), QStringLiteral("image/png"), formats, now});
    } else {
        encode({qvariant_cast<QImage>(data->imageData()), QByteArray(), QString(), formats, now});
    }
}

void QtClipboardBackend::encode(PendingImage pending)
{
    if (m_encoding) {
        m_waiting = std::move(pending);
        return;
    }
    m_encoding = true;
    auto done = [this, formats = pending.formats, copiedAt = pending.copiedAt](std::optional<ImageClip> clip) {
        m_encoding = false;
        if (clip) {
            clip->copiedAt = copiedAt;
            emit capturedImage(*clip, formats);
        }
        if (m_waiting) {
            encode(*std::exchange(m_waiting, std::nullopt));
        }
    };
    if (pending.data.isEmpty()) {
        encodeImageAsync(pending.image, maxImageBytes(), this, std::move(done));
    } else {
        encodeImageDataAsync(pending.data, pending.type, maxImageBytes(), this, std::move(done));
    }
}

// The copy's HTML, if it is the same copy as `text`: the clipboard may have changed since the native read, and
// an app's HTML for another text must never be stored under this one.
QString QtClipboardBackend::htmlOf(const QMimeData* data, const QString& text, bool sameRead) const
{
    // Never a marked copy's: its HTML is not read at all, only (when kept) its text.
    if (!readRichText() || !data || ClipFilter::isSensitive(data->formats()) || !data->hasHtml()) {
        return {};
    }
    const auto lines = [](QString t) { return t.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).trimmed(); };
    // `sameRead`: `text` was just read from `data` itself, so it is not fetched from the owner a second time to compare.
    return sameRead || lines(data->text()) == lines(text) ? data->html() : QString();
}

void QtClipboardBackend::emitText(const QString& text, QStringList formats, const QString& html, bool primary)
{
    if (!ClipFilter::isSensitive(formats)) {
        if (readSource()) {
            formats = ClipFilter::withoutSource(formats); // an app can't name itself
            if (const QString source = ClipFilter::sourceMimeType(clipboardSourceApp(primary)); !source.isEmpty()) {
                formats << source;
            }
        }
        emit captured(text, formats, html);
    } else if (!readMarkedText()) {
        emit captured(QString(), formats); // only the markers: the pipeline drops it
    } else {
        formats = ClipFilter::withoutSource(formats); // an app can't name itself
        if (const QString source = ClipFilter::sourceMimeType(clipboardSourceApp()); !source.isEmpty()) {
            formats << source;
        }
        emit captured(text, formats);
    }
}

void QtClipboardBackend::readNative()
{
    const NativeClipboardRead result = m_nativeReader();
    switch (result.status) {
    case NativeClipboardRead::Status::Unsupported: {
        m_nativeReader = nullptr; // this platform has none: Qt from now on
        read(QClipboard::Clipboard);
        return;
    }
    case NativeClipboardRead::Status::Ok:
        if (!result.image.isEmpty()) {
            // A picture, read with the markers checked in the same clipboard session.
            if (!m_clipboard->ownsClipboard() && wantsImages()) {
                encode({QImage(), result.image, result.imageType, result.formats, QDateTime::currentDateTimeUtc()});
            }
            return;
        }
        emitText(result.text, result.formats, htmlOf(m_clipboard->mimeData(QClipboard::Clipboard), result.text));
        return;
    case NativeClipboardRead::Status::NoText:
        if (result.pictureSkipped) {
            return; // a picture that is not wanted now: as if it had been read and dropped
        }
        emitFiles(m_clipboard->mimeData(QClipboard::Clipboard), result.formats); // files copied in Explorer have no text
        return;
    case NativeClipboardRead::Status::Busy:
        if (m_retries < kMaxRetries) {
            m_retry.start(20 << m_retries);
            ++m_retries;
        } else {
            qCWarning(lcQtClipboard) << "clipboard text still unavailable after" << kMaxRetries
                                     << "retries; this copy is not recorded";
        }
        return;
    }
}

} // namespace clipitto::capture
