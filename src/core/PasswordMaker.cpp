#include "PasswordMaker.h"

#include <QRandomGenerator>

#include <algorithm>
#include <vector>

namespace clipitto::passwordmaker {

QString make(const Options& options)
{
    std::vector<QString> kinds{QStringLiteral("abcdefghijklmnopqrstuvwxyz"), QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ")};
    if (options.digits) {
        kinds.push_back(QStringLiteral("0123456789"));
    }
    if (options.symbols) {
        kinds.push_back(QStringLiteral("!#$%&*+-=?@_")); // the ones that sites and command lines rarely refuse
    }
    QString all;
    for (QString& kind : kinds) {
        if (!options.lookAlikes) {
            kind.removeIf([](QChar c) { return QStringLiteral("Il1O0").contains(c); });
        }
        all += kind;
    }
    QString password(std::clamp(options.length, kMinLength, kMaxLength), Qt::Uninitialized);
    const auto hasKind = [&password](const QString& kind) {
        return std::any_of(password.cbegin(), password.cend(), [&kind](QChar c) { return kind.contains(c); });
    };
    // Drawn again as a whole until every kind is in it: putting one in by force would make some passwords likelier.
    do {
        std::generate(password.begin(), password.end(),
                      [&all] { return all.at(QRandomGenerator::system()->bounded(int(all.size()))); });
    } while (!std::all_of(kinds.cbegin(), kinds.cend(), hasKind));
    return password;
}

} // namespace clipitto::passwordmaker
