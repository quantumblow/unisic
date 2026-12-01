#include "GifRecorder.h"
#include "ClickCapture.h"
#include "KeyCapture.h"
#include "InputPermission.h"
#include <QPainter>
#include <ctime>
#include "Settings.h"
#include "MatroskaRawStream.h"
#include "RecordingArgs.h"
#include "StreamGeometry.h"
#include "VideoQuality.h"
#include "capture/ScreenCastSession.h"
#include <QGuiApplication>
#include "record/IScreenGrabber.h"
#include "record/PipeWireGrabber.h"
#include "SaveJob.h"
#include "media/FfmpegUtil.h"
#include "record/X11ShmGrabber.h"
#include "record/X11WindowGrabber.h"
#include "record/WindowsWindowGrabber.h"
#include "capture/X11WindowList.h"
#include "capture/WindowsWindowList.h"
#include "record/PwDump.h"
#include "capture/KWinScreencasting.h"
#include <QCursor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QStandardPaths>
#include <QSettings>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QUuid>
#include <QScreen>
#include <QSet>
#include <QDebug>
#include <QMutex>
#include <QHash>
#include <QtConcurrent>
#include <climits>
#include <csignal>
#include <cstring>
#include <memory>
#include <unistd.h>
#include <sys/stat.h>

// ffmpeg probing/filters/teardown live in unisic-kit's FfmpegUtil (shared
// with Unisic Studio): encoders/encoderUsable, gifPaletteGenFilter/
// gifPaletteUseFilter, hardwareEncoderAvailable/hardwareEncoderWorks and the
// non-blocking stopProcess escalation.

// State shared by the conversion worker (which fills it) and the diagnostics
// that read it. The cache is per resolution + candidate set: one session pays
// for the measurement once, and later short clips reuse the answer.
static QMutex g_encoderProbeMutex;
static QHash<QString, QString> g_encoderProbeCache;
static QString g_measuredVideoEncoder;

// The encoder "auto" resolves to now: the last measured winner when there is
// one, else the order it will try (hardware that really encodes, then
// software). The conversion itself times the candidates on the real
// intermediate (fastestVideoEncoder) and may keep software instead; this is
// what the F8 line and the Developer button report. An explicit choice is
// honoured as-is - including software.
QString GifRecorder::resolvedVideoEncoder() const
{
    const QString choice = m_settings->videoEncoder();
    if (choice != QLatin1String("auto"))
        return choice;
    {
        QMutexLocker lock(&g_encoderProbeMutex);
        if (!g_measuredVideoEncoder.isEmpty())
            return g_measuredVideoEncoder;
    }
    const bool hevc = m_settings->videoCodec() == QLatin1String("hevc");
    const QStringList order = hevc
        ? QStringList{QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
                      QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf"),
                      QStringLiteral("hevc-vaapi")}
        : QStringList{QStringLiteral("nvenc"), QStringLiteral("qsv"),
                      QStringLiteral("amf"), QStringLiteral("mf"),
                      QStringLiteral("vaapi")};
    for (const QString &id : order) {
        if (FfmpegUtil::hardwareEncoderWorks(id))
            return id;
    }
    return QStringLiteral("software");
}

GifRecorder::GifRecorder(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    m_sampler.setTimerType(Qt::PreciseTimer);
    connect(&m_sampler, &QTimer::timeout, this, &GifRecorder::sampleFrame);
    m_maxTimer.setSingleShot(true);
    connect(&m_maxTimer, &QTimer::timeout, this, &GifRecorder::stop);
    // 1 s - the elapsed clock displays whole seconds (sidebar pill, REC
    // badge), so ticking 4x/s only woke the GUI thread three extra times per
    // second for identical text, recording-long, even with the window hidden.
    m_elapsedTick.setInterval(1000);
    m_elapsedTick.setTimerType(Qt::CoarseTimer);
    connect(&m_elapsedTick, &QTimer::timeout, this, &GifRecorder::elapsedChanged);
    m_stopWatchdog.setInterval(5000);
    m_stopWatchdog.setTimerType(Qt::CoarseTimer);
    connect(&m_stopWatchdog, &QTimer::timeout, this, &GifRecorder::stopWatchdogTick);
    // START-side watchdog: a source that never delivers a frame left the UI
    // saying "Recording" while nothing was being written - the user found out
    // when they pressed Stop and got an empty file, or never found out. 3 s is
    // generous for a stream that was just armed (the portal dialog happens
    // BEFORE this point, during the hold), and short enough to say so while the
    // user is still watching the screen.
    m_firstFrameTimer.setSingleShot(true);
    m_firstFrameTimer.setInterval(3000);
    m_firstFrameTimer.setTimerType(Qt::CoarseTimer);
    connect(&m_firstFrameTimer, &QTimer::timeout, this, [this] {
        if (m_state != Recording)
            return;
        qWarning() << "GifRecorder: no frame arrived within 3 s of starting the encoder";
        fail(tr("The capture produced no frames - nothing was recorded. Check that the source "
                "is still visible and try again."));
    });
}

GifRecorder::~GifRecorder()
{
    abort();
}

static QString restoreTokenKey(GifRecorder::SourceType source, QScreen *screen)
{
    if (source == RecordSource::Window)
        return QStringLiteral("record/portalRestoreTokenWindow");
    // Per-monitor tokens. A restore token silently replays the monitor it was
    // created with, so reusing one recorded on another screen streams the WRONG
    // monitor (the dual-monitor bug) - and for a region the crop then lands
    // elsewhere. The screen name alone is not enough for a full-screen token: a
    // token also remembers the SIZE it was created with, so a resolution change
    // would replay the old geometry. The size is part of the key, which orphans
    // the stale token instead of validating it.
    if (source == RecordSource::Screen && screen && !screen->name().isEmpty()) {
        const QSize logical = screen->geometry().size();
        return QStringLiteral("record/portalRestoreTokenScreen@") + screen->name()
               + QStringLiteral("@%1x%2").arg(logical.width()).arg(logical.height());
    }
    if (source == RecordSource::Region && screen && !screen->name().isEmpty())
        return QStringLiteral("record/portalRestoreTokenMonitor@") + screen->name();
    return source == RecordSource::Screen ? QStringLiteral("record/portalRestoreTokenScreen")
                                          : QStringLiteral("record/portalRestoreTokenMonitor");
}

int GifRecorder::elapsedSeconds() const
{
    if (!m_elapsed.isValid())
        return 0;
    // The readout shows RECORDED time, not wall-clock: it freezes at the moment
    // of a pause and excludes every completed pause, matching the final file
    // (which has the paused spans excised).
    const qint64 base = m_paused ? m_pauseStartMs : m_elapsed.elapsed();
    return int(qMax<qint64>(0, base - m_pausedTotalMs) / 1000);
}

void GifRecorder::togglePause()
{
    if (m_paused) {
        if (m_state != Recording)
            return;
        const qint64 now = m_elapsed.elapsed();
        m_pauseIntervals.append({m_pauseStartMs, now});
        m_pausedTotalMs += now - m_pauseStartMs;
        m_paused = false;
        m_elapsedTick.start();
        if (m_maxRemainingMs > 0) {
            m_maxTimer.start(int(m_maxRemainingMs));
            m_maxRemainingMs = 0;
        }
        emit pausedChanged();
        emit elapsedChanged();
    } else {
        if (!canPause())
            return;
        m_paused = true;
        m_pauseStartMs = m_elapsed.elapsed();
        // Freeze the recorded-time readout and hold the max-duration budget so a
        // long pause can't trip the auto-stop.
        m_elapsedTick.stop();
        if (m_maxTimer.isActive()) {
            // remainingTime() truncates to int ms and reads 0 for an overdue-but-
            // undispatched timer; clamp so resume still re-arms (and immediately
            // trips the already-exhausted budget) instead of losing the auto-stop.
            m_maxRemainingMs = qMax(1, m_maxTimer.remainingTime());
            m_maxTimer.stop();
        }
        emit pausedChanged();
        emit elapsedChanged();
    }
}

void GifRecorder::start(Output output, const RecordingTarget &target, bool holdForCommit,
                        qreal streamScale)
{
    if (m_state != Idle)
        return;
    // Sweep temp intermediates orphaned by a crash/SIGKILL (multi-GB each in
    // ~/.cache/unisic) once, here rather than in the constructor: one-shot CLI
    // invocations (--export-settings etc.) construct a recorder but never
    // record, and sweeping there would unlink the *live* temp of a concurrent
    // recording instance that shares the cache dir.
    if (!m_orphansSwept) {
        m_orphansSwept = true;
        QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
        const QStringList stale = cache.entryList({QStringLiteral("unisic-rec-*")}, QDir::Files);
        for (const QString &f : stale)
            cache.remove(f);
        // A FIFO is not QDir::Files - the audio pipe orphaned by a hard crash
        // needs QDir::System to match; replay snapshot dirs are directories.
        const QStringList staleFifos = cache.entryList({QStringLiteral("unisic-audio-*.fifo")},
                                                       QDir::System);
        for (const QString &f : staleFifos)
            cache.remove(f);
        const QStringList staleSaves = cache.entryList({QStringLiteral("unisic-replay-save-*")},
                                                       QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &d : staleSaves)
            QDir(cache.filePath(d)).removeRecursively();
    }
    // Warm the ffmpeg encoder probe off the GUI thread while the portal
    // dialog / stream negotiation runs - without this the first beginEncoding
    // blocks the UI for up to 5 s on the synchronous "ffmpeg -encoders"
    // round-trip. Keep the watcher so beginEncoding can gate on it (a portal
    // restore token can beat the warm-up) instead of touching the blocking
    // magic-static on the GUI thread. One-shot CLI invocations never reach
    // start(), so the global pool never holds process exit for the probe.
    // With fast save the live encoder must be resolved BEFORE beginEncoding, and
    // resolving probes each candidate with a real encode. Warm those probes here,
    // off the GUI thread (beginEncoding waits on this watcher); re-run it when
    // live mode is on because the setting can be flipped between recordings and
    // the probes are cached, so after the first one it is nearly free.
    const bool warmLive = m_settings->liveEncode() && output == Mp4;
    if (!m_probeWarmed || warmLive) {
        m_probeWarmed = true;
        QStringList works;
        if (warmLive) {
            works = m_settings->videoCodec() == QLatin1String("hevc")
                        ? QStringList{QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
                                      QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf")}
                        : QStringList{QStringLiteral("nvenc"), QStringLiteral("qsv"),
                                      QStringLiteral("amf"), QStringLiteral("mf")};
        }
        m_probeWatcher.setFuture(QtConcurrent::run([works] {
            (void)FfmpegUtil::encoders();
            (void)FfmpegUtil::supportsShortestBufDuration();
            (void)FfmpegUtil::supportsInputThreadQueueSize();
            for (const QString &id : works)
                (void)FfmpegUtil::hardwareEncoderWorks(id);
        }));
    }
    m_state = Starting;
    m_holdForCommit = holdForCommit;
    m_armed = false;
    m_committed = false;
    m_heldStreamSize = QSize();
    m_output = output;
    m_source = target.source;
    m_crop = target.isRegion() ? target.region : QRect();
    m_streamScale = streamScale;
    m_encodeCrop = {};
    m_encodeSize = {};
    m_targetScreen = target.screen;
    m_windowId = target.windowId;
    m_windowLabel = target.windowLabel;
    m_lastFrame.clear();
    m_lastSampledSeq = 0;
    m_monitorRetryDone = false;
    m_nativeStream = false;
    m_screenTokenVerified = false;

    // Every grabber is compiled in; which one runs is a per-SESSION choice, not
    // a build one. Windows: a single window is grabbed through Windows Graphics
    // Capture (title bar included, other windows excluded); a monitor is grabbed
    // with DXGI (X11ShmGrabber_win.cpp). X11: a monitor with XShm, a single
    // window through XComposite (its top-level frame, title bar included).
    if (m_source == RecordSource::Window && !m_windowId.isEmpty()
        && WindowsWindowGrabber::isAvailable()) {
        openWindowsWindowSession();
        return;
    }
    if (m_source == RecordSource::Window && !m_windowId.isEmpty()
        && X11WindowGrabber::isAvailable()) {
        openX11WindowSession();
        return;
    }
    if (m_source != RecordSource::Window && X11ShmGrabber::isAvailable()) {
        openX11Session();
        return;
    }
    openPortalSession();
}

// CLOCK_MONOTONIC now, in ns - the one clock shared by PipeWire frame pts,
// CursorSample::tMonoNs and libinput's click timestamps.
static qint64 monoNowNs()
{
    struct timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return qint64(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

// The last non-empty line ffmpeg wrote, trimmed and capped. The toast is the
// only place a release-build user can see WHY the encoder died (the full output
// only reaches the log), and "code -22" alone cost this project a debugging
// round trip: the stderr line named the option and the fix.
static QString lastFfmpegLine(const QByteArray &out)
{
    const QList<QByteArray> lines = out.split('\n');
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QByteArray line = it->trimmed();
        if (line.isEmpty())
            continue;
        const QString text = QString::fromUtf8(line);
        return text.size() > 300 ? text.left(300) + QStringLiteral("...") : text;
    }
    return {};
}

QByteArray GifRecorder::compositeCursorOverlay(const QByteArray &encoded, qint64 nowNs)
{
    const bool wantCursor = m_cursorOverlayActive && m_cursorOverlay.hasContent(nowNs);
    const bool wantKeys = m_keystrokeOverlayActive && m_keystrokes.hasContent(nowNs);
    if (encoded.isEmpty() || (!wantCursor && !wantKeys))
        return encoded;

    // The frames are kept in the stream's native byte order (see
    // PipeWireGrabber::pixelFormat) - wrap them in the QImage format whose
    // in-memory bytes match, so nothing has to be swizzled per frame.
    const QString pf = m_grabber ? m_grabber->pixelFormat() : QString();
    QImage::Format fmt;
    if (pf == QLatin1String("bgra"))      fmt = QImage::Format_ARGB32;
    else if (pf == QLatin1String("bgr0")) fmt = QImage::Format_RGB32;
    else if (pf == QLatin1String("rgba")) fmt = QImage::Format_RGBA8888;
    else if (pf == QLatin1String("rgb0")) fmt = QImage::Format_RGBX8888;
    else return encoded;   // unknown order: ship the frame rather than corrupt it

    const qsizetype need = qsizetype(m_encodeSize.width()) * m_encodeSize.height() * 4;
    if (encoded.size() != need)
        return encoded;

    // Composite into a REUSED scratch buffer: resize only when the geometry
    // changes, so a 4K recording does not realloc ~33 MB every sample.
    if (m_overlayFrame.size() != need)
        m_overlayFrame.resize(need);
    memcpy(m_overlayFrame.data(), encoded.constData(), size_t(need));

    QImage img(reinterpret_cast<uchar *>(m_overlayFrame.data()),
               m_encodeSize.width(), m_encodeSize.height(),
               m_encodeSize.width() * 4, fmt);
    QPainter p(&img);
    if (wantCursor)
        m_cursorOverlay.paint(p, nowNs);
    if (wantKeys)
        m_keystrokes.paint(p, nowNs);
    p.end();
    return m_overlayFrame;
}

void GifRecorder::startClickCapture()
{
    if (!m_settings->cursorClickRipple() || m_clicks)
        return;
    // Reading global pointer buttons needs access to /dev/input, i.e. the
    // `input` group. Most desktop users are NOT in it, so this has to be a
    // graceful degrade to halo-only, never an error: the ripple is a garnish,
    // the recording is the point.
    if (InputPermission::probe() != InputPermission::Available)
        return;
    m_clicks = new ClickCapture(this);
    connect(m_clicks, &ClickCapture::buttonEvent, this,
            [this](qint64 tUsec, int button, bool pressed) {
                Q_UNUSED(button)
                if (!pressed || m_paused)
                    return;
                // libinput reports microseconds; everything else here is ns.
                m_cursorOverlay.addClick(tUsec * 1000LL);
            });
    m_clicks->start();
}

void GifRecorder::stopClickCapture()
{
    if (!m_clicks)
        return;
    m_clicks->stop();
    m_clicks->deleteLater();
    m_clicks = nullptr;
}

void GifRecorder::startKeyCapture()
{
    if (!m_settings->recordKeystrokes() || m_keys)
        return;
    // Same access story as clicks: /dev/input needs the `input` group, and
    // most desktop users are not in it - degrade to no badge, never an error.
    if (InputPermission::probe() != InputPermission::Available)
        return;
    m_keystrokes.reset();
    if (m_keystrokeTheme) {
        KeystrokeOverlayPainter::Style st = m_keystrokes.style();
        const QPair<QColor, QColor> colors = m_keystrokeTheme();
        if (colors.first.isValid())
            st.badgeBg = colors.first;
        if (colors.second.isValid())
            st.badgeText = colors.second;
        m_keystrokes.setStyle(st);
    }
    m_keys = new KeyCapture(this);
    connect(m_keys, &KeyCapture::keyEvent, this,
            [this](qint64 tUsec, quint32 code, bool pressed) {
                // Paused spans are excised later - a badge armed during one
                // would pop in fully faded mid-recording. Releases still pass
                // so a modifier held across the pause can't stick on the badge.
                if (m_paused && pressed)
                    return;
                // libinput reports microseconds; everything else here is ns.
                m_keystrokes.keyEvent(code, pressed, tUsec * 1000LL);
            });
    m_keys->start();
    m_keystrokeOverlayActive = true;
}

void GifRecorder::stopKeyCapture()
{
    m_keystrokeOverlayActive = false;
    if (!m_keys)
        return;
    m_keys->stop();
    m_keys->deleteLater();
    m_keys = nullptr;
}

// The one cursor-mode wish, shared verbatim by the portal's cursor_mode and
// KWin's zkde_screencast pointer enum (same wire values). Highlighting the
// pointer means asking for Metadata, which STOPS the compositor drawing the
// pointer into the stream - from then on m_cursorOverlay is the only thing
// that draws it. Metadata is optional in the portal spec and an unsupported
// mode fails SelectSources outright, so a portal without it silently degrades
// to the plain embedded cursor rather than killing the recording (KWin's own
// protocol always understands Metadata - the probe only gates the portal).
uint GifRecorder::resolveCursorMode()
{
    m_cursorOverlayActive = false;
    uint cursorMode = m_settings->includeCursor()
                          ? uint(ScreenCastSession::CursorMode::Embedded)
                          : uint(ScreenCastSession::CursorMode::Hidden);
    if (m_settings->includeCursor() && m_settings->cursorHighlight()) {
        if (m_nativeStream
            || (ScreenCastSession::availableCursorModes()
                & uint(ScreenCastSession::CursorMode::Metadata))) {
            cursorMode = uint(ScreenCastSession::CursorMode::Metadata);
            m_cursorOverlayActive = true;
        } else {
            qWarning() << "GifRecorder: portal has no metadata cursor mode,"
                          " recording with the plain embedded cursor";
        }
    }

    // The overlay draws the system cursor 1:1 with a halo and click ripples.
    // Pointer size / custom images / glide are deliberately NOT here - that
    // styling is Unisic Studio's job; a recorder keeps the pointer true to the
    // desktop. The pointer is smoothed only to kill the raw metadata jitter,
    // using CursorSmoother's default (Studio-tuned) parameters.
    CursorOverlayPainter::Style style;
    style.highlight = m_settings->cursorHighlightHalo();
    style.highlightColor = QColor(m_settings->cursorHighlightColor());
    style.ripple = m_settings->cursorClickRipple();
    m_cursorOverlay.setStyle(style);
    m_cursorOverlay.reset();
    m_cursorSmoother = CursorSmoother();
    return cursorMode;
}

// KWin-native screencast: the app names the source, KWin answers with a
// PipeWire node id on the DEFAULT session daemon - no share dialog, no restore
// token. Returns false when the interface is unavailable at RUNTIME (not KWin,
// or the installed desktop file lacks
// X-KDE-Wayland-Interfaces=zkde_screencast_unstable_v1) - the caller then opens
// the portal. A stream-level failure AFTER a successful request also retries
// via the portal once, mirroring KWinScreenShot2's auth fallback for
// screenshots.
bool GifRecorder::tryOpenKWinStream()
{
    if (!m_kwinCast)
        m_kwinCast = new KWinScreencasting(this);
    if (!m_kwinCast->isAvailable())
        return false;
    if (m_source == RecordSource::Region && !m_kwinCast->regionStreamsSupported())
        return false; // pre-Plasma-6 protocol: portal + ffmpeg crop still works

    m_nativeStream = true;
    const auto mode = KWinScreencasting::CursorMode(resolveCursorMode());

    KWinScreencastStream *stream = nullptr;
    if (m_source == RecordSource::Region && m_targetScreen) {
        // The overlay's crop is PHYSICAL pixels local to its screen; the
        // protocol wants GLOBAL logical coordinates. toAlignedRect rounds
        // OUTWARD so a fractional-scale edge can never shave the selection.
        // Scaling must be the REAL output scale for native pixels: the
        // screen's DPR is 2 on a 1.5x output and recorded 459x191 logical as
        // 918x382 instead of 688x286.
        const qreal dpr = m_targetScreen->devicePixelRatio();
        const QRectF logical(m_targetScreen->geometry().x() + m_crop.x() / dpr,
                             m_targetScreen->geometry().y() + m_crop.y() / dpr,
                             m_crop.width() / dpr, m_crop.height() / dpr);
        stream = m_kwinCast->createRegionStream(logical.toAlignedRect(),
                                                m_streamScale > 0 ? m_streamScale : dpr, mode);
    } else if (m_source == RecordSource::Window) {
        // A window the user picked from OUR list: name it directly, so there is
        // no compositor picker in between. An empty id keeps the interactive
        // pick (the "Choose window..." entry), which is the only path on a
        // desktop that does not let the app enumerate windows.
        if (!m_windowId.isEmpty())
            stream = m_kwinCast->createWindowStream(m_windowId, mode);
        else {
            openKWinWindowStream(mode);
            return true;
        }
    } else {
        // Full screen: the explicit target, else the monitor under the
        // cursor - with one monitor that is simply the only one, with more it
        // records where the user is working, no dialog either way.
        QScreen *screen = m_targetScreen ? m_targetScreen.data()
                                         : QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        stream = m_kwinCast->createOutputStream(screen, mode);
    }
    if (!stream) {
        m_nativeStream = false;
        return false; // let the portal handle it
    }
    adoptKWinStream(stream);
    return true;
}

// Wire the created/failed/closed answers of a requested native stream.
void GifRecorder::adoptKWinStream(KWinScreencastStream *stream)
{
    m_kwinStream = stream;
    connect(stream, &KWinScreencastStream::created, this, [this](quint32 nodeId) {
        if (m_state != Starting)
            return;
        attachStream(-1, nodeId);
    });
    connect(stream, &KWinScreencastStream::failed, this, [this](const QString &error) {
        if (m_state != Starting)
            return;
        // Native refusal (permission revoked mid-flight, protocol error):
        // fall back to the portal once rather than failing the recording.
        qWarning() << "KWin screencast stream failed:" << error << "- falling back to the portal";
        delete m_kwinStream;
        m_kwinStream = nullptr;
        m_nativeStream = false;
        if (!m_monitorRetryDone) {
            m_monitorRetryDone = true;
            openPortalSession();
        } else {
            fail(error);
        }
    });
    connect(stream, &KWinScreencastStream::closed, this, [this] {
        // The compositor ended the cast (output unplugged, window closed):
        // finalize what we have - same semantics as the portal's sessionClosed.
        if (m_state == Recording)
            stop();
        else if (m_state == Starting)
            fail(tr("Screen sharing was stopped"));
    });
}

// KWin's interactive window pick (org.kde.KWin queryWindowInfo): the cursor
// becomes a picker, the clicked window's uuid feeds stream_window. Escape
// cancels with an error reply - treated as a cancelled recording, not a
// portal fallback (the portal would only re-ask with its own picker).
void GifRecorder::openKWinWindowStream(uint cursorMode)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"),
        QStringLiteral("org.kde.KWin"), QStringLiteral("queryWindowInfo"));
    QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(msg, 60000);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, cursorMode](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                if (m_state != Starting)
                    return;
                QDBusPendingReply<QVariantMap> reply = *w;
                const QString uuid = reply.isValid()
                                         ? reply.value().value(QStringLiteral("uuid")).toString()
                                         : QString();
                if (uuid.isEmpty()) {
                    fail(tr("No window was picked"));
                    return;
                }
                KWinScreencastStream *stream =
                    m_kwinCast->createWindowStream(uuid, KWinScreencasting::CursorMode(cursorMode));
                if (!stream) {
                    fail(tr("Failed to start the window recording"));
                    return;
                }
                adoptKWinStream(stream);
            });
}

void GifRecorder::openPortalSession()
{
    // KDE first: the compositor-native path needs no share dialog and no
    // restore token - the app names the source itself (Spectacle's model).
    if (tryOpenKWinStream())
        return;

    m_session = new ScreenCastSession(this);
    connect(m_session, &ScreenCastSession::ready, this, &GifRecorder::onStreamReady);
    connect(m_session, &ScreenCastSession::failed, this, [this](const QString &e) { fail(e); });
    connect(m_session, &ScreenCastSession::sessionClosed, this, [this] {
        // Sharing stopped from the system UI: finalize what we have.
        if (m_state == Recording)
            stop();
        else if (m_state == Starting)
            fail(tr("Screen sharing was stopped"));
    });
    connect(m_session, &ScreenCastSession::restoreTokenChanged, this, [this](const QString &token) {
        const QString key = restoreTokenKey(m_source, m_targetScreen);
        if (token.isEmpty())
            m_settings->raw()->remove(key);
        else
            m_settings->raw()->setValue(key, token);
    });
    const ScreenCastSession::CursorMode cursorMode =
        ScreenCastSession::CursorMode(resolveCursorMode());


    // Window source → portal WINDOW picker; otherwise a monitor.
    // Multi-monitor full-screen recording: send the stored token only when the
    // user actually picked a monitor (Settings knows the connector name). With
    // no explicit choice the system share dialog stays the selector, because a
    // token suppresses it while silently replaying whatever was picked when it
    // was created - including an "entire workspace" share, which recorded BOTH
    // screens with no dialog to say otherwise (dual-monitor bug). An explicit
    // choice may reuse its per-screen token; onStreamReady verifies the stream
    // that comes back is that monitor and heals a stale token, exactly as the
    // region path already did.
    QString restoreToken =
        m_settings->raw()->value(restoreTokenKey(m_source, m_targetScreen)).toString();
    m_screenTokenVerified = m_source == RecordSource::Screen
                            && m_targetScreen
                            && !m_settings->recordScreenName().isEmpty();
    if (m_source == RecordSource::Screen && !m_screenTokenVerified
        && QGuiApplication::screens().size() > 1) {
        restoreToken.clear();
    }
    m_session->start(cursorMode, m_source == RecordSource::Window ? 2u : 1u, restoreToken);
}

void GifRecorder::commit()
{
    if (m_state != Starting || !m_armed || m_committed)
        return;
    m_committed = true;
    beginEncoding(m_heldStreamSize);
}

void GifRecorder::onStreamReady(int fd, uint nodeId, const QSize &portalSize, const QPoint &pos)
{
    // Wrong-monitor guard (dual-monitor): the region crop is LOCAL to the
    // screen it was drawn on, so a stream of a different monitor records a
    // misplaced area. Happens when a stale restore token replays a previously
    // picked monitor - or a whole-workspace share, which arrives as ONE stream
    // spanning every monitor whose position equals a primary-monitor target,
    // so the reported SIZE has to be checked too - or the user shares the
    // wrong entry in the portal dialog. StreamGeometry::streamMatchesScreen
    // tells a workspace/other-monitor stream apart from the one legitimate
    // mismatch, a fractional-scaling rescale of the right monitor.
    //
    // Screen recordings verify too, but only when the user named a monitor: with
    // no explicit choice the portal dialog is the selector and whatever the user
    // picks there is authoritative, including a workspace share.
    const bool verifyGeometry = m_targetScreen
                                && (m_source == RecordSource::Region
                                    || (m_source == RecordSource::Screen && m_screenTokenVerified));
    if (verifyGeometry
        && !StreamGeometry::streamMatchesScreen(
               pos, portalSize, m_targetScreen->geometry(),
               m_targetScreen->devicePixelRatio(),
               m_targetScreen->virtualGeometry().size(),
               int(QGuiApplication::screens().size()))) {
        ::close(fd); // dup'd for us - nobody else will
        m_settings->raw()->remove(restoreTokenKey(m_source, m_targetScreen));
        m_session->disconnect(this);
        m_session->deleteLater();
        m_session = nullptr;
        if (!m_monitorRetryDone) {
            // One self-heal round: re-open without the token so the picker
            // shows and the user can share the monitor the region is on.
            m_monitorRetryDone = true;
            openPortalSession();
            return;
        }
        fail(m_source == RecordSource::Screen
                 ? tr("The shared stream doesn't match the screen you picked - pick \"%1\" in the sharing dialog")
                       .arg(m_targetScreen->name())
                 : tr("The shared screen doesn't match the one the region was selected on - pick \"%1\" in the sharing dialog")
                       .arg(m_targetScreen->name()));
        return;
    }
    attachStream(fd, nodeId);
}

// Common tail of both stream paths: wire a PipeWireGrabber onto the negotiated
// node. fd is the portal's OpenPipeWireRemote fd, or -1 on the KWin-native
// path (the grabber then connects to the default PipeWire daemon).
// Shared by both grabber backends: connect the base signals and start the
// input-capture overlays. Does not construct or start the grabber - the caller
// owns that (the start() signature differs per backend).
void GifRecorder::wireGrabber(IScreenGrabber *grabber)
{
    connect(grabber, &IScreenGrabber::formatReady, this, &GifRecorder::beginEncoding);
    // Source trouble the recording survives (a minimized window holding its last
    // frame, a window captured off the root because its pixmap is unavailable).
    // The grabber emits each condition once per run; pass it through as the
    // recorder's one non-fatal warning channel.
    connect(grabber, &IScreenGrabber::sourceWarning, this, [this](const QString &message) {
        if (m_state == Starting || m_state == Recording)
            emit warning(message);
    });
    // The source ended on its own (the recorded window was closed). Finalize and
    // keep what was recorded instead of throwing the file away.
    connect(grabber, &IScreenGrabber::sourceClosed, this, [this] {
        if (m_state == Recording)
            stop();
        else if (m_state == Starting)
            fail(tr("The window was closed"));
    });
    // Guard by state: a streamError queued from the capture thread just before
    // stop() is still delivered during Converting (disconnect doesn't cancel
    // already-posted metacalls) and would abort the finalizing recording.
    connect(grabber, &IScreenGrabber::streamError, this, [this](const QString &e) {
        if (m_state == Starting || m_state == Recording)
            fail(e);
    });
    if (m_cursorOverlayActive) {
        // Queued by default (emitted from the capture thread).
        connect(grabber, &IScreenGrabber::cursorShapeChanged, this,
                [this](int id, const QImage &img, const QPoint &hotspot) {
                    m_cursorOverlay.setShape(id, img, hotspot);
                });
        startClickCapture();
    }
    startKeyCapture();   // independent of the cursor overlay mode
}

void GifRecorder::attachStream(int fd, uint nodeId)
{
    auto *pw = new PipeWireGrabber(this);
    m_grabber = pw;
    wireGrabber(pw);
    // Cap the negotiated stream framerate at the rate the sampler consumes so
    // the compositor throttles delivery instead of running onProcess's full-
    // frame copy at monitor refresh (most of those copies would be discarded).
    const int targetFps = qBound(1, m_output == Gif ? m_settings->gifFps()
                                                    : m_settings->videoFps(), 60);
    if (!pw->start(fd, nodeId, targetFps, m_cursorOverlayActive))
        fail(tr("Failed to connect to the PipeWire stream"));
}

void GifRecorder::openWindowsWindowSession()
{
    qInfo() << "GifRecorder: Windows window capture" << m_windowId;
    bool ok = false;
    const quintptr id = WindowsWindowList::idFromString(m_windowId, &ok);
    if (!ok || id == 0) {
        fail(tr("That window is no longer open"));
        return;
    }
    const WindowsWindowInfo info = WindowsWindowList::window(id);
    if (info.window == 0) {
        fail(tr("That window is no longer open"));
        return;
    }
    // The countdown disc follows the window's monitor. The frame is already in
    // physical screen coordinates, the same space X11ShmGrabber::screenRect
    // reports (DXGI on Windows).
    for (QScreen *candidate : QGuiApplication::screens()) {
        if (X11ShmGrabber::screenRect(candidate).contains(info.frameGeometry.center())) {
            m_targetScreen = candidate;
            break;
        }
    }
    // WGC does not embed the pointer; sampling GetCursorInfo keeps the existing
    // halo/ripple overlay working instead of drawing a second cursor into the
    // frame.
    resolveCursorMode();
    m_cursorOverlayActive = m_settings->includeCursor();
    auto *grabber = new WindowsWindowGrabber(this);
    m_grabber = grabber;
    wireGrabber(grabber);
    const int targetFps = qBound(1, m_output == Gif ? m_settings->gifFps()
                                                    : m_settings->videoFps(), 60);
    qInfo() << "GifRecorder: starting Windows window grabber" << id << targetFps << m_cursorOverlayActive;
    if (!grabber->start(id, targetFps, m_cursorOverlayActive))
        fail(tr("Failed to start the Windows window capture"));
}

void GifRecorder::openX11WindowSession()
{
    qInfo() << "GifRecorder: X11 window capture" << m_windowId;
    bool ok = false;
    const unsigned long id = X11WindowList::idFromString(m_windowId, &ok);
    if (!ok || id == 0) {
        fail(tr("That window is no longer open"));
        return;
    }
    const X11WindowInfo info = X11WindowList::window(id);
    if (info.window == 0) {
        fail(tr("That window is no longer open"));
        return;
    }
    // The countdown disc follows the window's monitor on a platform that can
    // name it (X11 can: the frame geometry is in root coordinates).
    for (QScreen *candidate : QGuiApplication::screens()) {
        if (X11ShmGrabber::screenRect(candidate).contains(info.frameGeometry.center())) {
            m_targetScreen = candidate;
            break;
        }
    }
    // A window pixmap never contains the hardware cursor, exactly like the
    // monitor grabber, so the XFixes-fed overlay is the only cursor source.
    resolveCursorMode();
    m_cursorOverlayActive = m_settings->includeCursor();
    auto *grabber = new X11WindowGrabber(this);
    m_grabber = grabber;
    wireGrabber(grabber);
    const int targetFps = qBound(1, m_output == Gif ? m_settings->gifFps()
                                                    : m_settings->videoFps(), 60);
    if (!grabber->start(id, targetFps, m_cursorOverlayActive))
        fail(tr("Failed to start the X11 window capture"));
}

void GifRecorder::openX11Session()
{
    qInfo() << "GifRecorder: X11 screen capture";
    // Pick the target monitor: the explicit target, else the screen under the
    // cursor - matching the single-monitor stream the Wayland path records.
    QScreen *scr = m_targetScreen ? m_targetScreen.data() : nullptr;
    if (!scr)
        scr = QGuiApplication::screenAt(QCursor::pos());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    if (!scr) {
        fail(tr("No screen is available to record"));
        return;
    }
    m_targetScreen = scr;
    // Configure the cursor overlay (style, smoother, reset) exactly like the
    // Wayland paths, then FORCE it on whenever the cursor is wanted: XShmGetImage
    // never grabs the hardware cursor, so the XFixes-fed overlay is the ONLY
    // cursor source on X11 - there is no compositor-embedded fallback, so the
    // Metadata/Embedded distinction resolveCursorMode() makes for the portal
    // does not apply here.
    resolveCursorMode();
    m_cursorOverlayActive = m_settings->includeCursor();
    // Grab the WHOLE monitor and let beginEncoding apply m_crop, exactly as the
    // Wayland monitor stream - so the region crop, cursor offset and rescale
    // logic downstream are unchanged.
    const QRect rootRect = X11ShmGrabber::screenRect(scr);
    auto *x = new X11ShmGrabber(this);
    m_grabber = x;
    wireGrabber(x);
    const int targetFps = qBound(1, m_output == Gif ? m_settings->gifFps()
                                                    : m_settings->videoFps(), 60);
    if (!x->start(rootRect, targetFps, m_cursorOverlayActive))
        fail(tr("Failed to start X11 screen capture"));
}

void GifRecorder::beginEncoding(const QSize &streamSize)
{
    if (m_state != Starting)
        return;
    // The ffmpeg encoder probe (blocking magic-static, warmed off-thread in
    // start()) can lose the race to a portal restore-token fast path; defer the
    // whole setup until it finishes rather than freezing the GUI on the probe.
    // Re-entry is safe: a spurious extra call sees a non-Starting state above.
    if (m_probeWarmed && !m_probeWatcher.isFinished()) {
        connect(&m_probeWatcher, &QFutureWatcher<void>::finished, this,
                [this, streamSize] { beginEncoding(streamSize); });
        return;
    }
    // Commit hold. The portal share dialog is resolved FIRST; reaching here means
    // it was approved and the stream is live. Announce arming (the caller runs
    // the countdown / start cue) and WAIT - encoding begins only on commit(), so
    // no countdown number and no start sound can land in the recording.
    if (m_holdForCommit && !m_committed) {
        if (!m_armed) {
            m_armed = true;
            m_heldStreamSize = streamSize;
            emit armed();
        }
        return;
    }
    if (!streamSize.isValid() || streamSize.width() < 2 || streamSize.height() < 2) {
        fail(tr("PipeWire returned an invalid stream size"));
        return;
    }
    m_streamSize = streamSize;
    // Fast save (opt-in): encode the final MP4 with a REALTIME hardware encoder
    // while capturing. VAAPI is deliberately NOT eligible - an AMD iGPU encodes
    // 4K at ~0.8x realtime and a live capture would drop frames; NVENC, QSV, AMF
    // and Media Foundation are the engines built for this. Anything else keeps
    // the lossless intermediate.
    m_liveEncode = false;
    m_liveEncoder.clear();
    if (m_settings->liveEncode() && m_output == Mp4) {
        const QString enc = resolvedVideoEncoder();
        static const QSet<QString> realtime{
            QStringLiteral("nvenc"), QStringLiteral("qsv"), QStringLiteral("amf"),
            QStringLiteral("mf"), QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
            QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf")};
        if (realtime.contains(enc)) {
            m_liveEncode = true;
            m_liveEncoder = enc;
            qInfo() << "GifRecorder: fast save, live encoder" << enc;
        }
    }
    QRect sourceRect(QPoint(0, 0), m_streamSize);
    QRect c = sourceRect;

    // KWin-native region streams arrive PRE-CROPPED by the compositor - the
    // stream IS the selection, so the ffmpeg crop (and the fractional-scale
    // rescale below, which compares against full-monitor sizes) must not run.
    if (m_source == RecordSource::Region && !m_nativeStream) {
        QRect crop = m_crop.normalized();
        if (m_targetScreen) {
            const qreal dpr = m_targetScreen->devicePixelRatio();
            const QSize expected(qRound(m_targetScreen->geometry().width() * dpr),
                                 qRound(m_targetScreen->geometry().height() * dpr));
            if (!expected.isEmpty() && expected != m_streamSize) {
                // The portal stream is the monitor at a DIFFERENT pixel size
                // than the overlay assumed (fractional scaling on GNOME, or a
                // logically-sized stream). Rescale the crop by the ratio
                // instead of recording a misplaced region.
                const qreal sx = qreal(m_streamSize.width()) / expected.width();
                const qreal sy = qreal(m_streamSize.height()) / expected.height();
                qWarning() << "Recording stream size differs from the selected screen -"
                           << "rescaling crop" << crop << "by" << sx << sy;
                crop = QRect(qRound(crop.x() * sx), qRound(crop.y() * sy),
                             qRound(crop.width() * sx), qRound(crop.height() * sy));
            }
        }
        c = crop.intersected(sourceRect);
    }

    // yuv420p (MP4/WebM) requires even dimensions - enforce for every source,
    // not just Region: window streams are frequently odd-sized.
    c.setWidth(c.width() & ~1);
    c.setHeight(c.height() & ~1);
    if (c.width() < 2 || c.height() < 2) {
        fail(m_source == RecordSource::Region
                 ? tr("Selected recording region is outside the chosen screen stream")
                 : tr("Recording stream is too small"));
        return;
    }
    m_encodeCrop = c;
    m_encodeSize = c.size();

    const int fps = qBound(1, m_output == Gif ? m_settings->gifFps() : m_settings->videoFps(), 60);
    m_fps = fps;
    m_framesWritten = 0;
    m_videoOriginMs = -1;
    m_lastPtsMs = -1;
    m_paused = false;
    m_pauseStartMs = 0;
    m_pausedTotalMs = 0;
    m_maxRemainingMs = 0;
    m_pauseIntervals.clear();
    const QString ext = m_output == Gif ? QStringLiteral("gif")
                      : m_output == WebM ? QStringLiteral("webm")
                                         : QStringLiteral("mp4");
    const QDateTime nowDt = QDateTime::currentDateTime();
    const QString stamp = nowDt.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    // Milliseconds for the temp video and the audio FIFOs: an aborted take's
    // files are removed only once its ffmpeg exits (up to a second later),
    // which must not hit the next take started within the same second.
    const QString tempStamp = nowDt.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz"));
    // Optional per-month subfolders (yyyy-MM) - same knob as screenshots
    // (Settings::dateSubfolders), applied to recordings too so the option
    // actually buckets GIFs/videos and not just images. mkpath creates the
    // subfolder as well.
    QString outDir = m_settings->videoSaveDirectory();
    if (m_settings->dateSubfolders())
        outDir += QLatin1Char('/') + nowDt.toString(QStringLiteral("yyyy-MM"));
    QDir().mkpath(outDir);
    // Lossless intermediate goes to disk-backed XDG cache, NOT TempLocation:
    // /tmp is tmpfs on Fedora, and minutes of lossless 4K would
    // exhaust RAM (max duration defaults to unlimited) and lose the recording
    // when ffmpeg's write hits ENOSPC.
    const QString tmpBase = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(tmpBase);
    if (m_output == Replay) {
        m_replayDir = tmpBase + QStringLiteral("/unisic-replay-ring");
        QDir(m_replayDir).removeRecursively();
        QDir().mkpath(m_replayDir);
        m_tempPath = m_replayDir + QStringLiteral("/segment-%03d.mkv");
        m_outPath.clear();
    } else {
        m_tempPath = tmpBase + QStringLiteral("/unisic-rec-%1.mkv").arg(tempStamp);
        m_outPath = outDir + QStringLiteral("/Unisic_%1.%2").arg(stamp, ext);
    }

    // Feed ffmpeg the stream's native byte order (bgr0/bgra/rgb0/rgba) so the
    // grabber's onProcess stays a plain row memcpy; the encoder's swscale does
    // any conversion far faster than a per-pixel swizzle on the PipeWire thread.
    QString pixFmt = QStringLiteral("bgra");
    if (m_grabber)
        pixFmt = m_grabber->pixelFormat();

    // -nostats: with MergedChannels the progress spam would otherwise grow
    // unbounded in the QProcess read buffer for the whole recording.
    QStringList args{QStringLiteral("-y"),
                     QStringLiteral("-nostats"), QStringLiteral("-loglevel"), QStringLiteral("error")};
    // Streamed Matroska, not rawvideo: each frame carries the time it was
    // sampled (see MatroskaRawStream.h). The input queue is two packets: a raw
    // packet is a whole frame, and a larger queue makes ffmpeg retain frames
    // independently of QProcess's bounded writeCap. Recorded in one helper so
    // the real-ffmpeg test covers the exact input options.
    args << RecordingArgs::videoInput(2);
    const QByteArray streamHeader = MatroskaRawStream::header(
        m_encodeSize.width(), m_encodeSize.height(), pixFmt, fps);

    // Audio inputs are added after raw screen input 0.
    int nextInput = 1;

    // Optional audio - video output only (GIF has none). The system output and
    // the microphone (AudioCapture) are followed by an optional PipeWire
    // application node captured through a bounded kernel FIFO (pw-record
    // writes raw PCM; no audio accumulates in RAM).
    m_hasAudio = false;
    m_audioTrackTitles.clear();
    m_audioCaptures.clear();
    // The names travel INTO the file (Matroska title, MP4 handler_name), so an
    // editor shows "Microphone" rather than "Track 2". Indexed together with
    // audioInputs everywhere below.
    QStringList audioLabels;
    QVector<int> audioInputs;
    if (m_output != Gif) {
        struct Wanted {
            AudioCapture::Source source;
            QString label;
        };
        QList<Wanted> wanted;
        if (m_settings->recordSystemAudio())
            wanted.append({AudioCapture::Source::System, tr("System audio")});
        if (m_settings->recordMicrophone())
            wanted.append({AudioCapture::Source::Microphone, tr("Microphone")});
        QStringList skippedAudio;
        for (const Wanted &w : wanted) {
            QString error;
            auto capture = AudioCapture::open(w.source, m_settings->microphoneSource(), &error);
            if (!capture) {
                // A missing device, a stopped audio service or a vanished
                // endpoint costs its track, not the recording. The user asked
                // for a screen recording; losing the audio is a downgrade, not
                // a failure. The reason stays in the log for diagnosis.
                qWarning() << "GifRecorder: skipping audio source" << w.label << "-" << error;
                skippedAudio << w.label;
                continue;
            }
            args << capture->ffmpegInput();
            audioInputs << nextInput++;
            audioLabels << w.label;
            m_audioCaptures.push_back(std::move(capture));
        }
        if (!skippedAudio.isEmpty())
            emit warning(tr("An audio input is unavailable, continuing without it"));
    }
    // ffmpeg input indices of the app-audio FIFOs. The only audio inputs that
    // can end before the recording does.
    QList<int> fifoInputs;
    // pw-record serial per FIFO, same order as m_audioFifoPaths.
    QStringList appSerials;
    const QStringList apps = m_output == Gif ? QStringList()
                                             : m_settings->recordAppAudioApps();
    if (!apps.isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("pw-record")).isEmpty()) {
        // Resolved now, not when the user ticked the app: a serial is only
        // good for the stream it named. pw-dump takes ~10 ms (2.5 s cap).
        // ponytail: streams an app opens AFTER this point are not picked up;
        // that needs a pw-dump --monitor watcher.
        constexpr int kMaxAppStreams = 8; // processes + FIFOs + ffmpeg inputs
        const QList<PwDump::AppStream> streams = PwDump::appStreams(PwDump::nodes());
        for (const PwDump::AppStream &st : streams) {
            if (!apps.contains(st.app))
                continue;
            if (appSerials.size() == kMaxAppStreams) {
                qWarning() << "unisic: application audio capped at" << kMaxAppStreams << "streams";
                break;
            }
            const QString fifo = tmpBase + QStringLiteral("/unisic-audio-%1-%2.fifo")
                                               .arg(tempStamp).arg(appSerials.size());
            QFile::remove(fifo);
            if (::mkfifo(QFile::encodeName(fifo).constData(), 0600) != 0)
                continue;
            m_audioFifoPaths << fifo;
            appSerials << st.serial;
            args << FfmpegUtil::inputQueueArgs(1024)
                 << QStringLiteral("-f") << QStringLiteral("s16le")
                 << QStringLiteral("-ar") << QStringLiteral("48000")
                 << QStringLiteral("-ac") << QStringLiteral("2")
                 << QStringLiteral("-i") << fifo;
            audioInputs << nextInput++;
            fifoInputs << audioInputs.last();
            audioLabels << st.label;
        }
        if (appSerials.isEmpty())
            qWarning() << "unisic: none of the selected applications is playing audio:" << apps;
    }
    // Where AudioCapture records applications itself (Windows process
    // loopback). These never end before the recording does, so they are plain
    // audio inputs, not FIFOs. An application that cannot be captured costs
    // its track, not the recording, the same as a quiet one above.
    for (const AudioCapture::AppTarget &target : AudioCapture::applicationTargets(apps)) {
        QString error;
        auto capture = AudioCapture::open(AudioCapture::Source::Application, target.device, &error);
        if (!capture) {
            qWarning() << "unisic: could not capture the audio of" << target.label << error;
            continue;
        }
        args << capture->ffmpegInput();
        audioInputs << nextInput++;
        audioLabels << target.label;
        m_audioCaptures.push_back(std::move(capture));
    }

    // Lossless RGB intermediate: libx264rgb (fastest) when the ffmpeg has GPL
    // x264, else utvideo (fast intra-only RGB), else FFV1 - fallbacks for an
    // ffmpeg built without GPL x264.
    //
    // Both x264 paths use -tune zerolatency, which swaps x264's frame threads
    // for sliced threads. Frame threads (~1.5 per core, 24 on a 16-thread box)
    // hold the first packet back by that many frames, and with audio under
    // -shortest that deadlocks ffmpeg 7+ at the start: its scheduler pauses the
    // audio inputs until the video stream has a packet, while the -shortest
    // sync queue keeps the video frames from the encoder until the audio
    // catches up. Measured with ffmpeg 9.0.2: a 7 s test got its first video
    // packet at 6.8 s, a live recording never got one (0-byte temp after
    // 7 min) and its audio was lost. Throughput is unchanged (98 fps at
    // 2560x1440 both ways) and the frame timestamps pass through untouched.
    const QSet<QString> &encoders = FfmpegUtil::encoders();
    if (m_liveEncode) {
        args << videoEncoderArgs(Mp4, m_liveEncoder,
                                 UnisicVideo::crfFromPercent(m_settings->videoQualityPercent()),
                                 m_settings->videoCodec() == QLatin1String("hevc"));
    } else if (m_output == Replay) {
        if (encoders.contains(QStringLiteral("libx264")) || encoders.isEmpty()) {
            args << QStringLiteral("-c:v") << QStringLiteral("libx264")
                 << QStringLiteral("-preset") << QStringLiteral("ultrafast")
                 << QStringLiteral("-tune") << QStringLiteral("zerolatency")
                 << QStringLiteral("-crf")
                 << QString::number(UnisicVideo::crfFromPercent(m_settings->videoQualityPercent()));
        } else if (encoders.contains(QStringLiteral("libopenh264"))) {
            args << QStringLiteral("-c:v") << QStringLiteral("libopenh264")
                 << QStringLiteral("-b:v") << QStringLiteral("6M");
        } else {
            args << QStringLiteral("-c:v") << QStringLiteral("mpeg4")
                 << QStringLiteral("-q:v") << QStringLiteral("3");
        }
        args << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
    } else if (encoders.contains(QStringLiteral("libx264rgb")) || encoders.isEmpty()) {
        args << QStringLiteral("-c:v") << QStringLiteral("libx264rgb")
             << QStringLiteral("-preset") << QStringLiteral("ultrafast")
             << QStringLiteral("-tune") << QStringLiteral("zerolatency")
             << QStringLiteral("-qp") << QStringLiteral("0");
    } else if (encoders.contains(QStringLiteral("utvideo"))) {
        args << QStringLiteral("-c:v") << QStringLiteral("utvideo");
    } else {
        args << QStringLiteral("-c:v") << QStringLiteral("ffv1");
    }

    QStringList filters;
    QString videoMap = QStringLiteral("0:v");

    // Separate tracks keep each source as its own stream, so the microphone can
    // be moved in an editor without the system audio following it. Mixing (the
    // default) is what a player expects, and one source is one stream either way.
    // Separate mode STILL leads with a full mix as track 1: players play only
    // the first audio track, so a stems-only file sounded like "no microphone"
    // to anyone who just watched it. Editors read the stems behind it.
    const bool separateTracks = m_settings->separateAudioTracks() && audioInputs.size() >= 2;
    QString audioMap;
    QStringList trackMaps;
    if (separateTracks) {
        QString mixInputs;
        for (const int input : std::as_const(audioInputs)) {
            // The app-audio FIFO can end before the recording does (pw-record
            // dies, the node goes away). As its own stream under -shortest that
            // truncates the WHOLE file to however long it lived - measured: a
            // FIFO closing after 1 s ended a 3 s capture at 1 s. apad keeps the
            // stream alive with silence so the video pipe stays the shortest
            // input; asplit feeds the same padded signal to the mix and to the
            // stem. amix's duration=longest does the same job for mixed audio,
            // which is why this only shows up with separate tracks.
            if (fifoInputs.contains(input)) {
                filters << QStringLiteral("[%1:a]apad,asplit=2[fifomix%1][fifostem%1]").arg(input);
                mixInputs += QStringLiteral("[fifomix%1]").arg(input);
                trackMaps << QStringLiteral("[fifostem%1]").arg(input);
            } else {
                mixInputs += QStringLiteral("[%1:a]").arg(input);
                trackMaps << QStringLiteral("%1:a").arg(input);
            }
        }
        filters << mixInputs
                       + QStringLiteral("amix=inputs=%1:duration=longest:normalize=0[mix]")
                             .arg(audioInputs.size());
        trackMaps.prepend(QStringLiteral("[mix]"));
        audioLabels.prepend(tr("Mix"));
    } else if (audioInputs.size() == 1) {
        audioMap = QStringLiteral("%1:a").arg(audioInputs.first());
    } else if (audioInputs.size() >= 2) {
        QString labels;
        for (int index : std::as_const(audioInputs))
            labels += QStringLiteral("[%1:a]").arg(index);
        filters << labels + QStringLiteral("amix=inputs=%1:duration=longest:normalize=0[aout]")
                             .arg(audioInputs.size());
        audioMap = QStringLiteral("[aout]");
    }
    if (!filters.isEmpty())
        args << QStringLiteral("-filter_complex") << filters.join(QLatin1Char(';'));

    args << QStringLiteral("-map") << videoMap;
    // Keep the sampled timestamps as they are. Muxers without variable frame
    // rate (the replay ring's segment muxer) otherwise resample to the 1 ms
    // time base: measured 30 frames in, 702 out.
    args << QStringLiteral("-fps_mode") << QStringLiteral("passthrough");

    // Audio mux: one source maps straight through, two or more are mixed unless
    // the user asked for separate tracks. Stored as lossless FLAC in the
    // intermediate (the SaveJob re-encodes to AAC/Opus).
    if (!audioInputs.isEmpty()) {
        if (separateTracks) {
            for (int i = 0; i < trackMaps.size(); ++i)
                args << QStringLiteral("-map") << trackMaps.at(i)
                     << QStringLiteral("-metadata:s:a:%1").arg(i)
                     << QStringLiteral("title=%1").arg(audioLabels.value(i));
        } else {
            args << QStringLiteral("-map") << audioMap;
            if (audioInputs.size() == 1 && !audioLabels.isEmpty())
                args << QStringLiteral("-metadata:s:a:0")
                     << QStringLiteral("title=%1").arg(audioLabels.first());
        }
        // Fast save encodes the audio ONCE, to the container's final codec, so
        // the stop remux is a pure copy; the lossless path keeps FLAC.
        if (m_liveEncode)
            args << QStringLiteral("-c:a") << QStringLiteral("aac")
                 << QStringLiteral("-b:a") << QStringLiteral("192k");
        else
            args << QStringLiteral("-c:a") << QStringLiteral("flac");
        // -shortest lets a never-EOF pulse capture end together with the video
        // pipe. But an app-audio FIFO CAN EOF early (pw-record dies / the target
        // node vanishes); with -shortest that truncates the WHOLE recording to a
        // fraction of a second. When app audio is the SOLE source, drop it: our
        // explicit stop closes the video pipe and kills pw-record so ffmpeg still
        // ends, and a mid-recording pw-record death just ends the audio stream
        // instead of the file. Mixed FIFOs and nothing else end too: amix's
        // duration=longest stops at the last one to close. Separate tracks
        // are the exception - every FIFO there is apad-ed and never ends, so
        // without -shortest the encode would run forever.
        //
        // -shortest_buf_duration caps how much the -shortest sync queue holds
        // (default 10 s of RAW frames, ~4.4 GB at 2560x1440@30) and so bounds
        // the start deadlock described above for every encoder that delays
        // its first packet, not just x264: utvideo's frame threads hit it too
        // (7 s test: 12.5 s total at the default, 6.8 s at 0.5). It drops
        // nothing, the queue still outputs every frame it was given.
        if (separateTracks || audioInputs.size() > fifoInputs.size()) {
            args << QStringLiteral("-shortest");
            if (FfmpegUtil::supportsShortestBufDuration())
                args << QStringLiteral("-shortest_buf_duration") << QStringLiteral("0.5");
        }
        m_hasAudio = true;
        // Mixed sources have no name to carry - the one stream is all of them.
        if (separateTracks || audioInputs.size() == 1)
            m_audioTrackTitles = separateTracks ? audioLabels
                                                : QStringList{audioLabels.value(0)};
    }
    if (m_output == Replay) {
        const int segments = replaySegmentCount(m_settings->instantReplaySeconds());
        // The segment muxer can only cut on a keyframe. libx264(rgb) at
        // -preset ultrafast has no forced GOP, so keyint defaults to 250 frames
        // (~4-8s) and every "2s" segment is really ~8s - the ring then holds far
        // more than the requested window and an early Save-replay (before two
        // segments exist) yields nothing. Force an IDR every 2s so segment_time
        // is honoured and replaySegmentCount's /2 maths hold.
        args << QStringLiteral("-force_key_frames") << QStringLiteral("expr:gte(t,n_forced*2)")
             << QStringLiteral("-f") << QStringLiteral("segment")
             << QStringLiteral("-segment_time") << QStringLiteral("2")
             << QStringLiteral("-segment_wrap") << QString::number(segments)
             << QStringLiteral("-reset_timestamps") << QStringLiteral("1")
             << m_tempPath;
    } else {
        args << m_tempPath;
    }

    m_ffmpeg = new QProcess(this);
    m_ffmpeg->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_ffmpeg, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if ((m_state == Recording || m_state == Starting) && error == QProcess::FailedToStart)
            fail(tr("ffmpeg could not be started. Is it installed?"));
    });
    connect(m_ffmpeg, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
        auto *rec = m_ffmpeg;
        if (!rec)
            return;
        const QByteArray out = rec->readAll();
        m_ffmpeg = nullptr;
        rec->deleteLater();
        m_audioCaptures.clear();
        m_stopWatchdog.stop();

        if (m_state == Recording || m_state == Starting) {
            qWarning() << "GifRecorder: encoder stopped early; code" << code
                       << "status" << status << "frames" << m_framesWritten
                       << "temp bytes" << QFileInfo(m_tempPath).size();
            if (!out.isEmpty())
                qWarning() << out;
            QString message = status == QProcess::CrashExit
                ? tr("Recording encoder crashed")
                : tr("Recording encoder stopped unexpectedly (code %1)").arg(code);
            const QString tail = lastFfmpegLine(out);
            if (!tail.isEmpty())
                message += QStringLiteral(": ") + tail;
            fail(message);
            return;
        }
        if (m_state != Converting)
            return;
        if (code != 0 || status == QProcess::CrashExit) {
            if (!out.isEmpty())
                qWarning() << out;
            // Salvage before fail(): fail() -> abort() deletes m_tempPath, but
            // an encoder that was watchdog-killed (or died on ENOSPC etc.)
            // leaves a readable trailer-less mkv behind - ffmpeg reads it back
            // to the last complete cluster ("File ended prematurely" warning,
            // verified on a real wedge: 143 s of a 166 s recording recovered).
            // Converting that beats discarding the user's whole recording.
            const bool salvageable = m_output != Replay
                                     && QFileInfo(m_tempPath).size() > 0;
            if (!salvageable) {
                QString message = tr("Recording encoder failed (code %1)").arg(code);
                const QString tail = lastFfmpegLine(out);
                if (!tail.isEmpty())
                    message += QStringLiteral(": ") + tail;
                fail(message);
                return;
            }
            qWarning() << "GifRecorder: encoder exited uncleanly (code" << code
                       << ") - converting the salvageable temp anyway";
        }
        if (m_output == Replay) {
            cleanup();
            emit finished({});
            return;
        }
        // Hand the finished intermediate to a SaveJob and go back to Idle: the
        // next capture must not wait for this one to encode. Everything the job
        // needs is captured now, so a settings change while it runs cannot alter
        // the file it produces, and the job owns the temp/output from here on.
        handOffSave();
    });
    auto *encoder = m_ffmpeg;
    // Async spawn: FailedToStart lands in the errorOccurred handler above; the
    // old waitForStarted() here blocked the GUI for up to 3 s per spawn and
    // mis-reported a merely slow spawn as a failure. Recording state begins
    // once the process is really up; stop/abort during the spawn window is
    // covered by the identity + state guard (stopProcess also disconnects).
    connect(encoder, &QProcess::started, this, [this, encoder, fps, streamHeader] {
        if (m_ffmpeg != encoder || m_state != Starting)
            return;
        encoder->write(streamHeader);
        m_state = Recording;
        m_elapsed.start();
        m_elapsedTick.start();
        m_firstFrameTimer.start();
        m_sampler.start(1000 / fps);
        const int maxSec = m_output == Gif ? m_settings->gifMaxDurationSec()
                                           : m_settings->videoMaxDurationSec();
        if (maxSec > 0)
            m_maxTimer.start(maxSec * 1000);
        emit started();
    });
    // The full command line, once per recording: a report with the argv in the
    // log can be reproduced without guessing which options were in force.
    qInfo().noquote() << "GifRecorder: ffmpeg" << args.join(QLatin1Char(' '))
                      << "size" << m_encodeSize << "fps" << fps;
    encoder->start(QStringLiteral("ffmpeg"), args);
    for (int i = 0; i < m_audioFifoPaths.size(); ++i) {
        auto *pw = new QProcess(this);
        m_appAudio << pw;
        connect(pw, &QProcess::errorOccurred, this,
                [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart
                && (m_state == Starting || m_state == Recording))
                fail(tr("pw-record could not capture the selected application audio"));
        });
        // A pw-record that exits mid-recording (the app closed its stream)
        // used to be silent. Surface it as a warning; the recording keeps
        // going on silence for that track (apad / amix duration=longest).
        connect(pw, &QProcess::finished, this,
                [](int code, QProcess::ExitStatus status) {
            if (status != QProcess::NormalExit || code != 0)
                qWarning() << "unisic: application-audio capture (pw-record) exited early, code" << code;
        });
        // node.dont-fallback: a target that vanished between pw-dump and here
        // must fail, not silently link to the default source. Measured on
        // PipeWire 1.6.9 / WirePlumber 0.5.18: without it, --target <gone>
        // recorded the microphone.
        pw->start(QStringLiteral("pw-record"),
                  {QStringLiteral("--target"), appSerials.at(i),
                   QStringLiteral("-P"), QStringLiteral("{ node.dont-fallback = true }"),
                   QStringLiteral("--rate"), QStringLiteral("48000"),
                   QStringLiteral("--channels"), QStringLiteral("2"),
                   QStringLiteral("--format"), QStringLiteral("s16"),
                   QStringLiteral("--raw"), m_audioFifoPaths.at(i)});
    }
}

void GifRecorder::sampleFrame()
{
    if (m_state != Recording || !m_grabber || !m_ffmpeg)
        return;
    // Bounded buffer: drop this sample instead of aborting the recording.
    // Scale with the frame size - a fixed 64 MB is only ~2 frames at 4K BGRA,
    // so a momentary encoder stall would drop samples immediately. But keep the
    // ceiling TIGHT: when the encoder can't sustain the frame rate at all
    // (software encode in a VM / GNOME on weak hardware), the backlog fills to
    // whatever this cap allows and just sits there for the whole recording -
    // ×30 measured as a standing 462 MB RSS at 1440p (~1 GB at 4K), and every
    // buffered byte also delays stop(): closeWriteChannel() flushes the entire
    // backlog through the encoder before conversion can begin. A sustained
    // deficit drops samples at ANY cap (the next frame's timestamp spans the gap),
    // so a big backlog buys nothing beyond burst absorption - ×6 (~200 ms at
    // 30 fps) absorbs the same stalls at a fraction of the memory.
    const qsizetype frameBytes = qsizetype(m_encodeSize.width()) * m_encodeSize.height() * 4;
    if (frameBytes <= 0)
        return;
    const qsizetype absoluteCap = qsizetype(192) * 1024 * 1024;
    const qsizetype queuedFrames = qBound(qsizetype(1), absoluteCap / frameBytes,
                                          qsizetype(6));
    const qsizetype writeCap = frameBytes * queuedFrames;
    if (m_ffmpeg->bytesToWrite() + frameBytes > writeCap)
        return;
    // ffmpeg's rawvideo demuxer slices stdin into fixed m_streamSize frames. If
    // the source renegotiated a different size mid-recording (e.g. a window was
    // resized), feeding the new-size frame would desync every subsequent frame
    // into corruption - hold the last good frame instead.
    const qsizetype expected = qsizetype(m_streamSize.width()) * m_streamSize.height() * 4;
    QByteArray frame;
    QByteArray encoded;
    quint64 seq = 0;
    // While paused, don't pull new frames: keep the pacing running (so video and
    // audio stay wall-clock-aligned in the intermediate) but repeat the last
    // frame - the whole paused span is excised later, so its content is moot and
    // a freeze is the cheapest thing to encode.
    if (!m_paused && m_grabber->latestFrame(frame, &seq) && frame.size() == expected) {
        if (seq == m_lastSampledSeq && !m_lastFrame.isEmpty()) {
            // Compositor streams are damage-driven: on a static screen no new
            // frame arrives, and re-cropping the identical buffer every tick
            // (alloc + row-by-row memcpy at the sample rate) produced byte-
            // identical output. Reuse the previous sample.
            encoded = m_lastFrame;
        } else {
            if (m_encodeCrop == QRect(QPoint(0, 0), m_streamSize)) {
                encoded = frame;
            } else {
                encoded.resize(qsizetype(m_encodeSize.width()) * m_encodeSize.height() * 4);
                const qsizetype srcStride = qsizetype(m_streamSize.width()) * 4;
                const qsizetype dstStride = qsizetype(m_encodeSize.width()) * 4;
                const char *src = frame.constData() + qsizetype(m_encodeCrop.y()) * srcStride
                                  + qsizetype(m_encodeCrop.x()) * 4;
                char *dst = encoded.data();
                for (int y = 0; y < m_encodeSize.height(); ++y) {
                    memcpy(dst, src, dstStride);
                    src += srcStride;
                    dst += dstStride;
                }
            }
            m_lastFrame = encoded;
            m_lastSampledSeq = seq;
        }
    } else {
        encoded = m_lastFrame; // no frame yet / renegotiated size: sample-and-hold
    }
    if (encoded.isEmpty())
        return;

    // Cursor overlay. Drain every sample (not just the newest): the one-euro
    // filter is a time series, so skipping samples would change the smoothing.
    // While paused the pointer must freeze with the picture - the paused span
    // is excised later, so a pointer that kept moving would teleport across
    // the cut.
    if (m_cursorOverlayActive && m_grabber && !m_paused) {
        const QVector<CursorSample> samples = m_grabber->takeCursorSamples();
        for (const CursorSample &s : samples) {
            const QPointF sm = m_cursorSmoother.filter(s.x, s.y, s.tMonoNs);
            // Stream pixels -> encoded-frame pixels (region recording crops).
            m_cursorOverlay.setCursor(sm - QPointF(m_encodeCrop.topLeft()), s.visible, s.shapeId);
        }
    }
    if (m_cursorOverlayActive || m_keystrokeOverlayActive)
        encoded = compositeCursorOverlay(encoded, monoNowNs());

    // Pacing: the timer interval truncates (1000/30 = 33 ms -> 30.3 fps) and
    // backpressure drops ticks. Each frame is stamped with the time it was
    // sampled, so a dropped tick lowers the frame rate for that moment instead
    // of deleting time from the file, and nothing has to be duplicated to keep
    // the clock. The gate below only keeps the rate at or under m_fps.
    // Timestamps count from the first frame because ffmpeg starts the input
    // there; handOffSave shifts the pause spans by the same origin before
    // the job excises them.
    const qint64 now = m_elapsed.elapsed();
    const qint64 target = now * m_fps / 1000 + 1;
    if (target <= m_framesWritten)
        return; // ahead of schedule
    if (m_videoOriginMs < 0)
        m_videoOriginMs = now;
    const qint64 pts = qMax(now - m_videoOriginMs, m_lastPtsMs + 1);

    if (m_ffmpeg->write(MatroskaRawStream::frameHeader(pts, encoded.size())) <= 0)
        return;
    // The first frame reached the encoder: the start-side watchdog is done. It
    // stays armed through repeated sample ticks until a frame is really written,
    // which is what makes it catch a fetch loop that returns nothing.
    if (m_firstFrameTimer.isActive())
        m_firstFrameTimer.stop();
    qsizetype offset = 0;
    while (offset < encoded.size()) {
        const qint64 written = m_ffmpeg->write(encoded.constData() + offset,
                                                encoded.size() - offset);
        if (written <= 0)
            break;
        offset += written;
    }
    if (offset == encoded.size()) {
        m_framesWritten = target;
        m_lastPtsMs = pts;
    }
}

void GifRecorder::stop()
{
    if (m_state != Recording) {
        // fail() (not bare abort()): AppContext must get a signal so the QML
        // recording state refreshes; "cancelled" is filtered from toasts.
        if (m_state == Starting)
            fail(QStringLiteral("cancelled"));
        return;
    }
    // Stopped while paused: close the open span so its frozen tail (and the audio
    // that kept flowing under it) is excised like any other pause.
    if (m_paused) {
        m_pauseIntervals.append({m_pauseStartMs, m_elapsed.elapsed()});
        m_paused = false;
        emit pausedChanged();
    }
    m_state = Converting;
    m_sampler.stop();
    m_maxTimer.stop();
    m_elapsedTick.stop();
    emit converting();
    if (m_grabber) {
        // Detach and stop on a worker thread: pw_thread_loop_stop JOINS the
        // capture thread, and doing that on the GUI thread blocks the very
        // repaint that should show the "Encoding…" state. Once detached,
        // abort()/fail()/the destructor see m_grabber == nullptr and cannot
        // double-stop it; only the worker touches the object until its
        // deleteLater lands back on the GUI thread.
        IScreenGrabber *g = m_grabber;
        m_grabber = nullptr;
        g->disconnect(this);
        // Un-parent, or ~GifRecorder at app quit deletes the child on the GUI
        // thread while the worker is still inside g->stop() (use-after-free).
        g->setParent(nullptr);
        (void)QtConcurrent::run([g] {
            g->stop();
            QMetaObject::invokeMethod(g, "deleteLater", Qt::QueuedConnection);
        });
    }
    if (m_session) {
        m_session->disconnect(this);
        m_session->deleteLater();
        m_session = nullptr;
    }
    // Deleting the stream closes the native cast (KWin drops the node and its
    // "screen is being shared" indicator) - the portal-session equivalent.
    if (m_kwinStream) {
        m_kwinStream->disconnect(this);
        m_kwinStream->deleteLater();
        m_kwinStream = nullptr;
    }
    m_nativeStream = false;

    if (!m_ffmpeg) {
        fail(tr("Recording encoder is not running"));
        return;
    }
    for (QProcess *&pw : m_appAudio)
        FfmpegUtil::stopProcess(pw);
    m_appAudio.clear();
    stopClickCapture(); // release the libinput devices as soon as we stop drawing
    stopKeyCapture();
    m_ffmpeg->closeWriteChannel(); // EOF -> ffmpeg finalizes the file
    m_lastFrame.clear(); // don't pin a full raw frame through the whole conversion
    m_overlayFrame.clear(); // ditto for the overlay scratch copy
    // Watchdog: ffmpeg can wedge internally and never process the EOF - seen
    // in the field when the pulse @DEFAULT_MONITOR@ input stalled (PipeWire
    // link died): the -shortest sync queue waits for video timestamps that
    // will never come, stdin stops being read, closeWriteChannel() can never
    // drain, and the app sits in "Encoding…" forever while libpulse buffers
    // audio without bound (observed 5.3 GB RSS after 34 min). Progress-based,
    // not a fixed stop deadline: a legitimate slow flush (up to 192 MB of
    // backlog through a software encoder on a weak box) keeps bytesToWrite()
    // falling or the temp growing for minutes and must never be killed.
    m_stallBytes = -1;
    m_stallSize = -1;
    m_stallMs = 0;
    m_stopKillSent = false;
    m_stopWatchdog.start();
}

void GifRecorder::stopWatchdogTick()
{
    if (m_state != Converting || !m_ffmpeg
        || m_ffmpeg->state() == QProcess::NotRunning) {
        m_stopWatchdog.stop();
        return;
    }
    const qint64 bytes = m_ffmpeg->bytesToWrite();
    // The replay ring's %03d pattern names no real file - size() is then a
    // constant and the stall test rides on bytesToWrite alone.
    const qint64 size = QFileInfo(m_tempPath).size();
    if (bytes != m_stallBytes || size != m_stallSize) {
        m_stallBytes = bytes;
        m_stallSize = size;
        m_stallMs = 0;
        return;
    }
    static const int limitMs = [] {
        const int env = qEnvironmentVariableIntValue("UNISIC_STOP_STALL_MS");
        return env > 0 ? env : 25000;
    }();
    m_stallMs += m_stopWatchdog.interval();
    if (m_stallMs < limitMs)
        return;
    if (!m_stopKillSent) {
        // SIGKILL, not terminate(): the graceful path needs ffmpeg's scheduler
        // to notice a flag, and a wedged scheduler is exactly what we're
        // escaping. The killed encoder lands in the finished handler as
        // CrashExit, where the trailer-less temp is salvaged into a normal
        // conversion. The watchdog keeps ticking: if the SIGKILL'd child is
        // never reaped (D-state on a dead network mount), finished() never
        // fires and the second stage below is the only way out.
        qWarning() << "GifRecorder: encoder made no progress for" << m_stallMs
                   << "ms after stop (bytesToWrite" << bytes << ", temp" << size
                   << ") - killing it and salvaging the temp";
        m_stopKillSent = true;
        m_stallMs = 0; // restart the clock for the reap wait
        m_ffmpeg->kill();
        return;
    }
    // Second stage: the kill never got reaped. Detach the process and salvage
    // the temp directly. The QProcess stays parented but is NOT deleted -
    // ~QProcess would wait on the unreapable child and hang the GUI thread.
    qWarning() << "GifRecorder: killed encoder was never reaped - salvaging without it";
    m_stopWatchdog.stop();
    QProcess *orphan = m_ffmpeg;
    m_ffmpeg = nullptr;
    orphan->disconnect(this);
    m_audioCaptures.clear();
    if (m_output == Replay || QFileInfo(m_tempPath).size() <= 0) {
        fail(tr("Recording encoder hung and nothing could be salvaged"));
        return;
    }
    handOffSave();
}

bool GifRecorder::devFreezeEncoderForTest()
{
    if (!m_ffmpeg || m_ffmpeg->state() != QProcess::Running)
        return false;
    ::kill(pid_t(m_ffmpeg->processId()), SIGSTOP);
    return true;
}

void GifRecorder::saveInstantReplay()
{
    if (m_state != Recording || m_output != Replay || m_replayExporter)
        return;
    QDir ring(m_replayDir);
    QFileInfoList segments = ring.entryInfoList({QStringLiteral("segment-*.mkv")},
                                                QDir::Files, QDir::Time | QDir::Reversed);
    if (segments.size() < 2) {
        emit replayExportFailed(tr("Instant replay needs at least one completed segment"));
        return;
    }
    // The newest segment is still being written. COPY the completed files into
    // an independent snapshot before concatenating: a symlink (what QFile::link
    // makes on Unix) OR even a hard link is insufficient, because segment_wrap
    // reopens the ring names with O_TRUNC and rewrites the SAME inode - ffmpeg
    // would then read a truncated/mutating file. Only a byte copy isolates the
    // export from the live ring.
    segments.removeLast();
    const QString snapshot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                             + QStringLiteral("/unisic-replay-save-")
                             + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QDir().mkpath(snapshot);
    QStringList linked;
    int number = 0;
    for (const QFileInfo &source : std::as_const(segments)) {
        const QString target = snapshot + QStringLiteral("/%1.mkv").arg(number++, 4, 10, QLatin1Char('0'));
        if (QFile::copy(source.absoluteFilePath(), target))
            linked << target;
    }
    if (linked.isEmpty()) {
        QDir(snapshot).removeRecursively();
        emit replayExportFailed(tr("Could not snapshot the replay segments"));
        return;
    }
    QSaveFile concat(snapshot + QStringLiteral("/concat.txt"));
    if (!concat.open(QIODevice::WriteOnly)) {
        QDir(snapshot).removeRecursively();
        emit replayExportFailed(tr("Could not prepare the replay export"));
        return;
    }
    for (QString path : std::as_const(linked)) {
        path.replace(QLatin1Char('\''), QLatin1String("'\\''"));
        concat.write("file '" + path.toUtf8() + "'\n");
    }
    const QString concatPath = concat.fileName();
    if (!concat.commit()) {
        QDir(snapshot).removeRecursively();
        emit replayExportFailed(tr("Could not prepare the replay export"));
        return;
    }

    QString outDir = m_settings->videoSaveDirectory();
    QDir().mkpath(outDir);
    const QString stem = QStringLiteral("Unisic_Replay_%1")
                             .arg(QDateTime::currentDateTime().toString(
                                 QStringLiteral("yyyy-MM-dd_HH-mm-ss")));
    QString out = outDir + QLatin1Char('/') + stem + QStringLiteral(".mp4");
    for (int i = 1; QFileInfo::exists(out); ++i)
        out = outDir + QLatin1Char('/') + stem + QStringLiteral("-%1.mp4").arg(i);
    auto *process = new QProcess(this);
    m_replayExporter = process;
    m_replaySnapshotDir = snapshot;
    m_replayExportPath = out;
    const auto completed = std::make_shared<bool>(false);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this,
            [this, process, snapshot, out, completed](int code, QProcess::ExitStatus status) {
        if (*completed)
            return;
        *completed = true;
        const QString diagnostic = QString::fromUtf8(process->readAll()).trimmed();
        if (m_replayExporter == process)
            m_replayExporter = nullptr;
        process->deleteLater();
        QDir(snapshot).removeRecursively();
        m_replaySnapshotDir.clear();
        m_replayExportPath.clear();
        if (code != 0 || status != QProcess::NormalExit) {
            QFile::remove(out);
            emit replayExportFailed(diagnostic.isEmpty() ? tr("Instant replay export failed")
                                                          : diagnostic);
            return;
        }
        emit finished(out, /*fromInstantReplay=*/true);
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, snapshot, out, completed](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || *completed)
            return;
        *completed = true;
        if (m_replayExporter == process)
            m_replayExporter = nullptr;
        process->deleteLater();
        QFile::remove(out);
        QDir(snapshot).removeRecursively();
        m_replaySnapshotDir.clear();
        m_replayExportPath.clear();
        emit replayExportFailed(tr("Instant replay export failed"));
    });
    QStringList exportArgs{QStringLiteral("-y"), QStringLiteral("-nostats"),
                           QStringLiteral("-loglevel"), QStringLiteral("error"),
                           QStringLiteral("-f"), QStringLiteral("concat"),
                           QStringLiteral("-safe"), QStringLiteral("0"),
                           QStringLiteral("-i"), concatPath,
                           QStringLiteral("-c:v"), QStringLiteral("copy"),
                           QStringLiteral("-map"), QStringLiteral("0:v:0")};
    // Ring segments keep optional live audio as FLAC. MP4 does not support
    // FLAC portably, so only audio is converted; the already-encoded video
    // remains a zero-copy concat. Explicit maps: ffmpeg's default stream
    // selection would pick ONE audio stream and drop the rest.
    exportArgs << finalAudioArgs(/*webm=*/false, m_audioTrackTitles)
               << QStringLiteral("-movflags") << QStringLiteral("+faststart") << out;
    process->start(QStringLiteral("ffmpeg"), exportArgs);
}

QStringList GifRecorder::finalAudioArgs(bool webm, const QStringList &trackTitles)
{
    // EVERY audio stream travels into the shareable container, not just the
    // first: with separate tracks on, a `0:a:0` here would hand the user back a
    // file with the microphone missing. '?' keeps the map a no-op on a
    // recording made without sound.
    QStringList args{QStringLiteral("-map"), QStringLiteral("0:a?")};
    if (webm)
        args << QStringLiteral("-c:a") << QStringLiteral("libopus")
             << QStringLiteral("-b:a") << QStringLiteral("128k");
    else
        args << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    // MP4 does not carry the Matroska stream title, so the names are written
    // again on the way out. Verified with ffprobe: `title` lands as a `name`
    // tag and `handler_name` as the track handler, which is the one editors
    // read back - so both are set. A caller that has no names (the trimmer,
    // working on a finished file) passes none and ffmpeg's own metadata copy
    // carries whatever the input had.
    for (int i = 0; i < trackTitles.size(); ++i) {
        if (trackTitles.at(i).isEmpty())
            continue;
        args << QStringLiteral("-metadata:s:a:%1").arg(i)
             << QStringLiteral("title=%1").arg(trackTitles.at(i))
             << QStringLiteral("-metadata:s:a:%1").arg(i)
             << QStringLiteral("handler_name=%1").arg(trackTitles.at(i));
    }
    return args;
}

QStringList GifRecorder::audioEditArgs(bool webm, const QList<double> &gains)
{
    // Explicit per-track maps replace the blanket `0:a?`: a muted track is
    // simply not mapped, and `-filter:a:N` addresses OUTPUT audio streams, so
    // the filter index counts the kept tracks, not the source ones. Stream
    // metadata (the track titles) rides along on ffmpeg's default per-stream
    // metadata copy.
    QStringList args;
    int kept = 0;
    for (int i = 0; i < gains.size(); ++i) {
        const double gain = gains.at(i);
        if (gain < 0)
            continue;
        args << QStringLiteral("-map") << QStringLiteral("0:a:%1").arg(i);
        if (!qFuzzyCompare(gain, 1.0))
            args << QStringLiteral("-filter:a:%1").arg(kept)
                 << QStringLiteral("volume=%1").arg(QString::number(gain, 'f', 3));
        ++kept;
    }
    if (kept == 0)
        return args;    // every track muted: the file goes out video-only
    if (webm)
        args << QStringLiteral("-c:a") << QStringLiteral("libopus")
             << QStringLiteral("-b:a") << QStringLiteral("128k");
    else
        args << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    return args;
}

QStringList GifRecorder::audioRemixArgs(bool webm, const QList<double> &gains, int mixTrack,
                                        const QString &mixTitle)
{
    // The gains are per input stream like audioEditArgs, but the mix track's
    // own entry is ignored: its replacement is amix of the kept stems, each
    // attenuated INSIDE the graph. The same source streams are also mapped
    // directly as the stems (legal: an input stream may feed -filter_complex
    // and be -map'ped in one command), with -filter:a:N carrying the same
    // gain - N counts OUTPUT audio streams, and stream 0 is the rebuilt mix.
    QStringList filters, legs;
    for (int i = 0; i < gains.size(); ++i) {
        if (i == mixTrack || gains.at(i) < 0)
            continue;
        filters << QStringLiteral("[0:a:%1]volume=%2[s%3]")
                       .arg(i).arg(QString::number(gains.at(i), 'f', 3)).arg(legs.size());
        legs << QStringLiteral("[s%1]").arg(legs.size());
    }
    if (legs.isEmpty())
        return {};      // every stem muted: the file goes out video-only
    filters << legs.join(QString())
                   + QStringLiteral("amix=inputs=%1:duration=longest:normalize=0[remix]")
                         .arg(legs.size());
    QStringList args{QStringLiteral("-filter_complex"), filters.join(QLatin1Char(';')),
                     QStringLiteral("-map"), QStringLiteral("[remix]"),
                     // Filtered streams inherit no source metadata; both title
                     // forms for the same reason finalAudioArgs writes both.
                     QStringLiteral("-metadata:s:a:0"),
                     QStringLiteral("title=%1").arg(mixTitle),
                     QStringLiteral("-metadata:s:a:0"),
                     QStringLiteral("handler_name=%1").arg(mixTitle)};
    int out = 1;
    for (int i = 0; i < gains.size(); ++i) {
        if (i == mixTrack || gains.at(i) < 0)
            continue;
        args << QStringLiteral("-map") << QStringLiteral("0:a:%1").arg(i);
        if (!qFuzzyCompare(gains.at(i), 1.0))
            args << QStringLiteral("-filter:a:%1").arg(out)
                 << QStringLiteral("volume=%1").arg(QString::number(gains.at(i), 'f', 3));
        ++out;
    }
    if (webm)
        args << QStringLiteral("-c:a") << QStringLiteral("libopus")
             << QStringLiteral("-b:a") << QStringLiteral("128k");
    else
        args << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    return args;
}

// The select/setpts expressions pauseExciseArgs and SaveJob both need. Kept in
// one place so the lossless excise pass and the one-pass excise of an already
// encoded (fast-save) recording cut exactly the same spans.
static QPair<QString, QString> pauseExciseExpressions(
    const QList<QPair<qint64, qint64>> &intervalsMs)
{
    // keep = a frame/sample whose timestamp is NOT inside any paused [t0,t1]
    // wall-clock span. Cutting the SAME ranges from video and audio preserves
    // their sync (both shift back by the cut length); setpts/asetpts restamp the
    // survivors onto a gapless timeline, so the container duration is the
    // recorded (un-paused) length. Commas inside the expression are protected by
    // the surrounding single quotes (there is no shell - ffmpeg sees them raw).
    QStringList inside;
    QStringList shifts;
    for (const auto &iv : intervalsMs) {
        if (iv.second <= iv.first)
            continue;
        const double startSec = iv.first / 1000.0;
        const double endSec = iv.second / 1000.0;
        const double durSec = endSec - startSec;
        inside << QStringLiteral("between(t,%1,%2)")
                      .arg(startSec, 0, 'f', 3)
                      .arg(endSec, 0, 'f', 3);
        shifts << QStringLiteral("%1/TB*gte(T,%2)")
                      .arg(durSec, 0, 'f', 3)
                      .arg(endSec, 0, 'f', 3);
    }
    const QString keep = inside.isEmpty()
                             ? QStringLiteral("1")
                             : QStringLiteral("not(%1)").arg(inside.join(QLatin1Char('+')));
    return {keep, shifts.join(QLatin1Char('+'))};
}

QString GifRecorder::pauseExciseVideoFilter(const QList<QPair<qint64, qint64>> &intervalsMs)
{
    const QPair<QString, QString> expr = pauseExciseExpressions(intervalsMs);
    return expr.second.isEmpty()
               ? QStringLiteral("select='%1',setpts=PTS-STARTPTS").arg(expr.first)
               : QStringLiteral("select='%1',setpts='PTS-STARTPTS-(%2)'")
                     .arg(expr.first, expr.second);
}

QString GifRecorder::pauseExciseAudioFilter(const QList<QPair<qint64, qint64>> &intervalsMs)
{
    const QPair<QString, QString> expr = pauseExciseExpressions(intervalsMs);
    return expr.second.isEmpty()
               ? QStringLiteral("aselect='%1',asetpts=PTS-STARTPTS").arg(expr.first)
               : QStringLiteral("aselect='%1',asetpts='PTS-STARTPTS-(%2)'")
                     .arg(expr.first, expr.second);
}

QStringList GifRecorder::pauseExciseArgs(const QString &input, const QString &output,
                                         const QList<QPair<qint64, qint64>> &intervalsMs,
                                         bool hasAudio)
{
    const QString vf = pauseExciseVideoFilter(intervalsMs);
    const QString af = pauseExciseAudioFilter(intervalsMs);
    QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-i"), input,
                     QStringLiteral("-map"), QStringLiteral("0:v:0"),
                     QStringLiteral("-vf"), vf};
    // Re-encode losslessly with the same RGB codec the intermediate used, so the
    // final conversion is bit-for-bit unaffected by the excise pass.
    const QSet<QString> &encoders = FfmpegUtil::encoders();
    if (encoders.contains(QStringLiteral("libx264rgb")) || encoders.isEmpty())
        args << QStringLiteral("-c:v") << QStringLiteral("libx264rgb")
             << QStringLiteral("-preset") << QStringLiteral("ultrafast")
             << QStringLiteral("-qp") << QStringLiteral("0");
    else if (encoders.contains(QStringLiteral("utvideo")))
        args << QStringLiteral("-c:v") << QStringLiteral("utvideo");
    else
        args << QStringLiteral("-c:v") << QStringLiteral("ffv1");
    // 0:a? = EVERY audio stream: with separate tracks a `0:a:0` here would
    // silently drop the microphone from any recording that was paused.
    if (hasAudio)
        args << QStringLiteral("-map") << QStringLiteral("0:a?")
             << QStringLiteral("-af") << af
             << QStringLiteral("-c:a") << QStringLiteral("flac");
    args << output;
    return args;
}

// One place that turns a resolved encoder name into ffmpeg's video arguments,
// used by BOTH the real conversion and the speed probe below. They must agree:
// a probe that times different arguments would pick the wrong encoder.
//
// An encoder that is not usable here (a hand-edited config naming VAAPI on a
// machine without it) falls through to software, exactly as the old inline
// chain did. HEVC returns an empty list when nothing can encode it, so the
// caller can fall back to H.264 instead of failing the save.
QStringList GifRecorder::videoEncoderArgs(Output output, const QString &encoder, int crf,
                                          bool hevc)
{
    if (output == GifRecorder::WebM) {
        if (encoder == QLatin1String("av1-nvenc")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("av1-nvenc"))) {
            // -cq shares the 0-51 CRF scale; at 20 measured SSIM 0.9996 (above
            // VP9's 0.9984 at the same setting), file +18%. AV1 VAAPI is
            // deliberately NOT wired as a sibling: no hardware here to verify its
            // quality mapping on, and VAAPI listings lie (vp9_vaapi precedent).
            return {QStringLiteral("-c:v"), QStringLiteral("av1_nvenc"),
                    QStringLiteral("-preset"), QStringLiteral("p4"),
                    QStringLiteral("-cq"), QString::number(crf),
                    QStringLiteral("-b:v"), QStringLiteral("0"),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
        }
        // Without -deadline/-cpu-used libvpx-vp9 defaults to good/cpu-used 0,
        // i.e. 0.1-0.3x realtime - minutes of conversion for a 1-minute clip.
        // Re-tuning on a 16-thread box (30 s 1440p clip): cpu-used 5..8 and
        // tile-columns 0..3 all land within noise (19-22 s) - libvpx plateaus
        // near 4 cores here, so there is nothing further to win in these knobs.
        //
        // deadline=realtime + cpu-used 5, measured on an 11 s 1440p clip:
        // 14.5 s -> 4.8 s, SSIM 0.99866 -> 0.99844 (invisible), file +15%.
        // Do NOT "improve" this to cpu-used 6 with deadline=good: that is
        // reproducibly 2.4x SLOWER than cpu-used 4, not faster.
        // There is no usable VP9 hardware path to fall back on either - a
        // listed vp9_vaapi failed to encode at all on the box this was
        // tuned on (AV1 NVENC above is the only hardware WebM escape).
        return {QStringLiteral("-c:v"), QStringLiteral("libvpx-vp9"),
                QStringLiteral("-crf"), QString::number(crf),
                QStringLiteral("-b:v"), QStringLiteral("0"),
                QStringLiteral("-deadline"), QStringLiteral("realtime"),
                QStringLiteral("-cpu-used"), QStringLiteral("5"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                QStringLiteral("-row-mt"), QStringLiteral("1")};
    }

    // x265's CRF scale sits about two steps below x264's at equal quality
    // (measured 4K60: x265 crf 22 SSIM 0.98527 against x264 crf 20 0.98544), so
    // the same quality percent maps to a slightly higher HEVC CRF. Without the
    // offset, choosing HEVC would just buy a bigger file at higher quality.
    const int q = hevc ? qBound(0, crf + 2, 51) : crf;
    // Media Foundation exposes a 0-100 quality knob instead of a CRF; invert and
    // clamp it so the quality slider keeps moving in the right direction.
    const int mfQuality = qBound(0, 100 - q * 2, 100);

    if (hevc) {
        if (encoder == QLatin1String("hevc-vaapi")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("hevc-vaapi"))) {
            return {QStringLiteral("-vaapi_device"), QStringLiteral("/dev/dri/renderD128"),
                    QStringLiteral("-vf"), QStringLiteral("format=nv12,hwupload"),
                    QStringLiteral("-c:v"), QStringLiteral("hevc_vaapi"),
                    QStringLiteral("-qp"), QString::number(q)};
        }
        if (encoder == QLatin1String("hevc-nvenc")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("hevc-nvenc"))) {
            return {QStringLiteral("-c:v"), QStringLiteral("hevc_nvenc"),
                    QStringLiteral("-preset"), QStringLiteral("p4"),
                    QStringLiteral("-cq"), QString::number(q),
                    QStringLiteral("-b:v"), QStringLiteral("0"),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
        }
        if (encoder == QLatin1String("hevc-qsv")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("hevc-qsv"))) {
            return {QStringLiteral("-c:v"), QStringLiteral("hevc_qsv"),
                    QStringLiteral("-global_quality"), QString::number(q),
                    QStringLiteral("-pix_fmt"), QStringLiteral("nv12")};
        }
        if (encoder == QLatin1String("hevc-amf")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("hevc-amf"))) {
            return {QStringLiteral("-c:v"), QStringLiteral("hevc_amf"),
                    QStringLiteral("-quality"), QStringLiteral("balanced"),
                    QStringLiteral("-rc"), QStringLiteral("cqp"),
                    QStringLiteral("-qp_i"), QString::number(q),
                    QStringLiteral("-qp_p"), QString::number(q),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
        }
        if (encoder == QLatin1String("hevc-mf")
            && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("hevc-mf"))) {
            return {QStringLiteral("-c:v"), QStringLiteral("hevc_mf"),
                    QStringLiteral("-rate_control"), QStringLiteral("quality"),
                    QStringLiteral("-quality"), QString::number(mfQuality),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
        }
        if (FfmpegUtil::encoderUsable(QStringLiteral("libx265"))) {
            return {QStringLiteral("-c:v"), QStringLiteral("libx265"),
                    QStringLiteral("-preset"), QStringLiteral("veryfast"),
                    QStringLiteral("-crf"), QString::number(q),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
        }
        return {}; // asked for HEVC, nothing here can encode it
    }

    if (encoder == QLatin1String("vaapi")
        && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("vaapi"))) {
        const int qp = qBound(1, crf, 40);
        return {QStringLiteral("-vaapi_device"), QStringLiteral("/dev/dri/renderD128"),
                QStringLiteral("-vf"), QStringLiteral("format=nv12,hwupload"),
                QStringLiteral("-c:v"), QStringLiteral("h264_vaapi"),
                QStringLiteral("-qp"), QString::number(qp)};
    }
    if (encoder == QLatin1String("nvenc")
        && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("nvenc"))) {
        return {QStringLiteral("-c:v"), QStringLiteral("h264_nvenc"),
                QStringLiteral("-preset"), QStringLiteral("p4"),
                QStringLiteral("-cq"), QString::number(crf),
                QStringLiteral("-b:v"), QStringLiteral("0"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    }
    if (encoder == QLatin1String("qsv")
        && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("qsv"))) {
        return {QStringLiteral("-c:v"), QStringLiteral("h264_qsv"),
                QStringLiteral("-global_quality"), QString::number(crf),
                QStringLiteral("-pix_fmt"), QStringLiteral("nv12")};
    }
    if (encoder == QLatin1String("amf")
        && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("amf"))) {
        return {QStringLiteral("-c:v"), QStringLiteral("h264_amf"),
                QStringLiteral("-quality"), QStringLiteral("balanced"),
                QStringLiteral("-rc"), QStringLiteral("cqp"),
                QStringLiteral("-qp_i"), QString::number(crf),
                QStringLiteral("-qp_p"), QString::number(crf),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    }
    if (encoder == QLatin1String("mf")
        && FfmpegUtil::hardwareEncoderAvailable(QStringLiteral("mf"))) {
        return {QStringLiteral("-c:v"), QStringLiteral("h264_mf"),
                QStringLiteral("-rate_control"), QStringLiteral("quality"),
                QStringLiteral("-quality"), QString::number(mfQuality),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    }
    if (encoder != QLatin1String("libopenh264")
        && (FfmpegUtil::encoders().contains(QStringLiteral("libx264"))
            || FfmpegUtil::encoders().isEmpty())) {
        return {QStringLiteral("-c:v"), QStringLiteral("libx264"),
                QStringLiteral("-preset"), QStringLiteral("veryfast"),
                QStringLiteral("-crf"), QString::number(crf),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    }
    // No GPL x264 (or explicitly asked): OpenH264. It has no CRF mode, so
    // approximate the quality setting with a bitrate.
    const int mbps = qBound(2, (51 - crf) / 3, 16);
    return {QStringLiteral("-c:v"), QStringLiteral("libopenh264"),
            QStringLiteral("-b:v"), QStringLiteral("%1M").arg(mbps),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
}


namespace {

// How long `encoder` needs for the first `seconds` of the REAL intermediate.
// Returns -1 when the encoder refuses the job (a listed-but-broken driver).
qint64 probeEncoderMs(const QString &input, GifRecorder::Output output,
                      const QString &encoder, int crf, bool hevc, double seconds)
{
    const QStringList args = QStringList{
        QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"), QStringLiteral("-y"),
        QStringLiteral("-i"), input,
        QStringLiteral("-t"), QString::number(seconds, 'f', 3),
        QStringLiteral("-map"), QStringLiteral("0:v:0"),
        QStringLiteral("-an")}
        + GifRecorder::videoEncoderArgs(output, encoder, crf, hevc)
        + QStringList{QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")};

    QProcess probe;
    probe.setProcessChannelMode(QProcess::MergedChannels);
    QElapsedTimer timer;
    timer.start();
    probe.start(QStringLiteral("ffmpeg"), args);
    if (!probe.waitForFinished(120000)) {
        probe.kill();
        probe.waitForFinished(2000);
        return -1;
    }
    if (probe.exitStatus() != QProcess::NormalExit || probe.exitCode() != 0) {
        qInfo().noquote() << "GifRecorder: encoder speed probe refused" << encoder << "-"
                          << QString::fromUtf8(probe.readAll()).right(300).trimmed();
        return -1;
    }
    return timer.elapsed();
}

// "Automatic" must pick the FASTEST usable encoder, not the first one that
// merely works. Measured necessity: on an AMD iGPU h264_vaapi encodes 4K at
// ~0.8x realtime, 2.6x SLOWER than libx264 veryfast, and the old
// first-working-hardware rule made every 4K save slower on such a machine.
//
// The probe runs on a few seconds of the real intermediate, so resolution,
// content and filters all count. The answer is cached per resolution, codec and
// candidate set: one session pays for it once, and the cached answer also
// covers later short clips.
} // namespace

QString GifRecorder::fastestVideoEncoder(const QString &input, Output output,
                                         const QSize &size, const QStringList &candidates,
                                         int crf, bool hevc, qint64 durationMs)
{
    // Software is always the last candidate: it is the fallback, and hardware
    // has to beat it clearly before it is preferred.
    const QString software = candidates.isEmpty() ? QStringLiteral("software")
                                                  : candidates.last();
    if (candidates.size() < 2)
        return software;

    const QString key = QStringLiteral("%1x%2|%3|%4|%5")
                            .arg(size.width())
                            .arg(size.height())
                            .arg(int(output))
                            .arg(hevc ? 1 : 0)
                            .arg(candidates.join(QLatin1Char(',')));
    {
        QMutexLocker lock(&g_encoderProbeMutex);
        const auto it = g_encoderProbeCache.constFind(key);
        if (it != g_encoderProbeCache.constEnd())
            return *it;
    }

    // Nothing to win on a clip this short, and the probe would cost more than
    // the difference: keep today's preference order until a longer clip has
    // measured this resolution.
    if (durationMs < 5000)
        return candidates.first();

    // 1 s for a 4 s clip, 3 s from 12 s up: long enough for the encoder's
    // steady state to dominate process start-up, short enough to stay noise.
    const double probeSeconds = qBound(1.0, durationMs / 4000.0, 3.0);
    QList<QPair<QString, qint64>> measured;
    for (const QString &candidate : candidates) {
        measured.append(
            {candidate, probeEncoderMs(input, output, candidate, crf, hevc, probeSeconds)});
    }

    qint64 softwareMs = -1;
    for (const auto &m : measured) {
        if (m.first == software)
            softwareMs = m.second;
    }
    QString winner = software;
    if (softwareMs > 0) {
        for (const auto &m : measured) {
            if (m.first == software || m.second <= 0)
                continue;
            // 15% headroom: a short probe is noisy, and an encoder that only
            // ties is not worth changing the output for.
            if (m.second * 100 < softwareMs * 85) {
                winner = m.first;
                break;
            }
        }
    } else {
        // The software probe itself failed; take the fastest candidate left.
        qint64 best = -1;
        for (const auto &m : measured) {
            if (m.second > 0 && (best < 0 || m.second < best)) {
                best = m.second;
                winner = m.first;
            }
        }
    }

    QStringList report;
    for (const auto &m : measured)
        report << QStringLiteral("%1=%2ms").arg(m.first).arg(m.second);
    qInfo().noquote() << "GifRecorder: encoder speed probe"
                      << QStringLiteral("(%1x%2, %3 s of the real file)")
                             .arg(size.width()).arg(size.height())
                             .arg(probeSeconds, 0, 'f', 1)
                      << report.join(QLatin1Char(' ')) << "->" << winner;

    {
        QMutexLocker lock(&g_encoderProbeMutex);
        g_encoderProbeCache.insert(key, winner);
        g_measuredVideoEncoder = winner;
    }
    return winner;
}

void GifRecorder::handOffSave()
{
    SaveJob::Spec spec;
    spec.output = m_output;
    spec.input = m_tempPath;
    spec.outputPath = m_outPath;
    spec.audioTitles = m_audioTrackTitles;
    spec.encoderChoice = m_settings->videoEncoder();
    spec.hasAudio = m_hasAudio;
    spec.hevc = m_output == Mp4 && m_settings->videoCodec() == QLatin1String("hevc");
    spec.copyOnly = m_liveEncode;
    spec.encoderId = m_liveEncoder;
    spec.qualityPercent = m_settings->videoQualityPercent();
    spec.gifQuality = m_settings->gifQuality();
    spec.fps = m_fps;
    spec.size = m_encodeSize;
    spec.videoMs = qMax<qint64>(0, m_lastPtsMs);
    // The paused spans are on m_elapsed, which starts with the process; the
    // file starts at the first sampled frame (see sampleFrame), later.
    const qint64 origin = qMax<qint64>(0, m_videoOriginMs);
    for (const auto &iv : std::as_const(m_pauseIntervals)) {
        if (iv.second > origin)
            spec.pauseSpansMs.append({qMax<qint64>(0, iv.first - origin), iv.second - origin});
    }
    auto *job = new SaveJob(spec, this);
    connect(job, &SaveJob::progress, this, &GifRecorder::convertProgress);
    connect(job, &SaveJob::warning, this, &GifRecorder::warning);
    connect(job, &SaveJob::finished, this, [this, job](const QString &path) {
        finishSave(job);
        emit finished(path);
    });
    connect(job, &SaveJob::failed, this, [this, job](const QString &message) {
        finishSave(job);
        emit failed(message);
    });
    m_saves.append(job);
    cleanup(); // Idle again; the job holds its own copies of the paths
    emit saveStateChanged();
    pumpSaves();
}

void GifRecorder::pumpSaves()
{
    if (m_activeSave || m_saves.isEmpty())
        return;
    m_activeSave = m_saves.first();
    // A queued save starts with a blank bar; its first timestamp fills it.
    emit convertProgress(-1, -1);
    m_activeSave->start();
}

void GifRecorder::finishSave(SaveJob *job)
{
    m_saves.removeAll(job);
    if (m_activeSave == job)
        m_activeSave = nullptr;
    job->deleteLater();
    // Tell the app about the queue first: a new recording may begin while later
    // jobs are still queued, and the converting flag must stay on until the
    // LAST one is done.
    emit saveStateChanged();
    pumpSaves();
}

void GifRecorder::abort()
{
    m_sampler.stop();
    m_maxTimer.stop();
    m_elapsedTick.stop();
    m_stopWatchdog.stop();
    stopClickCapture();
    stopKeyCapture();
    if (m_grabber) {
        m_grabber->stop();
        m_grabber->deleteLater();
        m_grabber = nullptr;
    }
    // fail() (and thus abort()) can run inside a ScreenCastSession signal
    // emission - deleting the sender there is UB, so defer.
    if (m_session) {
        m_session->disconnect(this);
        m_session->deleteLater();
        m_session = nullptr;
    }
    // Same deferred-delete rule: closing the wl stream object ends the cast.
    if (m_kwinStream) {
        m_kwinStream->disconnect(this);
        m_kwinStream->deleteLater();
        m_kwinStream = nullptr;
    }
    m_nativeStream = false;
    QStringList doomed = m_audioFifoPaths;
    if (!m_tempPath.isEmpty())
        doomed << m_tempPath;
    // Aborting mid-conversion leaves a truncated file in the save directory.
    if (m_state == Converting && !m_outPath.isEmpty())
        doomed << m_outPath;
    // Every stop gets the whole list: whichever process exits last finds
    // nothing holding the files any more, whatever order they die in.
    FfmpegUtil::stopProcess(m_ffmpeg, doomed);
    m_audioCaptures.clear();
    for (QProcess *&pw : m_appAudio)
        FfmpegUtil::stopProcess(pw, doomed);
    m_appAudio.clear();
    // The stop drops the exporter's own finished handler, which owned its
    // snapshot copy and half-written output, so they go once that ffmpeg is
    // gone: Windows refuses to delete a file it still holds.
    QProcess *exporter = m_replayExporter;
    FfmpegUtil::stopProcess(m_replayExporter, doomed);
    if (exporter) {
        QObject::connect(exporter, &QObject::destroyed,
                         [out = m_replayExportPath, snapshot = m_replaySnapshotDir] {
                             if (!out.isEmpty())
                                 QFile::remove(out);
                             if (!snapshot.isEmpty())
                                 QDir(snapshot).removeRecursively();
                         });
        m_replayExportPath.clear();
        m_replaySnapshotDir.clear();
    }
    cleanup();
}

void GifRecorder::cleanup()
{
    m_state = Idle;
    m_firstFrameTimer.stop();
    // Return the exposed pause state to un-paused on EVERY termination (a fail()
    // while paused reaches here via abort() without going through togglePause),
    // so recordingPaused() can't report a stale "paused" after we go Idle.
    if (m_paused) {
        m_paused = false;
        emit pausedChanged();
    }
    m_pauseStartMs = 0;
    m_pausedTotalMs = 0;
    m_maxRemainingMs = 0;
    m_pauseIntervals.clear();
    m_liveEncode = false;
    m_liveEncoder.clear();
    m_tempPath.clear();
    m_outPath.clear();
    for (const QString &fifo : std::as_const(m_audioFifoPaths))
        QFile::remove(fifo);
    // Never delete an in-flight replay export's inputs/output: the Replay stop
    // path reaches cleanup() via the segment-muxer finished handler while a Save
    // may still be running. Its own finished/errorOccurred handlers own the
    // snapshot dir + output file; only reclaim them here when no exporter is live.
    if (!m_replayExporter) {
        if (!m_replayExportPath.isEmpty())
            QFile::remove(m_replayExportPath);
        if (!m_replaySnapshotDir.isEmpty())
            QDir(m_replaySnapshotDir).removeRecursively();
        m_replayExportPath.clear();
        m_replaySnapshotDir.clear();
    }
    m_audioFifoPaths.clear();
    if (!m_replayDir.isEmpty())
        QDir(m_replayDir).removeRecursively();
    m_replayDir.clear();
    m_encodeCrop = {};
    m_encodeSize = {};
    m_targetScreen = nullptr;
    m_hasAudio = false;
    m_audioTrackTitles.clear();
    m_lastFrame.clear();
    m_elapsed.invalidate();
    emit elapsedChanged();
}

void GifRecorder::fail(const QString &msg)
{
    // Single-fire: a streamError/formatReady queued from the PipeWire thread
    // just before abort() is still delivered after it (disconnect/deleteLater
    // don't cancel already-posted queued calls) - without this guard a cancel
    // during Starting could re-enter here and emit a second failed().
    if (m_state == Idle)
        return;
    qWarning() << "GifRecorder:" << msg;
    abort();
    emit failed(msg);
}
