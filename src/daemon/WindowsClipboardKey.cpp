#include "WindowsClipboardKey.h"

#include <windows.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace clipitto {

namespace {

constexpr const wchar_t* kDisabledHotkeys = L"DisabledHotkeys";
constexpr const wchar_t* kMarker = L"WinVTurnedOff";

std::wstring wide(const QString& text)
{
    return text.toStdWString();
}

LSTATUS report(LSTATUS status, QString* error)
{
    if (status != ERROR_SUCCESS && error) {
        *error = QStringLiteral("the Windows setting could not be changed (error %1)").arg(status);
    }
    return status;
}

// The letters, empty when the value does not exist; nullopt when it can't be read (then it is not written either).
std::optional<QString> readLetters(const QString& key, LSTATUS* status = nullptr)
{
    DWORD bytes = 0;
    constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
    const std::wstring path = wide(key);
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, path.c_str(), kDisabledHotkeys, flags, nullptr, nullptr, &bytes);
    std::vector<wchar_t> buffer;
    if (result == ERROR_SUCCESS) {
        buffer.resize(bytes / sizeof(wchar_t) + 1);
        bytes = DWORD(buffer.size() * sizeof(wchar_t));
        result = RegGetValueW(HKEY_CURRENT_USER, path.c_str(), kDisabledHotkeys, flags, nullptr, buffer.data(), &bytes);
    }
    if (status) {
        *status = result;
    }
    if (result == ERROR_FILE_NOT_FOUND) {
        return QString();
    }
    return result == ERROR_SUCCESS ? std::optional(QString::fromWCharArray(buffer.data())) : std::nullopt;
}

LSTATUS writeLetters(const QString& key, const QString& letters)
{
    const std::wstring path = wide(key);
    if (letters.isEmpty()) {
        const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, path.c_str(), kDisabledHotkeys);
        return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
    }
    const std::wstring value = wide(letters);
    return RegSetKeyValueW(HKEY_CURRENT_USER, path.c_str(), kDisabledHotkeys, REG_SZ, value.c_str(),
                           DWORD((value.size() + 1) * sizeof(wchar_t)));
}

bool hasMarker(const QString& key)
{
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, wide(key).c_str(), kMarker, RRF_RT_REG_DWORD, nullptr, &value, &bytes) == ERROR_SUCCESS
        && value == 1;
}

} // namespace

WindowsClipboardKey::WindowsClipboardKey(QString explorerKey, QString ownKey)
    : m_explorerKey(std::move(explorerKey))
    , m_ownKey(std::move(ownKey))
{
}

bool WindowsClipboardKey::isOff() const
{
    const auto letters = readLetters(m_explorerKey);
    return letters && letters->contains(QLatin1Char('V'), Qt::CaseInsensitive);
}

bool WindowsClipboardKey::turnOff(QString* error)
{
    LSTATUS status = ERROR_SUCCESS;
    const auto letters = readLetters(m_explorerKey, &status);
    if (!letters) {
        report(status, error);
        return false;
    }
    if (letters->contains(QLatin1Char('V'), Qt::CaseInsensitive)) {
        return true; // by us earlier (marked), or by the user (theirs to undo)
    }
    // The marker first: without it the change could never be undone.
    const DWORD one = 1;
    const std::wstring own = wide(m_ownKey);
    if (report(RegSetKeyValueW(HKEY_CURRENT_USER, own.c_str(), kMarker, REG_DWORD, &one, sizeof(one)), error) != ERROR_SUCCESS) {
        return false;
    }
    if (report(writeLetters(m_explorerKey, *letters + QLatin1Char('V')), error) != ERROR_SUCCESS) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, own.c_str(), kMarker);
        return false;
    }
    return true;
}

bool WindowsClipboardKey::turnBackOn(QString* error)
{
    if (!hasMarker(m_ownKey)) {
        return true;
    }
    LSTATUS status = ERROR_SUCCESS;
    auto letters = readLetters(m_explorerKey, &status);
    if (!letters) {
        report(status, error);
        return false; // the marker stays: tried again at the next start
    }
    if (letters->contains(QLatin1Char('V'), Qt::CaseInsensitive)
        && report(writeLetters(m_explorerKey, letters->remove(QLatin1Char('V'), Qt::CaseInsensitive)), error) != ERROR_SUCCESS) {
        return false;
    }
    return report(RegDeleteKeyValueW(HKEY_CURRENT_USER, wide(m_ownKey).c_str(), kMarker), error) == ERROR_SUCCESS;
}

} // namespace clipitto
