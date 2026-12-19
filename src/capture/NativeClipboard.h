#pragma once

#include <QString>
#include <QStringList>

#include <functional>

namespace clipitto::capture {

// The clipboard's text read straight from the OS, bypassing Qt's format conversion.
//
// On Windows, Qt's text reader falls back to the ANSI copy (CF_TEXT) whenever reading the
// Unicode copy fails for a moment, e.g. while a Chromium-based app such as WhatsApp Desktop
// is still serving it. Every character outside the system code page then becomes '?'
// (Hebrew on an English system). This reader takes CF_UNICODETEXT only, and reports Busy
// instead of falling back, so the caller can try again shortly.
struct NativeClipboardRead {
    enum class Status {
        Ok, // text, or a picture (image, imageType), and formats are filled in; both stay
            // empty when a privacy marker is set (the text is read if asked to)
        NoText, // the clipboard holds neither text nor a picture (formats may be filled in)
        Busy, // another program holds the clipboard, or the text isn't ready yet: retry
        Unsupported, // no native reader on this platform: use QClipboard
    };
    Status status = Status::Unsupported;
    QString text;
    // A picture when the copy has no text, read in the same clipboard session as the markers:
    // the "PNG" format (image/png) or the device-independent bitmap as a BMP file (image/bmp).
    QByteArray image;
    QString imageType;
    // Format names, with privacy markers that apply reported under the names
    // ClipFilter::isSensitive() knows (e.g. "ExcludeClipboardContentFromMonitorProcessing").
    QStringList formats;
    bool pictureSkipped = false; // NoText because the copy is a picture and `readPictures` was false
};

// `readMarkedText`: also read the text of a copy marked by a password manager (password
// copies are kept). Pictures with a marker are never read, and nothing of a copy marked
// transient (ClipFilter::isTransient) is.
// `readPictures`: asked only when the copy is a picture. False: it is not copied out of the clipboard (it would be
// dropped); NoText with pictureSkipped. Null: pictures are read.
NativeClipboardRead readNativeClipboard(bool readMarkedText = false, const std::function<bool()>& readPictures = {});

// macOS: a screenshot or photo app may offer the picture itself next to a short-lived file of it; the picture is then
// what is kept, the file being soon gone. Only for one picture file in a temporary or cache folder. Finder adds the
// file's icon to what it copies ("com.apple.icns"), which is not the file's picture: those keep their path.
inline bool isShortLivedPictureCopy(const QStringList& paths, const QStringList& formats, const QString& tempDir,
                                    const QString& home)
{
    if (paths.size() != 1 || formats.contains(QLatin1String("com.apple.icns"))) {
        return false;
    }
    const QString& path = paths.front();
    const QString suffix = path.mid(path.lastIndexOf(QLatin1Char('.')) + 1).toLower();
    static const QStringList pictures{QStringLiteral("png"), QStringLiteral("jpg"),  QStringLiteral("jpeg"),
                                      QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("gif"),
                                      QStringLiteral("bmp"), QStringLiteral("heic"), QStringLiteral("webp")};
    if (!pictures.contains(suffix)) {
        return false;
    }
    for (const char* root : {"/var/folders/", "/private/var/folders/", "/tmp/", "/private/tmp/"}) {
        if (path.startsWith(QLatin1String(root))) {
            return true;
        }
    }
    if (!tempDir.isEmpty() && path.startsWith(tempDir)) {
        return true;
    }
    if (home.isEmpty()) {
        return false;
    }
    if (path.startsWith(home + QLatin1String("/Library/Caches/"))) {
        return true;
    }
    // A sandboxed app's own temporary and cache folders.
    return path.startsWith(home + QLatin1String("/Library/Containers/"))
        && (path.contains(QLatin1String("/Data/tmp/")) || path.contains(QLatin1String("/Data/Library/Caches/")));
}

// A number that changes whenever the clipboard's content does, for platforms that send no
// "changed" event to a background program (macOS: NSPasteboard's changeCount, which the
// backend polls). -1: this platform has an event, nothing to poll.
qint64 clipboardChangeCount();

} // namespace clipitto::capture
