#pragma once
#include <QObject>
#include <QRect>
#include <QTimer>
#include <QElapsedTimer>
#include <QProcess>
#include <QPointer>
#include <QFutureWatcher>
#include <QList>
#include <functional>
#include <memory>
#include <vector>

#include "AudioCapture.h"
#include "CursorOverlayPainter.h"
#include "CursorSmoother.h"
#include "KeystrokeOverlayPainter.h"
#include "RecordingTarget.h"

class ScreenCastSession;
class SaveJob;
class IScreenGrabber;
class PipeWireGrabber;
class ClickCapture;
class KeyCapture;
class Settings;
class QScreen;
class KWinScreencasting;
class KWinScreencastStream;

// GIF (and MP4) screen recording:
//   portal ScreenCast -> PipeWireGrabber (latest frame) -> fixed-FPS sampler
//   -> ffmpeg #1 (rawvideo stdin -> lossless temp .mkv)
//   -> on stop: ffmpeg #2 (palettegen/paletteuse two-pass -> .gif)
// Region recording records the full monitor stream and crops in ffmpeg.
//
// On KWin (with the zkde_screencast interface granted by the installed desktop
// file) the portal is skipped entirely - the app names the source itself (Spectacle's
// model): Screen streams the monitor under the cursor (or the explicit
// target), Region gets a compositor-side cropped stream (no ffmpeg crop),
// Window resolves a uuid via KWin's interactive picker. No share dialog, no
// restore tokens. Any native-path failure falls back to the portal, mirroring
// KWinScreenShot2 -> PortalScreenshot for stills.
class GifRecorder : public QObject
{
    Q_OBJECT
public:
    enum Output { Gif, Mp4, WebM, Replay };
    // The source kind itself lives in RecordingTarget.h, because a target is
    // resolved before a recorder exists (the picker, the tray, the hotkeys all
    // name a source). The alias keeps GifRecorder::SourceType reading the same.
    using SourceType = RecordSource;

    explicit GifRecorder(Settings *settings, QObject *parent = nullptr);
    ~GifRecorder() override;

    bool recording() const { return m_state != Idle; }
    // A save job is queued or encoding, even though capture may be Idle: a NEW
    // recording is allowed while this is true. convertingMedia() is the narrower
    // window in which the recorder itself is still closing out a capture.
    bool saving() const { return !m_saves.isEmpty(); }
    bool convertingMedia() const { return m_state == Converting; }
    SourceType sourceType() const { return m_source; } // valid while recording
    bool instantReplayActive() const { return m_state != Idle && m_output == Replay; }
    // Pause/resume: the frame sampler keeps writing (frozen) frames and audio
    // keeps flowing so the intermediate stays A/V-synced through the gap; the
    // paused wall-clock spans are excised from BOTH streams before conversion.
    // Not offered for instant replay (the ring records continuously).
    bool paused() const { return m_paused; }
    bool canPause() const { return m_state == Recording && m_output != Replay; }
    void togglePause();
    int elapsedSeconds() const;
    // Encoder probes and the GIF palette filters live in unisic-kit's
    // FfmpegUtil (media/FfmpegUtil.h) - shared with Unisic Studio.
    // videoEncoder(), with "auto" resolved to a working hardware encoder or
    // software.
    QString resolvedVideoEncoder() const;
    // ffmpeg video-encoder arguments for one resolved encoder. Shared by the
    // real conversion, the speed probe and the dev/smoke harness, so the
    // command that gets timed, the command that writes the file and the
    // command the test runs are the same one. Empty when `encoder` cannot
    // encode the requested codec here (HEVC with no HEVC encoder).
    static QStringList videoEncoderArgs(Output output, const QString &encoder, int crf,
                                        bool hevc);
    // Picks the fastest usable encoder for a finished intermediate by probing
    // the candidates on the real file (see SaveJob). Cached per resolution,
    // codec and candidate set for the life of the process. Public for SaveJob.
    static QString fastestVideoEncoder(const QString &input, Output output, const QSize &size,
                                       const QStringList &candidates, int crf, bool hevc,
                                       qint64 durationMs);
    // ffmpeg args that excise the given paused wall-clock spans (ms) from `input`
    // into `output`, cutting the SAME ranges from video and audio so they stay
    // synced. Public so the dev/smoke harness exercises the exact filtergraph.
    // Audio args for the shareable container (MP4/WebM), shared by the
    // recorder's own conversion, the instant-replay export and the trimmer:
    // every recorded track is mapped, and optional per-track names are written
    // in the two forms MP4 needs. Public so the dev/smoke harness runs the
    // exact same arguments.
    static QStringList finalAudioArgs(bool webm, const QStringList &trackTitles = {});
    // Trimmer variant of the audio args: one gain per input audio stream, in
    // stream order. Negative = drop the track, 1.0 = unchanged, anything else
    // becomes a volume filter (which forces the audio re-encode either way).
    // Public for the same dev/smoke reason as finalAudioArgs.
    static QStringList audioEditArgs(bool webm, const QList<double> &gains);
    // Same, for a recording whose track `mixTrack` is the recorder's own mix
    // of the others: the original mix is dropped and REBUILT by amixing the
    // kept stems at their edited gains, so a stem edit is audible in the one
    // track players actually play. The rebuilt mix is output track 1 (named
    // mixTitle), the edited stems follow.
    static QStringList audioRemixArgs(bool webm, const QList<double> &gains, int mixTrack,
                                      const QString &mixTitle);
    static QStringList pauseExciseArgs(const QString &input, const QString &output,
                                       const QList<QPair<qint64, qint64>> &intervalsMs,
                                       bool hasAudio);
    // The select/setpts expressions pauseExciseArgs builds, exposed so SaveJob
    // can apply the same cut in ONE encode when the input is already encoded
    // (fast save). Video and audio must always be cut with the same spans.
    static QString pauseExciseVideoFilter(const QList<QPair<qint64, qint64>> &intervalsMs);
    static QString pauseExciseAudioFilter(const QList<QPair<qint64, qint64>> &intervalsMs);
    static int replaySegmentCount(int seconds)
    { return qBound(3, qBound(10, seconds, 600) / 2 + 2, 302); }

    // target: the ONE source this recording captures - a monitor, a region on
    // one, or a window (with a live id, or an empty id for the platform picker).
    // holdForCommit: negotiate the source immediately (so the GNOME share dialog
    // is resolved first), then emit armed() when the stream is live and WAIT -
    // encoding does not begin until commit() is called. The caller runs the
    // countdown / start cue in between, so nothing (no countdown number, no start
    // sound) lands in the recording.
    void start(Output output, const RecordingTarget &target, bool holdForCommit = false,
               qreal streamScale = 0);
    // Keystroke-badge colors (bg, text) resolved from the ACTIVE theme when key
    // capture starts. The Theme singleton lives in QML and the recorder cannot
    // reach it; a provider dodges the engine-vs-recorder construction order -
    // recording always starts long after the engine is up. Invalid colors from
    // the provider keep the built-in defaults.
    void setKeystrokeThemeProvider(std::function<QPair<QColor, QColor>()> provider)
    { m_keystrokeTheme = std::move(provider); }
    // Release a holdForCommit start: begin encoding now. No-op unless armed.
    void commit();
    // Stream size stashed at armed() (physical px). Lets the pre-recording
    // countdown scale its disc to a window recording's actual size.
    QSize armedStreamSize() const { return m_heldStreamSize; }
    void stop();     // finalize -> converting -> finished()
    // Dev harness only: SIGSTOPs the live recording encoder so a following
    // stop() exercises the stop-flush watchdog + temp-salvage path for real.
    bool devFreezeEncoderForTest();
    void abort();    // discard everything
    void saveInstantReplay();

signals:
    // Portal sharing approved and the stream is live, but encoding is HELD until
    // commit(). The UI runs the countdown / start cue on this, so the share
    // dialog is resolved BEFORE the countdown and nothing leaks into the file.
    void armed();
    void started();
    void converting();
    // The save queue changed (a job was handed off, finished or failed):
    // saving() is the new truth. AppContext turns it into the converting flag.
    void saveStateChanged();
    // Live progress of the save itself, 0-100 plus an estimate in ms (-1 when
    // there is nothing to base one on yet). Emitted only when the whole-number
    // percentage changes, so the GUI gets at most 100 updates per conversion.
    void convertProgress(int percent, qint64 etaMs);
    // fromInstantReplay: the file came out of the replay ring's export, not a
    // recording the user started and stopped. Both produce an .mp4, so the path
    // alone cannot tell them apart, and history categorizes them separately.
    void finished(const QString &filePath, bool fromInstantReplay = false);
    void failed(const QString &error);
    // A non-fatal problem the recording survived (an audio source that could
    // not be opened and was skipped). One message per recording at most.
    void warning(const QString &message);
    void replayExportFailed(const QString &error);
    void elapsedChanged();
    void pausedChanged();

private:
    enum State { Idle, Starting, Recording, Converting };

    void onStreamReady(int fd, uint nodeId, const QSize &size, const QPoint &pos);
    // Create the ScreenCast session with the (per-monitor) restore token; used
    // by start() and by the wrong-monitor retry in onStreamReady. Tries the
    // KWin-native path first (tryOpenKWinStream), then the portal.
    void openPortalSession();
    // KWin-native zkde_screencast: true = a stream was requested (or is being
    // resolved) and the portal must NOT be opened; false = unavailable here,
    // caller continues with the portal.
    bool tryOpenKWinStream();
    // Wire created/failed/closed of a requested native stream.
    void adoptKWinStream(KWinScreencastStream *stream);
    // Interactive KWin window pick (queryWindowInfo) -> stream_window(uuid).
    void openKWinWindowStream(uint cursorMode);
    // Resolve the requested cursor mode (Hidden/Embedded/Metadata wire value,
    // shared by the portal and the KWin protocol) and arm m_cursorOverlayActive.
    uint resolveCursorMode();
    // Attach the PipeWireGrabber to a negotiated stream. fd = the portal's
    // OpenPipeWireRemote fd, or -1 for the KWin-native path (default daemon).
    void attachStream(int fd, uint nodeId);
    // X11 session: skip the portal entirely and grab the target monitor with an
    // X11ShmGrabber (chosen at runtime when qApp is on the xcb QPA). The grabber
    // plays the role of the monitor stream, so beginEncoding/sampleFrame crop and
    // composite exactly as on the Wayland path.
    void openX11Session();
    // X11 window source: capture the window's top-level frame (title bar
    // included) through XComposite instead of the portal's picker.
    void openX11WindowSession();
    // Windows window source: capture the window through WGC. The item is the
    // visible frame (title bar included); other windows are not part of it.
    void openWindowsWindowSession();
    // Wire the shared grabber signals (formatReady/streamError/cursorShapeChanged)
    // and start the input-capture overlays. Backend-agnostic: both grabbers call
    // this before their own start(). Does NOT construct or start the grabber.
    void wireGrabber(IScreenGrabber *grabber);
    void beginEncoding(const QSize &streamSize);
    void sampleFrame();
    void startClickCapture();
    void stopClickCapture();
    void startKeyCapture();
    void stopKeyCapture();
    // Draws the pointer/halo/ripples and the keystroke badge into a copy of
    // `encoded` and returns it, or returns `encoded` untouched when there is
    // nothing to draw.
    QByteArray compositeCursorOverlay(const QByteArray &encoded, qint64 nowNs);
    // Build the SaveJob for the finished intermediate (paused spans included)
    // and hand the files over. Called by the encoder's finished handler and by
    // the stop-watchdog salvage, so both paths end in the same queue.
    void handOffSave();
    // Hand a finished capture to a SaveJob and go back to Idle; queued jobs run
    // one at a time so two saves never fight for the CPU. pumpSaves starts the
    // next one, finishSave removes a completed job and pumps.
    void pumpSaves();
    void finishSave(SaveJob *job);
    void cleanup();
    void fail(const QString &msg);
    void stopWatchdogTick();

    Settings *m_settings;
    bool m_holdForCommit = false; // wait for commit() before encoding
    bool m_armed = false;         // stream live, waiting for commit()
    bool m_committed = false;     // commit() received; encoding may proceed
    QSize m_heldStreamSize;       // stream size stashed while holding
    bool m_probeWarmed = false; // ffmpeg encoder probe kicked off once
    bool m_orphansSwept = false; // stale-temp sweep runs once, on first start()
    QFutureWatcher<void> m_probeWatcher; // gates beginEncoding until the probe warms
    ScreenCastSession *m_session = nullptr;
    IScreenGrabber *m_grabber = nullptr;
    QProcess *m_ffmpeg = nullptr;
    // Jobs that own their input and output. The active one is first in m_saves.
    QList<SaveJob *> m_saves;
    SaveJob *m_activeSave = nullptr;
    // One pw-record per application stream, each into its own FIFO (paths
    // below, same order). At most kMaxAppStreams of each.
    QList<QProcess *> m_appAudio;
    // System audio and microphone inputs of m_ffmpeg. Released once that
    // ffmpeg has exited, never at stop(): the encoder still reads them while
    // it drains, and an input ending early would cut the file (-shortest).
    std::vector<std::unique_ptr<AudioCapture>> m_audioCaptures;
    QTimer m_sampler;
    QTimer m_maxTimer;
    QElapsedTimer m_elapsed;
    QTimer m_elapsedTick;
    // Stop-flush watchdog (see stop()): kills a recording encoder whose drain
    // makes no progress, so a wedged ffmpeg can't hold "Encoding…" forever.
    QTimer m_stopWatchdog;
    // Start-side counterpart: fires when no frame reaches the encoder at all.
    QTimer m_firstFrameTimer;
    qint64 m_stallBytes = -1; // last observed bytesToWrite()
    qint64 m_stallSize = -1;  // last observed temp file size
    int m_stallMs = 0;        // how long both have been frozen
    bool m_stopKillSent = false; // stage 1 (SIGKILL) done; next stall = never-reaped child

    State m_state = Idle;
    Output m_output = Gif;
    // Fast save (opt-in): the final MP4 is written during capture with a
    // realtime hardware encoder, so Stop only remuxes. Empty/off means
    // the lossless intermediate path (software, WebM, GIF, VAAPI).
    bool m_liveEncode = false;
    QString m_liveEncoder;
    SourceType m_source = RecordSource::Screen;
    bool m_hasAudio = false; // audio captured into the temp (video only)
    // One name per recorded audio track, in stream order; empty when the
    // sources were mixed into one stream (which no single name describes).
    QStringList m_audioTrackTitles;
    bool m_paused = false;
    qint64 m_pauseStartMs = 0;   // m_elapsed.elapsed() when the current pause began
    qint64 m_pausedTotalMs = 0;  // accumulated paused wall-clock (excluded from the readout)
    qint64 m_maxRemainingMs = 0; // max-duration budget held across a pause
    QVector<QPair<qint64, qint64>> m_pauseIntervals; // completed [startMs,endMs] spans to excise
    int m_fps = 15;
    qint64 m_framesWritten = 0; // wall-clock pacing (see sampleFrame)
    qint64 m_videoOriginMs = -1; // m_elapsed of the first frame: t=0 of the file
    qint64 m_lastPtsMs = -1;     // last frame timestamp written (kept strictly rising)
    QRect m_crop;
    // Window source: the live id from the target (X11 window id / KWin uuid) and
    // the label it was shown under. Both are session-scoped; empty id = picker.
    QString m_windowId;
    QString m_windowLabel;
    QRect m_encodeCrop;
    QSize m_streamSize;
    QSize m_encodeSize;
    QPointer<QScreen> m_targetScreen;
    qreal m_streamScale = 0; // the overlay's real output scale, 0 = unknown
    bool m_monitorRetryDone = false; // one wrong-monitor self-heal per start()
    // A full-screen portal stream must be verified against the target monitor
    // only when the user named that monitor; with no explicit choice the share
    // dialog is the selector and its answer is authoritative.
    bool m_screenTokenVerified = false;
    // KWin-native screencast (zkde_screencast). m_kwinCast binds the global
    // once and is reused across recordings; m_kwinStream is per-recording.
    // m_nativeStream marks the active recording as native: Region streams
    // arrive pre-cropped (skip the ffmpeg crop + geometry checks) and the
    // grabber connects to the default PipeWire daemon (fd -1).
    KWinScreencasting *m_kwinCast = nullptr;
    KWinScreencastStream *m_kwinStream = nullptr;
    bool m_nativeStream = false;
    QByteArray m_lastFrame;
    quint64 m_lastSampledSeq = 0; // grabber seq of m_lastFrame (skip re-crop when unchanged)

    // Cursor overlay. Only live when the portal granted CursorMetadata: in that
    // mode the compositor stops painting the pointer into the stream, so
    // m_cursorOverlay is what puts it back - alongside the halo and ripples.
    // m_lastFrame stays CLEAN (the overlay is composited into a separate
    // buffer): it is the sample-and-hold source, and baking a halo into it
    // would freeze that halo in place on every held frame.
    bool m_cursorOverlayActive = false;
    CursorOverlayPainter m_cursorOverlay;
    CursorSmoother m_cursorSmoother;
    ClickCapture *m_clicks = nullptr;
    // Keystroke badge (screenkey-style). Independent of the cursor overlay:
    // it works in every cursor mode (the badge draws over the frame whether
    // the compositor embedded the pointer or not). Active only when the
    // setting is on AND libinput access was actually granted.
    bool m_keystrokeOverlayActive = false;
    KeystrokeOverlayPainter m_keystrokes;
    KeyCapture *m_keys = nullptr;
    std::function<QPair<QColor, QColor>()> m_keystrokeTheme;
    QByteArray m_overlayFrame;   // scratch buffer for the composited frame
    QString m_tempPath;
    QString m_outPath;
    QStringList m_audioFifoPaths;
    QString m_replayDir;
    QString m_replaySnapshotDir;
    QString m_replayExportPath;
    QProcess *m_replayExporter = nullptr;
};
