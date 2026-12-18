#include "GameWatcher.h"

#include "GameMode.h"

namespace clipitto {

namespace {

// The poll only moves the tray's "paused" note: whether a copy is kept is asked when it arrives (paused()).
constexpr int kPollMs = 5000;
constexpr int kRetryMs = 5000; // the first wait for zNiM; doubled after each failure, up to kMaxRetryFactor times this
constexpr int kMaxRetryFactor = 8; // 40 s: a PC without zNiM is not woken every few seconds for good
constexpr qsizetype kMaxLineBytes = 64 * 1024; // status lines are under 1 KB

} // namespace

GameWatcher::GameWatcher(std::function<bool()> fullScreen, QString znimServer, QObject* parent)
    : QObject(parent)
    , m_fullScreen(std::move(fullScreen))
    , m_server(std::move(znimServer))
{
    m_poll.setInterval(kPollMs);
    m_retryMs = kRetryMs;
    m_retry.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &GameWatcher::update);
    connect(&m_retry, &QTimer::timeout, this, &GameWatcher::connectToZnim);
    connect(&m_socket, &QLocalSocket::readyRead, this, &GameWatcher::onReadyRead);
    connect(&m_socket, &QLocalSocket::disconnected, this, &GameWatcher::forgetZnim);
    connect(&m_socket, &QLocalSocket::errorOccurred, this, &GameWatcher::forgetZnim);
}

GameWatcher::~GameWatcher()
{
    m_socket.disconnect(this); // closing the socket must not call back into a half-destroyed watcher
}

void GameWatcher::setTimings(int pollMs, int retryMs)
{
    m_poll.setInterval(pollMs);
    m_retryMs = retryMs;
}

void GameWatcher::setEnabled(bool on)
{
    if (on == m_enabled) {
        return;
    }
    m_enabled = on;
    if (on) {
        m_poll.start();
        m_retryFactor = 1;
        connectToZnim();
    } else {
        m_poll.stop();
        m_retry.stop();
        m_socket.abort();
        m_buffer.clear();
        m_game.clear();
    }
    update();
}

bool GameWatcher::paused() const
{
    return gamemode::paused(m_enabled, m_enabled && m_fullScreen && m_fullScreen(), m_game);
}

void GameWatcher::connectToZnim()
{
    if (!m_enabled || m_server.isEmpty() || m_socket.state() != QLocalSocket::UnconnectedState) {
        return;
    }
    m_buffer.clear();
    m_socket.connectToServer(m_server, QIODevice::ReadOnly);
}

void GameWatcher::onReadyRead()
{
    m_retryFactor = 1; // it is there: after it closes, look for it soon again
    m_buffer += m_socket.readAll();
    for (qsizetype end = m_buffer.indexOf('\n'); end >= 0; end = m_buffer.indexOf('\n')) {
        if (const std::optional<QString> game = gamemode::znimGame(m_buffer.left(end))) {
            m_game = *game;
        }
        m_buffer.remove(0, end + 1);
    }
    if (m_buffer.size() > kMaxLineBytes) {
        m_socket.abort(); // not the channel we know
        forgetZnim();
        return;
    }
    update();
}

void GameWatcher::forgetZnim()
{
    m_buffer.clear();
    m_game.clear();
    if (m_enabled && !m_server.isEmpty()) {
        m_retry.start(m_retryMs * m_retryFactor);
        m_retryFactor = qMin(m_retryFactor * 2, kMaxRetryFactor);
    }
    update();
}

void GameWatcher::update()
{
    const bool now = paused();
    if (now != m_reported) {
        m_reported = now;
        emit pausedChanged(now);
    }
}

} // namespace clipitto
