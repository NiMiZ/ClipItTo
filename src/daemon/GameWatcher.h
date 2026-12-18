#pragma once

#include <QByteArray>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

namespace clipitto {

// Whether a full-screen Direct3D program is running, from the system (GameWatcher_win.cpp asks
// SHQueryUserNotificationState). Elsewhere there is no check: always false.
bool fullScreenAppRunning();
bool fullScreenCheckSupported();

// Knows whether a game is running, for "ignore while gaming". Two sources, either is enough:
//  - a full-screen program (the probe, asked when a copy arrives and on a light timer for the tray hint);
//  - zNiM's status channel, when zNiM runs: a local socket that says which game it found. Read only; it never writes,
//    never blocks, and reconnects quietly every few seconds while zNiM is not there.
class GameWatcher : public QObject {
    Q_OBJECT

public:
    // `znimServer` empty: no zNiM source.
    GameWatcher(std::function<bool()> fullScreen, QString znimServer, QObject* parent = nullptr);
    ~GameWatcher() override;

    // Off: nothing is asked, connected or timed, and paused() is false.
    void setEnabled(bool on);
    bool enabled() const { return m_enabled; }
    // Asked now (the probe is cheap): true while copies should not be recorded.
    bool paused() const;

    // Shorter delays for tests.
    void setTimings(int pollMs, int retryMs);

signals:
    void pausedChanged(bool paused);

private:
    void connectToZnim();
    void onReadyRead();
    void forgetZnim(); // the connection is gone: its game is gone with it
    void update();     // pausedChanged when the answer changed

    std::function<bool()> m_fullScreen;
    QString m_server;
    QLocalSocket m_socket;
    QByteArray m_buffer;
    QString m_game;
    QTimer m_poll;
    QTimer m_retry;
    int m_retryMs = 0; // the first wait before looking for zNiM again
    int m_retryFactor = 1; // grows while it is not there
    bool m_enabled = false;
    bool m_reported = false;
};

} // namespace clipitto
