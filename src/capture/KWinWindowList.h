#pragma once
#include <QObject>
#include <QRect>
#include <QString>
#include <QVector>
#include <functional>

class QTemporaryFile;
class QTimer;

// One recordable window as KWin reports it. Geometry is GLOBAL LOGICAL pixels,
// KWin's own space (the one QScreen::geometry uses).
struct KWinWindowInfo {
    QString uuid;          // Plasma 6 window uuid: what createWindowStream takes
    QString caption;       // title as the compositor knows it
    QString resourceClass; // application class
    QRect frameGeometry;   // global logical px, decorations included
    bool active = false;
};

// Enumerates the windows KWin will let an app stream by uuid.
//
// Wayland tells a client nothing about other windows, so the sanctioned source
// is KWin's own scripting API - the same mechanism capture/KWinWindowGeometry
// uses for the active window's rectangle: load a throwaway script, let it
// callDBus its answer back, unload it. The reply lands on a per-process bus
// name so a dev build and the installed app can query at the same time.
//
// Windows without a uuid are skipped: createWindowStream needs one, and a
// Plasma 5 internal id would only fail later with a less useful error.
class KWinWindowList : public QObject
{
    Q_OBJECT
    // Pins the D-Bus interface the KWin script calls into; without it Qt
    // derives the name from the class AND the application name, and the name
    // the script hardcodes is wrong in half the builds.
    Q_CLASSINFO("D-Bus Interface", "app.unisic.KWinWindowList")
public:
    using Callback = std::function<void(const QVector<KWinWindowInfo> &windows,
                                        const QString &error)>;

    explicit KWinWindowList(QObject *parent = nullptr);
    ~KWinWindowList() override;

    // org.kde.KWin on the session bus (and not inside a Flatpak, where the
    // compositor's bus name is unreachable).
    static bool isAvailable();

    // One query at a time: a second call while one is in flight fails fast
    // instead of loading two scripts under the same plugin name.
    void query(Callback cb);

public slots:
    // What the KWin script calls back into, on the interface fixed above.
    void report(const QString &json);

private:
    void finish(const QVector<KWinWindowInfo> &windows, const QString &error);
    void cleanup();

    Callback m_cb;
    QTemporaryFile *m_script = nullptr;
    QTimer *m_timeout = nullptr;
    QString m_pluginName;
    QString m_serviceName;
    QString m_objectPath;
};
