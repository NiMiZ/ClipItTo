#include "CopySound.h"

#include <QFile>

#ifndef Q_OS_MACOS
#include <QApplication>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
// WIN32_LEAN_AND_MEAN leaves PlaySound out of windows.h; mmsystem.h needs windows.h first.
#include <mmsystem.h>
#endif

namespace clipitto::ui {

namespace {
const QString kSoundResource = QStringLiteral(":/clipitto/knock.wav");
} // namespace

const QByteArray& copySoundBytes()
{
    static const QByteArray bytes = [] {
        QFile file(kSoundResource);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }();
    return bytes;
}

#ifndef Q_OS_MACOS // CopySound_mac.mm plays it with NSSound
namespace {
#ifndef Q_OS_WIN
const QString kLinuxPlayer = QStringLiteral("paplay");
const QString kLinuxFallbackPlayer = QStringLiteral("canberra-gtk-play");
const QString kLinuxFileName = QStringLiteral("copy-sound.wav");

// The player programs need a file: written once into the cache folder.
QString soundFilePath()
{
    static const QString path = [] {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        const QString file = dir + QLatin1Char('/') + kLinuxFileName;
        if (copySoundBytes().isEmpty() || !QDir().mkpath(dir)) {
            return QString();
        }
        QFile out(file);
        return out.open(QIODevice::WriteOnly) && out.write(copySoundBytes()) == copySoundBytes().size() ? file : QString();
    }();
    return path;
}
#endif
} // namespace

void playCopySound()
{
#ifdef Q_OS_WIN
    // SND_MEMORY with SND_ASYNC needs the buffer alive while it plays: copySoundBytes() lives for the process.
    const QByteArray& bytes = copySoundBytes();
    if (bytes.isEmpty() || !PlaySoundW(reinterpret_cast<LPCWSTR>(bytes.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT)) {
        QApplication::beep();
    }
#else
    const QString file = soundFilePath();
    if (file.isEmpty()
        || !(QProcess::startDetached(kLinuxPlayer, {file}) || QProcess::startDetached(kLinuxFallbackPlayer, {QStringLiteral("-f"), file}))) {
        QApplication::beep();
    }
#endif
}
#endif

} // namespace clipitto::ui
