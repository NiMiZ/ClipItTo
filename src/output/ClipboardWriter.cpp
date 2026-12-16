#include "ClipboardWriter.h"

#include "ClipFilter.h"
#include "DesktopIntegration.h"
#if defined(__APPLE__)
#include "MacPasteboard.h"
#endif

#include <QClipboard>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QImage>
#include <QMetaType>
#include <QMimeData>
#include <QVariant>

#include <future>
#include <utility>

namespace clipitto {

namespace {

// What is on the clipboard compared with what was pasted: a hash of the size and the pixels (whatever the format).
QByteArray pictureHash(const QImage& image)
{
    if (image.isNull()) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    const qint32 size[2] = {argb.width(), argb.height()};
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(size), sizeof(size)));
    const qsizetype rowBytes = qsizetype(argb.width()) * 4;
    for (int y = 0; y < argb.height(); ++y) {
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(argb.constScanLine(y)), rowBytes));
    }
    return hash.result();
}

// The picture on the clipboard: Qt converts it where the platform clipboard says so (X11, Windows, macOS); a clipboard
// that just holds the PNG we put there (the offscreen platform) is read from those bytes.
QImage clipboardPicture(QClipboard* clipboard)
{
    QImage image = clipboard->image(QClipboard::Clipboard);
    if (image.isNull()) {
        if (const QMimeData* data = clipboard->mimeData(QClipboard::Clipboard)) {
            const QByteArray png = data->data(QStringLiteral("image/png"));
            if (!png.isEmpty()) {
                image = QImage::fromData(png, "PNG");
            }
        }
    }
    return image;
}


#if defined(_WIN32) || defined(__APPLE__)
// A picture for the clipboard whose pixels are decoded elsewhere (a worker thread): the image form is handed out when a
// program asks for it, so putting the picture on the clipboard does not wait for the decoding. The extra formats (the
// PNG bytes) are set on it as usual.
class PictureData : public QMimeData {
public:
    explicit PictureData(std::shared_future<QImage> image) : m_image(std::move(image)) {}

    QStringList formats() const override
    {
        QStringList all = QMimeData::formats();
        if (!all.contains(imageFormat())) {
            all.prepend(imageFormat());
        }
        return all;
    }
    bool hasFormat(const QString& mimeType) const override
    {
        return mimeType == imageFormat() || QMimeData::hasFormat(mimeType);
    }

protected:
    QVariant retrieveData(const QString& mimeType, QMetaType type) const override
    {
        if (mimeType == imageFormat()) {
            return m_image.get(); // a QImage, waited for if the worker is not done yet
        }
        return QMimeData::retrieveData(mimeType, type);
    }

private:
    static QString imageFormat() { return QStringLiteral("application/x-qt-image"); }
    std::shared_future<QImage> m_image;
};
#endif
} // namespace

ClipboardWriter::ClipboardWriter(QClipboard* clipboard, ClipFilter& filter, DesktopIntegration* integration)
    : m_clipboard(clipboard)
    , m_filter(filter)
    , m_integration(integration)
{
}

void ClipboardWriter::setImage(const QByteArray& png, const QString& pixelHash, bool once)
{
    m_filter.noteOwnImage(pixelHash, once);
    // The pixels are decoded on a worker thread, not here: a large picture takes long enough to be felt on this one.
    // Linux serves the stored PNG as it is, so it decodes only to tell a Paste once picture apart later.
    std::shared_future<QImage> decoded;
#if defined(__linux__)
    if (once)
#endif
    {
        decoded = std::async(std::launch::async, [png] { return QImage::fromData(png, "PNG"); }).share();
    }
    m_pendingImage = once ? std::async(std::launch::async, [decoded] { return pictureHash(decoded.get()); }).share()
                          : std::shared_future<QByteArray>();
    if (once) {
        m_filter.ownPasswordDone(); // a password paste still waiting is no longer what the clipboard holds
    }
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboardImage(png);
        return;
    }
#if defined(_WIN32) || defined(__APPLE__)
    // The bitmap form (CF_DIB / CF_DIBV5 on Windows, TIFF on macOS) for the many apps that only take that is made from
    // the decoded picture when one asks for it; the standard "PNG" format keeps transparency for those that read it.
    auto* data = new PictureData(decoded);
#else
    auto* data = new QMimeData;
#endif
#if defined(_WIN32)
    data->setData(QStringLiteral("application/x-qt-windows-mime;value=\"PNG\""), png);
#elif defined(__linux__)
    // X11 and Wayland apps ask for image/png: the stored bytes serve as they are, nothing to decode.
    data->setData(QStringLiteral("image/png"), png);
#elif defined(__APPLE__)
    // Qt offers the picture to Cocoa as TIFF and PNG (public.tiff, public.png).
    data->setData(QStringLiteral("image/png"), png);
#else
#error "unsupported platform"
#endif
    m_clipboard->setMimeData(data, QClipboard::Clipboard);
}

void ClipboardWriter::setText(const QString& text)
{
    m_filter.noteOwnWrite(text);
    writeText(text);
}

void ClipboardWriter::setFilledSnippet(const QString& text)
{
    m_filter.noteOwnFilled(text);
    writeText(text);
}

void ClipboardWriter::writeText(const QString& text)
{
    m_pendingImage = {};
    m_filter.ownImageDone();
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboard(text);
    } else {
        m_clipboard->setText(text, QClipboard::Clipboard);
    }
}

void ClipboardWriter::setRich(const QString& text, const QString& html)
{
    m_pendingImage = {};
    m_filter.ownImageDone();
    m_filter.noteOwnWrite(text);
    auto* data = new QMimeData;
    data->setText(text); // for apps that take plain text only
    data->setHtml(html); // Qt converts it to "HTML Format" on Windows and public.html on macOS
    m_clipboard->setMimeData(data, QClipboard::Clipboard);
}

ClipboardWriter::ClearResult ClipboardWriter::clearPasted()
{
    if (m_pendingImage.valid()) {
        return clearPastedImage();
    }
    // A newer copy the capture has seen ends the wait (ClipFilter forgets the password then).
    if (!m_filter.ownPasswordPending()) {
        return ClearResult::NothingPending;
    }
    ClearResult result = ClearResult::Cleared;
#if defined(__APPLE__)
    if (m_macChangeCount >= 0) {
        result = clearPasteboardIfUnchanged(m_macChangeCount) ? ClearResult::Cleared : ClearResult::Changed;
        m_macChangeCount = -1;
        m_filter.ownPasswordDone();
        return result;
    }
#endif
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboard(QString());
    } else {
        // Ownership first (X11, Wayland, Windows say whether the clipboard is still ours), then the content: a
        // copy of ours that someone replaced with another text, a picture or files is not ours to empty.
        // (The content is the test, not ownership alone: a clipboard manager that took over and serves the same
        // password still gets emptied, and Qt platforms that cannot report ownership work the same way.)
        if (!m_filter.isOwnPassword(m_clipboard->text(QClipboard::Clipboard))) {
            result = ClearResult::Changed;
        } else {
            m_clipboard->clear(QClipboard::Clipboard);
            // Read back: some systems accept the call and do nothing.
            if (m_filter.isOwnPassword(m_clipboard->text(QClipboard::Clipboard))) {
                result = ClearResult::Unsupported;
            }
        }
    }
    m_filter.ownPasswordDone();
    return result;
}

ClipboardWriter::ClearResult ClipboardWriter::clearAll()
{
    // Nothing may be waiting to clear "later" any more, and no late echo of a paste of ours may be taken for a copy.
    m_pendingImage = {};
    m_macChangeCount = -1;
    m_filter.ownPasswordDone();
    m_filter.ownImageDone();
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboard(QString()); // cannot be read back
        return ClearResult::Cleared;
    }
#if defined(__APPLE__)
    if (QGuiApplication::platformName() == QLatin1String("cocoa")) {
        clearPasteboard();
        return ClearResult::Cleared;
    }
#endif
    if (m_clipboard->supportsSelection()) {
        m_clipboard->clear(QClipboard::Selection);
    }
    m_clipboard->clear(QClipboard::Clipboard);
    // Read back: some systems accept the call and do nothing. Only whether anything is offered, never what.
    const QMimeData* now = m_clipboard->mimeData(QClipboard::Clipboard);
    const QMimeData* selection = m_clipboard->supportsSelection() ? m_clipboard->mimeData(QClipboard::Selection) : nullptr;
    const bool left = (now && !now->formats().isEmpty()) || (selection && !selection->formats().isEmpty());
    return left ? ClearResult::Unsupported : ClearResult::Cleared;
}

ClipboardWriter::ClearResult ClipboardWriter::clearPastedImage()
{
    const std::shared_future<QByteArray> pastedHash = std::exchange(m_pendingImage, {});
    // A newer copy the capture has seen ends the wait (ClipFilter forgets the picture then).
    if (!m_filter.ownImagePending()) {
        return ClearResult::NothingPending;
    }
    const QByteArray pasted = pastedHash.valid() ? pastedHash.get() : QByteArray();
    ClearResult result = ClearResult::Cleared;
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboard(QString()); // cannot be read back: the capture's check above is all there is
    } else if (pictureHash(clipboardPicture(m_clipboard)) != pasted) {
        result = ClearResult::Changed; // something else is there now: not ours to empty
    } else {
        m_clipboard->clear(QClipboard::Clipboard);
        if (pictureHash(clipboardPicture(m_clipboard)) == pasted) {
            result = ClearResult::Unsupported; // the system accepted the call and did nothing
        }
    }
    m_filter.ownImageDone();
    return result;
}

void ClipboardWriter::setPassword(const QString& text)
{
    m_pendingImage = {};
    m_filter.ownImageDone();
    m_filter.noteOwnPassword(text);
    m_macChangeCount = -1;
    if (m_integration && m_integration->isAvailable()) {
        m_integration->setClipboard(text);
        return;
    }
#if defined(__APPLE__)
    // The real pasteboard, marked the way macOS password managers mark theirs. (Other Qt
    // platforms on a Mac, like the offscreen one the tests use, keep their own clipboard.)
    if (QGuiApplication::platformName() == QLatin1String("cocoa")) {
        m_macChangeCount = setConcealedText(text);
        return;
    }
#endif
    auto* data = new QMimeData;
    data->setText(text);
#if defined(_WIN32)
    // The formats Windows' clipboard history and cloud clipboard honour (registered formats).
    const QByteArray zero(4, '\0'); // DWORD 0
    data->setData(QStringLiteral("application/x-qt-windows-mime;value=\"ExcludeClipboardContentFromMonitorProcessing\""),
                  zero);
    data->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanIncludeInClipboardHistory\""), zero);
    data->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanUploadToCloudClipboard\""), zero);
#elif defined(__linux__)
    data->setData(QStringLiteral("x-kde-passwordManagerHint"), QByteArrayLiteral("secret"));
#elif defined(__APPLE__)
    data->setData(QStringLiteral("org.nspasteboard.ConcealedType"), QByteArrayLiteral(" "));
#else
#error "unsupported platform"
#endif
    m_clipboard->setMimeData(data, QClipboard::Clipboard);
}

} // namespace clipitto
