#include "DbusControlChannel.h"

#include "ControlAdaptor.h"
#include "ClipFilter.h"
#include "DbusNames.h"
#include "Previews.h"

#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDebug>
#include <QLoggingCategory>

namespace clipitto::ipc {

Q_LOGGING_CATEGORY(lcIpcFiles, "clipitto.ipc.files")

DbusControlChannel::DbusControlChannel(QDBusConnection bus, QObject* parent)
    : ControlChannel(parent)
    , m_bus(std::move(bus))
{
    new ControlAdaptor(this); // owned by this
    connect(this, &ControlChannel::visibilityChanged, this, &DbusControlChannel::VisibilityChanged);
}

DbusControlChannel::~DbusControlChannel()
{
    if (m_registered) {
        m_bus.unregisterService(QString::fromLatin1(kServiceName));
        m_bus.unregisterObject(QString::fromLatin1(kObjectPath));
    }
}

ControlChannel::StartResult DbusControlChannel::start(QString* error)
{
    const auto fail = [&](StartResult result, const QString& message) {
        if (error) {
            *error = message;
        }
        return result;
    };

    if (!m_bus.isConnected()) {
        return fail(StartResult::Failed, QStringLiteral("not connected to the session bus: %1")
                                             .arg(m_bus.lastError().message()));
    }
    if (!m_bus.registerObject(QString::fromLatin1(kObjectPath), this)) {
        return fail(StartResult::Failed, QStringLiteral("cannot export %1").arg(QLatin1String(kObjectPath)));
    }

    const auto reply = m_bus.interface()->registerService(QString::fromLatin1(kServiceName),
                                                          QDBusConnectionInterface::DontQueueService,
                                                          QDBusConnectionInterface::DontAllowReplacement);
    if (!reply.isValid()) {
        m_bus.unregisterObject(QString::fromLatin1(kObjectPath));
        return fail(StartResult::Failed, reply.error().message());
    }
    if (reply.value() != QDBusConnectionInterface::ServiceRegistered) {
        m_bus.unregisterObject(QString::fromLatin1(kObjectPath));
        return fail(StartResult::AlreadyRunning,
                    QStringLiteral("%1 is already owned by another process").arg(QLatin1String(kServiceName)));
    }
    m_registered = true;
    return StartResult::Ok;
}

void DbusControlChannel::Toggle(const QString& activationToken)
{
    emit toggleRequested(activationToken);
}

void DbusControlChannel::Show(const QString& activationToken)
{
    emit showRequested(activationToken);
}

void DbusControlChannel::Hide()
{
    emit hideRequested();
}

bool DbusControlChannel::calledFromShell(const char* method)
{
    if (!calledFromDBus()) {
        return true; // in-process (tests)
    }
    const QString sender = message().service();
    const QString shell = m_bus.interface()->serviceOwner(QStringLiteral("org.gnome.Shell")).value();
    if (shell.isEmpty() || sender != shell) {
        qWarning().noquote() << method << "refused: the caller" << sender << "is not GNOME Shell";
        return false;
    }
    return true;
}

void DbusControlChannel::IngestImage(const QByteArray& data, const QString& mimeType, const QStringList& mimeTypes)
{
    if (calledFromShell("IngestImage")) {
        emit ingestImageRequested(data, mimeType, mimeTypes);
    }
}

// The program a copy came from decides what the user's rules do with it: only the shell extension may name it.
QStringList DbusControlChannel::trustedTypes(const QStringList& mimeTypes)
{
    const bool named = !ClipFilter::sourceApp(mimeTypes).isEmpty();
    return named && !calledFromShell("the source app of a copy") ? ClipFilter::withoutSource(mimeTypes) : mimeTypes;
}

void DbusControlChannel::Ingest(const QString& text, const QStringList& mimeTypes)
{
    // A marked copy becomes a password copy, named after its source app: only the shell
    // extension may hand those in, so other programs can't plant "passwords".
    if (ClipFilter::isSensitive(mimeTypes) && !calledFromShell("Ingest of a marked copy")) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("marked copies are accepted from GNOME Shell only"));
        return;
    }
    if (preview::hasFilesMimeType(mimeTypes)) {
        // Files copied in Nautilus: the extension sends the clipboard's file list as it is, with a pseudo MIME type
        // naming the format; the paths are read (and refused when anything is odd) here, where they can be tested.
        if (!calledFromShell("Ingest of a file list")) {
            sendErrorReply(QDBusError::AccessDenied, QStringLiteral("file lists are accepted from GNOME Shell only"));
            return;
        }
        const QString paths = preview::copiedFilesText(text);
        if (paths.isEmpty()) {
            qCDebug(lcIpcFiles) << "copied files refused (not a plain list of local files, or too many)"; // no paths
            return;
        }
        emit ingestRequested(paths, preview::withoutFilesMimeType(mimeTypes));
        return;
    }
    emit ingestRequested(text, trustedTypes(mimeTypes));
}

void DbusControlChannel::IngestRich(const QString& text, const QString& html, const QStringList& mimeTypes)
{
    if (ClipFilter::isSensitive(mimeTypes)) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("a marked copy never carries a formatted version"));
        return;
    }
    emit ingestRequested(text, trustedTypes(mimeTypes), html);
}

bool DbusControlChannel::WantsPasswords()
{
    return passwordsWanted();
}

void DbusControlChannel::ReloadConfig()
{
    emit reloadRequested();
}

void DbusControlChannel::LockPasswords()
{
    emit lockPasswordsRequested();
}

void DbusControlChannel::SyncNow()
{
    emit syncRequested();
}

void DbusControlChannel::Panic()
{
    emit panicRequested();
}

void DbusControlChannel::ReceiveFromPhone()
{
    emit phoneRequested();
}

void DbusControlChannel::TranslateSelection()
{
    emit translateSelectionRequested();
}

void DbusControlChannel::TranslateText(const QString& text)
{
    emit translateTextRequested(text);
}

void DbusControlChannel::Quit()
{
    emit quitRequested();
}

QVariantMap DbusControlChannel::Status()
{
    return status();
}

QVariantMap DbusControlChannel::Assistant(const QString& command, const QStringList& args)
{
    return assistant(command, args);
}

QVariantMap DbusControlChannel::SelfTest()
{
    if (!calledFromDBus()) {
        return {{QStringLiteral("error"), QStringLiteral("must be called over D-Bus")}};
    }
    setDelayedReply(true);
    const QDBusMessage request = message();
    const QDBusConnection bus = connection();
    runSelfTest([request, bus](const QVariantMap& result) {
        QDBusMessage reply = request.createReply(QVariant(result));
        bus.send(reply);
    });
    return {};
}

} // namespace clipitto::ipc
