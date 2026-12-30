#include "LocalClient.h"

#include <QElapsedTimer>
#include <QLocalSocket>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace clipitto::localipc {

Reply call(const QString& serverName, const Request& request, int timeoutMs)
{
#ifdef Q_OS_WIN
    // We were just started by the user (shortcut, Start menu): pass on our right to bring
    // a window to the foreground, so the daemon's popup can take focus.
    if (request.method == QLatin1String("Toggle") || request.method == QLatin1String("Show")) {
        AllowSetForegroundWindow(ASFW_ANY);
    }
#endif
    QLocalSocket socket;
    socket.connectToServer(serverName);
    if (!socket.waitForConnected(timeoutMs)) {
        const auto e = socket.error();
        if (e == QLocalSocket::ServerNotFoundError || e == QLocalSocket::ConnectionRefusedError) {
            return {false, {}, QStringLiteral("the daemon is not running")};
        }
        return {false, {}, socket.errorString()};
    }
    socket.write(encodeRequest(request));
    socket.flush();

    QElapsedTimer timer;
    timer.start();
    QByteArray buffer;
    while (!buffer.contains('\n')) {
        const qint64 remaining = timeoutMs - timer.elapsed();
        if (remaining <= 0 || !socket.waitForReadyRead(int(remaining))) {
            return {false, {}, QStringLiteral("no reply from the daemon (%1)").arg(socket.errorString())};
        }
        buffer += socket.readAll();
    }
    return decodeReply(buffer.left(buffer.indexOf('\n')));
}

} // namespace clipitto::localipc
