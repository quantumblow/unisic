#include "KWinWindowList.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryFile>
#include <QTimer>

namespace {

// A script load plus a run plus the JSON round trip. The geometry query budget
// is 2 s; enumeration walks every window, so give it a little more.
constexpr int kQueryTimeoutMs = 3000;

QDBusMessage scriptingCall(const QString &path, const QString &iface, const QString &method)
{
    return QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), path, iface, method);
}

// Same rule as the X11 list: Unisic's own windows are not recording targets, so
// the app that hosts the picker never appears in it.
bool isOwnWindow(const QString &resourceClass)
{
    const QString cls = resourceClass.toLower();
    if (cls.isEmpty())
        return false;
    const QStringList own{
        QCoreApplication::applicationName().toLower(),
        QFileInfo(QCoreApplication::applicationFilePath()).baseName().toLower(),
    };
    return own.contains(cls);
}

} // namespace

KWinWindowList::KWinWindowList(QObject *parent) : QObject(parent) {}

KWinWindowList::~KWinWindowList()
{
    cleanup();
}

bool KWinWindowList::isAvailable()
{
    if (qEnvironmentVariableIsSet("FLATPAK_ID"))
        return false;
    auto *iface = QDBusConnection::sessionBus().interface();
    return iface && iface->isServiceRegistered(QStringLiteral("org.kde.KWin"));
}

void KWinWindowList::query(Callback cb)
{
    if (!cb)
        return;
    if (m_cb) {
        cb({}, QStringLiteral("a window query is already running"));
        return;
    }
    if (!isAvailable()) {
        cb({}, QStringLiteral("KWin is not on the session bus"));
        return;
    }
    m_cb = std::move(cb);

    const qint64 pid = QCoreApplication::applicationPid();
    m_serviceName = QStringLiteral("app.unisic.kwinwindows_%1").arg(pid);
    m_objectPath = QStringLiteral("/kwinwindows");
    m_pluginName = QStringLiteral("unisic-window-list-%1").arg(pid);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerService(m_serviceName)
        || !bus.registerObject(m_objectPath, this, QDBusConnection::ExportAllSlots)) {
        finish({}, QStringLiteral("could not register the reply endpoint on D-Bus"));
        return;
    }

    m_script = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/unisic-windows-XXXXXX.js"),
                                  this);
    if (!m_script->open()) {
        finish({}, QStringLiteral("could not write the KWin helper script"));
        return;
    }
    // stackingOrder is bottom to top, so it is reversed: the picker wants the
    // most recently used window first. A window without a uuid is skipped here
    // rather than sent to createWindowStream to fail.
    const QString js = QStringLiteral(
        "var list = (workspace.stackingOrder || workspace.windowList() || []).slice();\n"
        "list.reverse();\n"
        "var out = [];\n"
        "for (var i = 0; i < list.length; ++i) {\n"
        "    var w = list[i];\n"
        "    if (!w || w.normalWindow === false || w.minimized || w.skipTaskbar)\n"
        "        continue;\n"
        "    if (w.deleted === true)\n"
        "        continue;\n"
        "    var g = w.frameGeometry;\n"
        "    if (!g || g.width <= 0 || g.height <= 0)\n"
        "        continue;\n"
        "    var u = w.uuid ? String(w.uuid) : \"\";\n"
        "    if (!u || u === \"undefined\" || u === \"null\")\n"
        "        continue;\n"
        "    out.push({ uuid: u, caption: String(w.caption || \"\"),\n"
        "               resourceClass: String(w.resourceClass || \"\"),\n"
        "               x: Math.round(g.x), y: Math.round(g.y),\n"
        "               width: Math.round(g.width), height: Math.round(g.height),\n"
        "               active: workspace.activeWindow === w });\n"
        "}\n"
        "callDBus(\"%1\", \"%2\", \"app.unisic.KWinWindowList\", \"report\", JSON.stringify(out));\n")
                           .arg(m_serviceName, m_objectPath);
    m_script->write(js.toUtf8());
    m_script->flush();

    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    m_timeout->setInterval(kQueryTimeoutMs);
    connect(m_timeout, &QTimer::timeout, this, [this] {
        finish({}, QStringLiteral("KWin did not report its windows in time"));
    });
    m_timeout->start();

    QDBusMessage load = scriptingCall(QStringLiteral("/Scripting"),
                                      QStringLiteral("org.kde.kwin.Scripting"),
                                      QStringLiteral("loadScript"));
    load << m_script->fileName() << m_pluginName;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(load, kQueryTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusPendingReply<int> reply = *w;
                if (reply.isError()) {
                    finish({}, QStringLiteral("KWin refused the helper script: %1")
                                   .arg(reply.error().message()));
                    return;
                }
                // Plasma 6 script object path; run() is fire-and-forget, the
                // script's own callDBus is the answer.
                QDBusConnection::sessionBus().asyncCall(
                    scriptingCall(QStringLiteral("/Scripting/Script%1").arg(reply.value()),
                                  QStringLiteral("org.kde.kwin.Script"),
                                  QStringLiteral("run")),
                    kQueryTimeoutMs);
            });
}

void KWinWindowList::report(const QString &json)
{
    if (!m_cb)
        return;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isArray()) {
        finish({}, QStringLiteral("KWin sent an unreadable window list"));
        return;
    }
    QVector<KWinWindowInfo> out;
    const QJsonArray array = doc.array();
    for (const QJsonValue &value : array) {
        const QJsonObject obj = value.toObject();
        KWinWindowInfo info;
        info.uuid = obj.value(QStringLiteral("uuid")).toString();
        info.caption = obj.value(QStringLiteral("caption")).toString();
        info.resourceClass = obj.value(QStringLiteral("resourceClass")).toString();
        info.frameGeometry = QRect(obj.value(QStringLiteral("x")).toInt(),
                                   obj.value(QStringLiteral("y")).toInt(),
                                   obj.value(QStringLiteral("width")).toInt(),
                                   obj.value(QStringLiteral("height")).toInt());
        info.active = obj.value(QStringLiteral("active")).toBool();
        if (info.uuid.isEmpty() || info.frameGeometry.isEmpty())
            continue;
        if (isOwnWindow(info.resourceClass))
            continue;
        out.append(info);
    }
    finish(out, QString());
}

void KWinWindowList::finish(const QVector<KWinWindowInfo> &windows, const QString &error)
{
    Callback cb = std::move(m_cb);
    m_cb = nullptr;
    if (m_timeout)
        m_timeout->stop();
    // Deferred: report() runs inside the D-Bus dispatch for the script's own
    // call, and tearing the exported object down underneath it would drop the
    // reply KWin is still waiting for.
    QMetaObject::invokeMethod(this, [this] {
        if (!m_cb)
            cleanup();
    }, Qt::QueuedConnection);
    if (cb)
        cb(windows, error);
}

void KWinWindowList::cleanup()
{
    if (m_timeout) {
        m_timeout->stop();
        m_timeout->deleteLater();
        m_timeout = nullptr;
    }
    if (!m_pluginName.isEmpty()) {
        QDBusMessage unload = scriptingCall(QStringLiteral("/Scripting"),
                                            QStringLiteral("org.kde.kwin.Scripting"),
                                            QStringLiteral("unloadScript"));
        unload << m_pluginName;
        QDBusConnection::sessionBus().asyncCall(unload, kQueryTimeoutMs);
        m_pluginName.clear();
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!m_objectPath.isEmpty()) {
        bus.unregisterObject(m_objectPath);
        m_objectPath.clear();
    }
    if (!m_serviceName.isEmpty()) {
        bus.unregisterService(m_serviceName);
        m_serviceName.clear();
    }
    if (m_script) {
        m_script->deleteLater();
        m_script = nullptr;
    }
}
