#include "GameMode.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace clipitto::gamemode {

std::optional<QString> znimGame(const QByteArray& line)
{
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject object = doc.object();
    // A reply line has "reply" and no "v"; only status lines of version 1 count.
    if (object.contains(QLatin1String("reply")) || object.value(QLatin1String("v")).toInt() != 1) {
        return std::nullopt;
    }
    return object.value(QLatin1String("game")).toString();
}

bool paused(bool enabled, bool fullScreenApp, const QString& znimGameName)
{
    return enabled && (fullScreenApp || !znimGameName.isEmpty());
}

} // namespace clipitto::gamemode
