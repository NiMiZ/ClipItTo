#pragma once

#include <QCoreApplication>
#include <QString>
#include <QVariant>

namespace clipitto {

// The commit a local or test build was made from (cmake/BuildId.cmake), kept on the application object by the daemon's
// main(); empty for a release. Only shown: the update check compares applicationVersion() alone.
inline constexpr char kBuildIdProperty[] = "clipittoBuildId";

// "0.19.0", or "0.19.0 (build 1a2b3c4)" for a build that is not a release.
inline QString versionText()
{
    const QString version = QCoreApplication::applicationVersion();
    const QCoreApplication* app = QCoreApplication::instance();
    const QString build = app ? app->property(kBuildIdProperty).toString() : QString();
    return build.isEmpty() ? version : QStringLiteral("%1 (build %2)").arg(version, build);
}

} // namespace clipitto
