// Portal file picking follows Omacut (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QUrl>

namespace {

struct PortalFilterRule {
    uint type = 0; // 0 = glob, 1 = MIME type
    QString pattern;
};

struct PortalFilter {
    QString name;
    QList<PortalFilterRule> rules;
};

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterRule &rule) {
    arg.beginStructure();
    arg << rule.type << rule.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterRule &rule) {
    arg.beginStructure();
    arg >> rule.type >> rule.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &filter) {
    arg.beginStructure();
    arg << filter.name << filter.rules;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &filter) {
    arg.beginStructure();
    arg >> filter.name >> filter.rules;
    arg.endStructure();
    return arg;
}

void registerPortalMetaTypes() {
    static bool registered = false;
    if (registered)
        return;
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<QList<PortalFilterRule>>();
    qDBusRegisterMetaType<PortalFilter>();
    qDBusRegisterMetaType<QList<PortalFilter>>();
    registered = true;
}

} // namespace

Q_DECLARE_METATYPE(PortalFilterRule)
Q_DECLARE_METATYPE(PortalFilter)

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    registerPortalMetaTypes();
}

void PortalFilePicker::pickImportFiles(const QString &title) {
    openRequest(title, false, true);
}

void PortalFilePicker::pickFolder(const QString &title) {
    openRequest(title, true, false);
}

void PortalFilePicker::disconnectRequest() {
    if (m_requestPath.isEmpty())
        return;
    QDBusConnection::sessionBus().disconnect(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        m_requestPath,
        QStringLiteral("org.freedesktop.portal.Request"),
        QStringLiteral("Response"),
        this,
        SLOT(onPortalResponse(uint, QVariantMap)));
    m_requestPath.clear();
}

void PortalFilePicker::openRequest(const QString &title, bool directory, bool multiple) {
    disconnectRequest();

    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("D-Bus session bus is unavailable."));
        return;
    }

    m_expectingDirectory = directory;
    const QString token = QStringLiteral("folio_%1_%2")
                              .arg(QCoreApplication::applicationPid())
                              .arg(++m_counter);
    QString sender = bus.baseService();
    if (sender.startsWith(':'))
        sender.remove(0, 1);
    sender.replace('.', '_');

    m_requestPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    // Connect before sending OpenFile so a fast portal reply cannot race past us.
    bus.connect(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        m_requestPath,
        QStringLiteral("org.freedesktop.portal.Request"),
        QStringLiteral("Response"),
        this,
        SLOT(onPortalResponse(uint, QVariantMap)));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("directory"), directory);
    options.insert(QStringLiteral("multiple"), multiple);
    if (!directory) {
        const QList<PortalFilter> filters{
            {tr("Documents and images"),
             {{0, QStringLiteral("*.pdf")},
              {0, QStringLiteral("*.PDF")},
              {0, QStringLiteral("*.png")},
              {0, QStringLiteral("*.jpg")},
              {0, QStringLiteral("*.jpeg")},
              {0, QStringLiteral("*.tif")},
              {0, QStringLiteral("*.tiff")}}},
            {tr("All files"), {{0, QStringLiteral("*")}}}
        };
        options.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
    }

    QDBusInterface iface(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.FileChooser"),
        bus);

    QDBusReply<QDBusObjectPath> reply = iface.call(
        QStringLiteral("OpenFile"),
        QString(),
        title,
        options);

    if (!reply.isValid()) {
        disconnectRequest();
        emit failed(tr("Unable to open system file picker: %1").arg(reply.error().message()));
        return;
    }

    const QString actualPath = reply.value().path();
    if (!actualPath.isEmpty() && actualPath != m_requestPath) {
        disconnectRequest();
        m_requestPath = actualPath;
        bus.connect(
            QStringLiteral("org.freedesktop.portal.Desktop"),
            m_requestPath,
            QStringLiteral("org.freedesktop.portal.Request"),
            QStringLiteral("Response"),
            this,
            SLOT(onPortalResponse(uint, QVariantMap)));
    }
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    const bool directory = m_expectingDirectory;
    disconnectRequest();

    if (response != 0) {
        emit cancelled();
        return;
    }

    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    QStringList localPaths;
    for (const QString &uri : uris) {
        const QUrl url(uri);
        if (url.isLocalFile())
            localPaths.append(url.toLocalFile());
        else if (!uri.isEmpty())
            localPaths.append(uri);
    }

    if (localPaths.isEmpty()) {
        emit cancelled();
        return;
    }

    if (directory)
        emit folderPicked(localPaths.first());
    else
        emit filesPicked(localPaths);
}
