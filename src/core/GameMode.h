#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// "Ignore while gaming": the decision part. The daemon's GameWatcher asks Windows about full-screen programs and zNiM
// about its running game; these functions turn that into "record or not". No OS headers here.
namespace clipitto::gamemode {

// The `game` field of one line of zNiM's status channel (FangDrv/docs/status-channel.md): the lower-case exe name of
// the running game, "" when none (also for an older zNiM that has no such field). nullopt when the line is not a status
// line of version 1: junk, a reply to a command, another version.
std::optional<QString> znimGame(const QByteArray& line);

// Whether ordinary copies are not recorded now: the setting is on, and either source says a game is running.
bool paused(bool enabled, bool fullScreenApp, const QString& znimGameName);

} // namespace clipitto::gamemode
