#pragma once

#include "KeyStore.h"

#include <functional>
#include <utility>
#include <vector>

// In-memory stand-in for the system keyring.
class FakeKeyStore : public clipitto::KeyStore {
public:
    bool isAvailable = true;
    bool failWrites = false; // e.g. the keyring refuses or disappears
    bool asks = true; // mayAsk(): false = like Windows' Credential Manager, which never shows a window
    bool loseWrites = false; // reports success but keeps nothing (session-only keyring)
    std::optional<QByteArray> stored;

    bool slow = false; // availableAsync() answers only when the test calls answer()
    int waits = 0; // calls of available() while slow: each would have held up the caller
    std::vector<std::function<void(bool, const QString&)>> waiting;

    void availableAsync(std::function<void(bool, const QString&)> done) override
    {
        if (slow) {
            waiting.push_back(std::move(done));
            return;
        }
        KeyStore::availableAsync(std::move(done));
    }
    void answer()
    {
        for (const auto& done : std::exchange(waiting, {})) {
            done(isAvailable, isAvailable ? QString() : QStringLiteral("no keyring in this test"));
        }
    }

    bool mayAsk() const override { return asks; }
    bool available(QString* why) override
    {
        waits += slow ? 1 : 0;
        if (!isAvailable && why) {
            *why = QStringLiteral("no keyring in this test");
        }
        return isAvailable;
    }
    int reads = 0;
    std::function<void()> duringWrite; // the same for write()
    std::function<void()> duringRead; // what happens while the caller waits (the real one runs the event loop)

    std::optional<QByteArray> read(QString* error) override
    {
        ++reads;
        if (duringRead) {
            duringRead();
        }
        if (!isAvailable) {
            available(error);
            return std::nullopt;
        }
        if (error) {
            error->clear();
        }
        return stored;
    }
    bool write(const QByteArray& key, QString* error) override
    {
        if (duringWrite) {
            duringWrite();
        }
        if (!isAvailable) {
            return available(error);
        }
        if (failWrites) {
            if (error) {
                *error = QStringLiteral("keyring refused");
            }
            return false;
        }
        if (!loseWrites) {
            stored = key;
        }
        return true;
    }
    bool remove(QString*) override
    {
        stored.reset();
        return true;
    }
};
