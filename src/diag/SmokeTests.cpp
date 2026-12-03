// The diagnostics half of AppContext: every devTest* action behind a button in
// the Settings Developer pane, every *Check() they share with the F8 smoke test,
// and runSmokeTest() itself. They are still AppContext members - this is a split
// of one 9300-line translation unit, not a change of API - so a new self-test is
// declared in AppContext.h next to its neighbours and defined HERE, not back in
// AppContext.cpp.
//
// Helpers used by both halves live in SmokeSupport.h. A helper only the tests use
// stays a file-static in this file.

#include "AppContext.h"
#include "capture/ScrollStitcher.h"
#include "capture/KWinWindowGeometry.h"
#include "unisic_build_date.h" // generated into the build dir (cmake/BuildDate.cmake)
#include "Settings.h"
#include "capture/CaptureManager.h"
#include "capture/KWinScreenShot2.h"
#include "capture/PortalRequest.h"
#include "overlay/OverlayController.h"
#include "upload/UploadManager.h"
#include "upload/FolderWatch.h"
#include "actions/ExternalActionRunner.h"
#include "history/HistoryStore.h"
#include "history/HistoryFilterModel.h"
#include "history/CaptureStats.h"
#include "history/CaptureStats.h"
#include "hotkeys/GlobalHotkeys.h"
#include "hotkeys/ShortcutFormat.h"
#include "diag/CrashHandler.h"
#include "diag/DiagLog.h"
#include "notify/NativeSound.h"
#include "translate/TranslationEngine.h"
#include "translate/TranslationModels.h"

#include <csignal>
#include <QWheelEvent>
#include <QTemporaryFile>
#include <QScopeGuard>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include "update/UpdateChecker.h"
#include "update/VersionCompare.h"
#include "hotkeys/PortalGlobalShortcuts.h"
#include "hotkeys/X11Hotkeys.h"
#include "record/X11ShmGrabber.h"
#include "record/X11WindowGrabber.h"
#include "record/WindowsWindowGrabber.h"
#include "capture/X11WindowList.h"
#include "capture/WindowsWindowList.h"
#include <QThread>
#include <QEventLoop>
#include "record/AudioCapture.h"
#include "record/GifRecorder.h"
#include "record/VideoQuality.h"
#include "media/FfmpegUtil.h"
#include "record/InputPermission.h"
#include "record/CursorOverlayPainter.h"
#include "record/KeystrokeOverlayPainter.h"
#include <linux/input-event-codes.h>
#include "capture/ScreenCastSession.h"
#include "capture/KWinScreencasting.h"
#include <QCursor>
#include "record/RecordBorderController.h"
#include "record/TrimController.h"
#include "editor/EditorSession.h"
#include "editor/ImageEffects.h"
#include "editor/WatermarkPreview.h"
#include "editor/BackgroundRemover.h"
#include "PreviewController.h"
#include "notify/NotifCard.h"
#include "notify/CaptureNotification.h"
#include "notify/DesktopNotifier.h"
#include "notify/NotificationInhibitor.h"
#include "notify/LayerShellNotifier.h"
#include <LayerShellQt/window.h>
#include <QMargins>
#include "theme/ThemeController.h"
#include "theme/ThemeJson.h"
#include "editor/AnnotationCanvas.h"
#include "ConfigPath.h"
#include "FilenameTemplate.h"
#include "ImageEncode.h"
#include "ocr/OcrEngine.h"
#include "ocr/PaddleOcr.h"
#include "ocr/Translator.h"
#include "asr/AudioLevel.h"
#include "asr/AudioTracks.h"
#include "asr/TranscriptDocument.h"
#include "asr/RemoteTranscriber.h"
#include "asr/TranscriptionController.h"
#include "asr/SubtitleBurn.h"
#include "asr/BilingualSubtitles.h"
#include "asr/WhisperModels.h"
// Clipboard offers (the KDE force-image-copy hint), clipboard reads and drop
// payloads all speak QMimeData; KSystemClipboard consumes the same objects.
#include <QMimeData>
#include <KSystemClipboard>
#include <QGuiApplication>
#include <QCoreApplication>
#include <QImageReader>
#include <QtMath>
#include <QScreen>
#include <QRegion>
#include <QPointer>
#include <QClipboard>
#include <QQmlEngine>
#include <QQmlApplicationEngine>
#include <QTranslator>
#include <QLibraryInfo>
#include <QLocale>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QIcon>
#include <QSize>
#include <QColor>
#include <QPainter>
#include <QImageReader>
#include <QStyleHints>
#include <QFileSystemWatcher>
#include <QFileDialog>
#include <QKeySequence>
#include <QDesktopServices>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QCoreApplication>
#include <QBuffer>
#include <QTimer>
#include <QTemporaryDir>
#include <QProcess>
#include <QPainter>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QUuid>
#include <QMetaProperty>
#include <QStandardPaths>
#include <QMouseEvent>
#include <QtConcurrentRun>
#include <QtEndian>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDebug>
#include <algorithm>
#include <memory>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include "diag/SmokeSupport.h"

void AppContext::hideOnCaptureCheck(std::function<void(const QString &)> done)
{
    QPointer<QQuickWindow> win = mainWindow();
    if (!win || !win->isVisible()) {
        done(QStringLiteral("SKIP (main window not open)"));
        return;
    }
    if (!win->isExposed() || win->windowStates().testFlag(Qt::WindowMinimized)) {
        // Minimized: a capture must leave it where it is, so it must not hide.
        m_otherWindowFocused = false;
        done(hideOwnWindowForCapture()
                 ? QStringLiteral("FAIL (minimized window was hidden and would pop back up)")
                 : QStringLiteral("PASS (minimized window left alone)"));
        return;
    }
    if (!m_settings->hideWindowOnCapture()) {
        // Deliberately does NOT flip the setting to run anyway: this check runs
        // from the smoke test on the user's own configuration, and a check that
        // rewrites config to make itself pass is a worse trade than a SKIP.
        done(QStringLiteral("SKIP (hide while capturing is off)"));
        return;
    }
    // beginCaptureIsolation() decides "another Unisic window has focus" from the
    // real focus window, which a smoke test fired by a hotkey cannot arrange, so
    // the flag is forced to exercise both outcomes. With the editor in front the
    // main window must not move at all; otherwise it goes down and, on the timer
    // a real capture uses, comes back - the failure that matters is the window
    // not coming BACK, and a same-turn hide/show would not exercise that.
    m_otherWindowFocused = true;
    if (hideOwnWindowForCapture()) {
        restoreOwnWindowAfterCapture();
        done(QStringLiteral("FAIL (window hidden while another Unisic window had focus)"));
        return;
    }
    m_otherWindowFocused = false;
    const bool wentDown = hideOwnWindowForCapture() && !win->isVisible();
    QTimer::singleShot(kSelfHideSettleMs, this, [this, win, wentDown, done = std::move(done)] {
        restoreOwnWindowAfterCapture();
        const bool back = win && win->isVisible();
        // The smoke test runs on the user's own session: put the window back
        // where the user left it whatever the verdict.
        if (win && !back)
            win->show();
        done(wentDown && back
                 ? QStringLiteral("PASS (left alone while another Unisic window has focus; otherwise down and back)")
                 : QStringLiteral("FAIL (down=%1 back=%2)").arg(wentDown).arg(back));
    });
}

void AppContext::externalActionTimeoutCheck(std::function<void(const QString &)> done)
{
    // `sleep` is coreutils and needs no input file: the check only has to hang,
    // and the guard has to notice. Five seconds caps the damage if the guard is
    // the thing that is broken - the run ends either way, it just reports FAIL.
    if (QStandardPaths::findExecutable(QStringLiteral("sleep")).isEmpty()) {
        done(QStringLiteral("SKIP (no sleep helper)"));
        return;
    }
    // A runner of its own, so a real after-capture action already in flight
    // cannot push this one into the concurrency limit and turn a PASS into a
    // rejection. Deleted from the callback, which fires exactly once.
    auto *runner = new ExternalActionRunner(this);
    const auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    // What runExternalAction would actually arm, reported alongside the result:
    // the guard being proven to work says nothing about the ceiling the user
    // configured, and a settings file edited by hand is clamped silently.
    const int wanted = m_settings->externalActionTimeoutSec();
    const int used = qBound(ExternalActionRunner::kMinTimeoutSec, wanted,
                            ExternalActionRunner::kMaxTimeoutSec);
    const QString ceiling = used == wanted
        ? QStringLiteral("%1 s").arg(used)
        : QStringLiteral("%1 s, clamped from %2").arg(used).arg(wanted);
    runner->run(QStringLiteral("sleep 5"),
                QDir::temp().filePath(QStringLiteral("unisic-timeout-check.png")),
                false,
                [runner, elapsed, ceiling, done = std::move(done)](const QString &output, const QString &error) {
        const qint64 ms = elapsed->elapsed();
        // The runner owns the killed `sleep`'s QProcess, which is still being
        // reaped: deleting it now blocks the GUI thread on that child.
        QProcess *process = runner->findChild<QProcess *>();
        if (process && process->state() != QProcess::NotRunning)
            QObject::connect(process, &QProcess::finished, runner, &QObject::deleteLater);
        else
            runner->deleteLater();
        if (error.isEmpty() || !output.isEmpty()) {
            done(QStringLiteral("FAIL (hung action reported success)"));
            return;
        }
        done(ms >= 900 && ms < 3000
                 ? QStringLiteral("PASS (stopped after %1 ms, capture ceiling %2)").arg(ms).arg(ceiling)
                 : QStringLiteral("FAIL (stopped after %1 ms, expected ~1000)").arg(ms));
    }, 1000);
}

void AppContext::smokeLog(const QString &line)
{
    qInfo().noquote() << "[smoke]" << line;
    m_smokeLog += line + QLatin1Char('\n');
    emit smokeTestChanged();
}

// Text-annotation render check: a multi-line, italic, underlined, outlined
// and backgrounded text composited onto a known base must actually change a
// meaningful number of pixels (dev button + smoke step).
static QString textRenderCheck()
{
    AnnotationCanvas c;
    QImage base(320, 160, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    c.setImage(base);
    c.setFontSize(28);
    c.setFontItalic(true);
    c.setFontUnderline(true);
    c.setTextOutline(true);
    c.setTextBackground(true);
    c.commitText(20, 30, QStringLiteral("multi\nline"));
    const QImage out = c.rendered();
    if (out.size() != base.size())
        return QStringLiteral("FAIL (size changed)");
    int diff = 0;
    for (int y = 0; y < out.height(); y += 4)
        for (int x = 0; x < out.width(); x += 4)
            if (out.pixel(x, y) != base.pixel(x, y))
                ++diff;
    return diff > 20 ? QStringLiteral("PASS (%1 sampled pixels changed)").arg(diff)
                     : QStringLiteral("FAIL (render left the base blank)");
}

// Keystroke-badge render check: synthetic evdev events must produce the
// expected chord text AND paint() must land a visible badge in the frame
// (dev button + smoke step). Pure logic — no libinput, no /dev/input.
static QString keystrokeBadgeCheck()
{
    KeystrokeOverlayPainter p;
    constexpr qint64 ms = 1000000LL;
    p.keyEvent(KEY_LEFTCTRL, true, 0);
    p.keyEvent(KEY_LEFTSHIFT, true, 1 * ms);
    p.keyEvent(KEY_T, true, 2 * ms);
    if (p.textAt(3 * ms) != QLatin1String("Ctrl+Shift+T"))
        return QStringLiteral("FAIL (chord text: %1)").arg(p.textAt(3 * ms));
    p.keyEvent(KEY_T, true, 100 * ms);
    // QStringLiteral, NOT QLatin1String: "×" is multi-byte in this UTF-8
    // source and QLatin1String would read those bytes as two Latin-1 chars
    // (same trap as the measure check, commit a8ca485).
    if (p.textAt(101 * ms) != QStringLiteral("Ctrl+Shift+T ×2"))
        return QStringLiteral("FAIL (repeat counter: %1)").arg(p.textAt(101 * ms));
    QImage frame(640, 360, QImage::Format_ARGB32);
    frame.fill(QColor(0x17, 0x15, 0x3B));
    const QImage before = frame;
    {
        QPainter painter(&frame);
        p.paint(painter, 102 * ms);
    }
    if (frame == before)
        return QStringLiteral("FAIL (paint drew nothing)");
    const qint64 gone = 102 * ms + qint64(p.style().badgeMs + p.style().fadeMs + 10) * ms;
    p.keyEvent(KEY_LEFTCTRL, false, 103 * ms);
    p.keyEvent(KEY_LEFTSHIFT, false, 103 * ms);
    if (p.hasContent(gone))
        return QStringLiteral("FAIL (badge never expires)");
    return QStringLiteral("PASS (chord, ×N, paint, expiry)");
}

// Community-theme check: schema validation (accept/reject) + a live
// round-trip through ThemeController — write a theme file, watch it appear in
// customDefs, delete it, watch it disappear (dev button + smoke step). Uses
// the dev build's own config dir, so it never touches a stable install.
static QString customThemeCheck()
{
    QString err;
    const QByteArray good = QByteArrayLiteral(
        "{\"name\": \"Smoke Theme\", \"isDark\": true,"
        " \"primary\": \"#101020\", \"secondary\": \"#202040\", \"tertiary\": \"#303060\","
        " \"accent\": \"#C8ACD6\", \"bg\": \"#0B0B18\", \"surface\": \"#181830\","
        " \"text\": \"#EEEEF8\", \"textOnAccent\": \"#101020\","
        " \"recBadgeBg\": \"#CC101020\", \"keystrokeText\": \"#FFEEEE\"}");
    if (ThemeJson::parse(good, QStringLiteral("smoke"), &err).isEmpty())
        return QStringLiteral("FAIL (valid theme rejected: %1)").arg(err);
    if (!ThemeJson::parse(QByteArrayLiteral("{\"isDark\": true}"),
                          QStringLiteral("smoke"), &err).isEmpty())
        return QStringLiteral("FAIL (incomplete theme accepted)");

    ThemeController *tc = ThemeController::instance();
    if (!tc)
        return QStringLiteral("FAIL (no ThemeController)");
    // The 5 decorative palettes are seeded as REAL files in the themes folder
    // (core system/unisic/dark/light stay hardcoded in Theme.qml). They load
    // through the same custom-theme scan, so they must be present as ids -
    // unless the user deleted one, which is a supported thing to do and stays
    // done. ThemeController's seeded record is what tells the two apart, so
    // this step fails only when a theme was never delivered here at all.
    int userDeleted = 0;
    const QStringList seeded = tc->seededThemes();
    for (const QString &stem : {QStringLiteral("dracula"), QStringLiteral("nord"),
                                QStringLiteral("gruvbox"),
                                QStringLiteral("catppuccin-mocha"),
                                QStringLiteral("catppuccin-latte")}) {
        if (tc->customDefs().contains(QStringLiteral("custom:") + stem))
            continue;
        if (!seeded.contains(stem + QStringLiteral(".json")))
            return QStringLiteral("FAIL (decorative theme %1 not seeded to folder)").arg(stem);
        ++userDeleted;
    }
    const QString dir = tc->themesFolder();
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/smoketest-theme.json");
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("FAIL (cannot write %1)").arg(path);
    f.write(good);
    f.close();
    tc->reloadCustomThemes();
    const bool appeared = tc->customDefs().contains(QStringLiteral("custom:smoketest-theme"));
    QFile::remove(path);
    tc->reloadCustomThemes();
    const bool gone = !tc->customDefs().contains(QStringLiteral("custom:smoketest-theme"));
    if (!appeared)
        return QStringLiteral("FAIL (theme file not picked up)");
    if (!gone)
        return QStringLiteral("FAIL (deleted theme still listed)");
    if (userDeleted)
        return QStringLiteral("PASS (schema, %1 of 5 seeded - %2 deleted here, live folder round-trip)")
            .arg(5 - userDeleted).arg(userDeleted);
    return QStringLiteral("PASS (schema, 5 seeded, live folder round-trip)");
}

// The KDE clipboard-history offer MUST carry the x-kde-force-image-copy hint or
// Klipper never records the image (issue #51). Reuses the live builder, so
// dropping the hint fails this. Shared by the developer button and F8 smoke test.
static QString clipboardHistoryHintCheck()
{
    QImage img(8, 8, QImage::Format_RGB32);
    img.fill(Qt::blue);
    QScopedPointer<QMimeData> mime(makeForceImageMime(img));
    const bool ok = mime->hasImage()
                    && mime->hasFormat(QStringLiteral("x-kde-force-image-copy"));
    return ok ? QStringLiteral("PASS (Klipper history hint attached)")
              : QStringLiteral("FAIL (hint missing)");
}

// Clipboard paste must create a real text annotation and retain a pasted image
// for the composited export. Shared by the developer button and F8 smoke test.
static QString clipboardPasteCheck()
{
    AnnotationCanvas canvas;
    QImage base(200, 120, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    canvas.setImage(base);
    auto *clipboard = QGuiApplication::clipboard();
    clipboard->setText(QStringLiteral("Unisic paste"));
    if (!canvas.pasteClipboard(30, 30) || canvas.annotCount() != 1)
        return QStringLiteral("FAIL (text was not pasted)");
    QImage stamp(24, 16, QImage::Format_ARGB32_Premultiplied);
    stamp.fill(Qt::black);
    clipboard->setImage(stamp);
    if (!canvas.pasteClipboard(100, 60) || canvas.annotCount() != 2)
        return QStringLiteral("FAIL (image was not pasted)");
    if (canvas.rendered() == base)
        return QStringLiteral("FAIL (paste missing from export)");
    return QStringLiteral("PASS (text + image annotation)");
}

// Watermarking is deliberately export-only: it must change the one image that
// reaches every after-capture action, while leaving its dimensions intact. Every
// pattern preset is exercised here, because a preset that silently paints
// nothing looks exactly like a watermark that was switched off.
static QString watermarkCheck(const Settings *settings)
{
    QImage base(240, 140, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::black);
    QImage logo(80, 40, QImage::Format_ARGB32_Premultiplied);
    logo.fill(Qt::transparent);
    QPainter painter(&logo);
    painter.fillRect(QRect(5, 5, 70, 30), Qt::white);
    painter.end();

    const QStringList patterns{ QStringLiteral("single"), QStringLiteral("tile"),
                                QStringLiteral("diagonal"), QStringLiteral("corners"),
                                QStringLiteral("band") };
    int singlePixels = 0;
    int tilePixels = 0;
    for (const QString &pattern : patterns) {
        const QImage stamped = UnisicImageEffects::watermarkText(
            base, QStringLiteral("Unisic"), 75, QStringLiteral("bottom-right"), pattern);
        const QImage logoStamped = UnisicImageEffects::watermarkImage(
            base, logo, 75, QStringLiteral("top-left"), pattern);
        if (stamped.size() != base.size() || logoStamped.size() != base.size())
            return QStringLiteral("FAIL (%1 resized the image)").arg(pattern);
        if (stamped == base || logoStamped == base)
            return QStringLiteral("FAIL (%1 painted nothing)").arg(pattern);
        int marked = 0;
        for (int y = 0; y < base.height(); ++y)
            for (int x = 0; x < base.width(); ++x)
                if (stamped.pixel(x, y) != base.pixel(x, y))
                    ++marked;
        if (pattern == QLatin1String("single"))
            singlePixels = marked;
        else if (pattern == QLatin1String("tile"))
            tilePixels = marked;
    }
    // The tiled presets exist to make the mark awkward to crop out, so covering
    // no more than one stamp does means the tiling never ran.
    if (tilePixels <= singlePixels)
        return QStringLiteral("FAIL (tiled covers no more than one stamp)");

    // Size is a pure multiplier on whatever the pattern picked, and an absurd
    // value from a hand-edited config still has to produce a usable capture
    // rather than a stamp bigger than the picture.
    const auto marked = [&base](int scale) {
        const QImage out = UnisicImageEffects::watermarkText(
            base, QStringLiteral("Unisic"), 100, QStringLiteral("bottom-right"),
            QStringLiteral("single"), scale);
        if (out.size() != base.size())
            return -1;
        int n = 0;
        for (int y = 0; y < base.height(); ++y)
            for (int x = 0; x < base.width(); ++x)
                if (out.pixel(x, y) != base.pixel(x, y))
                    ++n;
        return n;
    };
    const int small = marked(50);
    const int normal = marked(100);
    const int large = marked(200);
    if (small < 0 || normal < 0 || large < 0 || marked(100000) < 0)
        return QStringLiteral("FAIL (size resized the image)");
    if (!(small < normal && normal < large))
        return QStringLiteral("FAIL (size %1/%2/%3 is not monotonic)")
            .arg(small).arg(normal).arg(large);
    const QString live = settings
        ? QStringLiteral(", live: %1/%2 at %3%")
              .arg(settings->watermarkEnabled() ? settings->watermarkPattern()
                                                : QStringLiteral("off"),
                   settings->watermarkPosition())
              .arg(settings->watermarkScale())
        : QString();
    return QStringLiteral("PASS (5 patterns x 3 sizes, text + logo in image pixels%1)").arg(live);
}

static QString calloutCheck()
{
    class InputCanvas final : public AnnotationCanvas {
    public:
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    };
    InputCanvas canvas;
    canvas.setWidth(220);
    canvas.setHeight(160);
    QImage base(220, 160, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    canvas.setImage(base);
    canvas.setTool(AnnotationCanvas::Callout);
    canvas.setStrokeColor(Qt::black);
    canvas.setShapeFillColor(Qt::black);
    canvas.setShapeFillEnabled(true);
    const QPointF from(30, 20), to(180, 100);
    QMouseEvent press(QEvent::MouseButtonPress, from, from, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, to, to, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, to, to, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    canvas.mousePressEvent(&press);
    canvas.mouseMoveEvent(&move);
    canvas.mouseReleaseEvent(&release);
    const QImage out = canvas.rendered();
    if (canvas.annotCount() != 1 || out.pixelColor(38, 110).lightness() >= 80)
        return QStringLiteral("FAIL (bubble did not render)");
    // The bubble carries its own text: the drag leaves it selected and raises
    // the in-place editor, and commitTextEdit writes into that selection.
    if (!canvas.hasAnnotSelection())
        return QStringLiteral("FAIL (drawn callout lost its selection)");
    // The text is drawn in the stroke colour, which is still the black of the
    // fill above: black on black changes no pixel, and this step would then be
    // checking nothing. Restyle the selected bubble first (its own check: a
    // style change must reach a shape a drag just placed).
    canvas.setStrokeColor(Qt::white);
    const QImage bubble = canvas.rendered();
    if (bubble == out)
        return QStringLiteral("FAIL (restyling the drawn callout did nothing)");
    canvas.commitTextEdit(QStringLiteral("Unisic"));
    if (canvas.rendered() == bubble || canvas.annotCount() != 1)
        return QStringLiteral("FAIL (callout text did not render)");
    canvas.commitTextEdit(QString());
    if (canvas.annotCount() != 1 || canvas.rendered() != bubble)
        return QStringLiteral("FAIL (empty text must keep the bubble)");

    // A click, with no drag at all, places a bubble that then sizes itself
    // around what is typed into it instead of being stretched by hand.
    InputCanvas clicked;
    clicked.setWidth(300);
    clicked.setHeight(220);
    QImage plain(300, 220, QImage::Format_ARGB32_Premultiplied);
    plain.fill(Qt::white);
    clicked.setImage(plain);
    clicked.setTool(AnnotationCanvas::Callout);
    clicked.setStrokeColor(Qt::black);
    const QPointF at(60, 200);
    QMouseEvent tapDown(QEvent::MouseButtonPress, at, at, Qt::LeftButton,
                        Qt::LeftButton, Qt::NoModifier);
    QMouseEvent tapUp(QEvent::MouseButtonRelease, at, at, Qt::LeftButton,
                      Qt::NoButton, Qt::NoModifier);
    clicked.mousePressEvent(&tapDown);
    clicked.mouseReleaseEvent(&tapUp);
    if (clicked.annotCount() != 1 || !clicked.hasAnnotSelection())
        return QStringLiteral("FAIL (a click placed no callout)");
    clicked.selectAnnotAt(150, 60);
    if (clicked.hasAnnotSelection())
        return QStringLiteral("FAIL (the click-placed bubble is already too tall)");
    clicked.selectAnnotAt(100, 150);
    // Typed live, the way the QML editor feeds it: the bubble grows under the
    // caret, before anything is committed.
    const QString note = QStringLiteral(
        "A note long enough that the bubble has to grow around it instead of "
        "shrinking its own letters");
    for (int i = 1; i < note.size(); i += 9)
        clicked.previewCalloutText(note.left(i));
    clicked.previewCalloutText(note);
    clicked.selectAnnotAt(150, 60);
    if (!clicked.hasAnnotSelection())
        return QStringLiteral("FAIL (the bubble did not grow around its text)");
    clicked.commitTextEdit(note);
    return clicked.annotCount() == 1
               ? QStringLiteral("PASS (bubble + tail + live text + click to place)")
               : QStringLiteral("FAIL (committing the typed text lost the bubble)");
}

static QString shiftSnapCheck()
{
    class InputCanvas final : public AnnotationCanvas {
    public:
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    };
    InputCanvas canvas;
    QImage base(100, 100, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    canvas.setImage(base);
    canvas.setTool(AnnotationCanvas::Line);
    canvas.setStrokeColor(Qt::black);
    canvas.setStrokeWidth(4);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, QPointF(50, 25), QPointF(50, 25),
                     Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(50, 25), QPointF(50, 25),
                        Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
    canvas.mousePressEvent(&press);
    canvas.mouseMoveEvent(&move);
    canvas.mouseReleaseEvent(&release);
    return canvas.rendered().pixelColor(44, 10).lightness() < 80
               ? QStringLiteral("PASS (45° + grid)")
               : QStringLiteral("FAIL (line not constrained)");
}

// Shift/Ctrl + click with the pen: a straight line from the last stroke's end.
static QString penLineCheck()
{
    class InputCanvas final : public AnnotationCanvas {
    public:
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    };
    InputCanvas canvas;
    QImage base(100, 100, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    canvas.setImage(base);
    canvas.setTool(AnnotationCanvas::Pen);
    canvas.setStrokeColor(Qt::black);
    canvas.setStrokeWidth(4);
    const auto send = [&canvas](QEvent::Type t, QPointF at, Qt::KeyboardModifiers mods) {
        QMouseEvent e(t, at, at, Qt::LeftButton,
                      t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
        if (t == QEvent::MouseButtonPress)
            canvas.mousePressEvent(&e);
        else if (t == QEvent::MouseMove)
            canvas.mouseMoveEvent(&e);
        else
            canvas.mouseReleaseEvent(&e);
    };
    send(QEvent::MouseButtonPress, {10, 20}, Qt::NoModifier);
    send(QEvent::MouseMove, {40, 20}, Qt::NoModifier);
    send(QEvent::MouseButtonRelease, {40, 20}, Qt::NoModifier);
    send(QEvent::MouseButtonPress, {40, 80}, Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, {40, 80}, Qt::ShiftModifier);
    if (canvas.rendered().pixelColor(40, 50).lightness() >= 80)
        return QStringLiteral("FAIL (Shift+click drew no line)");
    send(QEvent::MouseButtonPress, {80, 80}, Qt::ControlModifier);
    send(QEvent::MouseButtonRelease, {80, 80}, Qt::ControlModifier);
    if (canvas.rendered().pixelColor(60, 80).lightness() >= 80)
        return QStringLiteral("FAIL (Ctrl+click drew no line)");
    // Dragged with the modifier: from the press, through no freehand detour.
    send(QEvent::MouseButtonPress, {60, 10}, Qt::ControlModifier);
    send(QEvent::MouseMove, {90, 10}, Qt::ControlModifier);
    send(QEvent::MouseMove, {90, 40}, Qt::ControlModifier);
    send(QEvent::MouseButtonRelease, {90, 40}, Qt::ControlModifier);
    const QImage out = canvas.rendered();
    if (out.pixelColor(75, 25).lightness() >= 80)
        return QStringLiteral("FAIL (Ctrl+drag drew no line from the press)");
    if (out.pixelColor(85, 10).lightness() < 200)
        return QStringLiteral("FAIL (Ctrl+drag kept the freehand path)");
    return QStringLiteral("PASS (Shift+click, Ctrl+click chained, Ctrl+drag)");
}

static QString externalActionCheck()
{
    QString program, output, error;
    QStringList args;
    const QString input = QDir::temp().filePath(QStringLiteral("Unisic input.png"));
    const bool ok = ExternalActionRunner::expandCommand(
        QStringLiteral("true --source $input --dest $output"), input,
        &program, &args, &output, &error);
    if (!ok)
        return QStandardPaths::findExecutable(QStringLiteral("true")).isEmpty()
                   ? QStringLiteral("SKIP (no true helper)")
                   : QStringLiteral("FAIL (%1)").arg(error);
    return args.contains(input) && args.contains(output)
               && output.endsWith(QLatin1String("-action.png"))
               ? QStringLiteral("PASS (direct argv + tokens)")
               : QStringLiteral("FAIL (token expansion)");
}

static QString measureToolsCheck()
{
    class InputCanvas final : public AnnotationCanvas {
    public:
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } canvas;
    QImage base(260, 160, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    canvas.setImage(base);
    canvas.setStrokeColor(Qt::black);
    const auto draw = [&canvas](AnnotationCanvas::Tool tool, QPointF a, QPointF b,
                                Qt::KeyboardModifiers mods) {
        canvas.setTool(tool);
        QMouseEvent press(QEvent::MouseButtonPress, a, a, Qt::LeftButton,
                          Qt::LeftButton, mods);
        QMouseEvent move(QEvent::MouseMove, b, b, Qt::NoButton,
                         Qt::LeftButton, mods);
        QMouseEvent release(QEvent::MouseButtonRelease, b, b, Qt::LeftButton,
                            Qt::NoButton, mods);
        canvas.mousePressEvent(&press);
        canvas.mouseMoveEvent(&move);
        canvas.mouseReleaseEvent(&release);
    };
    // Distance mode: a 200px horizontal line (plain drag).
    canvas.setMeasureMode(0);
    draw(AnnotationCanvas::Measure, {20, 40}, {220, 40}, Qt::NoModifier);
    if (canvas.annotCount() != 1 || canvas.rendered() == base)
        return QStringLiteral("FAIL (distance not placed)");
    if (canvas.measuresText(QStringLiteral("readable")) != QLatin1String("200 px"))
        return QStringLiteral("FAIL (distance text: %1)")
            .arg(canvas.measuresText(QStringLiteral("readable")));
    // Size mode: a 200×60 box; a second retained measurement; formats respected.
    canvas.setMeasureMode(1);
    draw(AnnotationCanvas::Measure, {20, 40}, {220, 100}, Qt::NoModifier);
    // QStringLiteral, NOT QLatin1String: the × is UTF-8 in this source file,
    // and QLatin1String reads those bytes as Latin-1 ("Ã—"), so the comparison
    // could never match — that was a smoke-test FAIL with a correct measuresText.
    if (canvas.measuresText(QStringLiteral("readable")).section('\n', 1, 1)
            != QStringLiteral("200 × 60"))
        return QStringLiteral("FAIL (size text: %1)")
            .arg(canvas.measuresText(QStringLiteral("readable")));
    if (canvas.measuresText(QStringLiteral("plain")).section('\n', 1, 1)
            != QLatin1String("200x60"))
        return QStringLiteral("FAIL (plain format)");
    return QStringLiteral("PASS (ruler: distance + size, retained, formats)");
}

void AppContext::devTestTextRender()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: text render: %1").arg(textRenderCheck()));
}

void AppContext::devTestKeystrokeBadge()
{
    if (!devBuild())
        return;
    // Says the access state next to the render check: the badge rendering fine
    // while the row stays greyed is the exact confusion this pane exists to end.
    // libinput is a hard build requirement, so a non-empty blocked reason can
    // only be NoPermission, which always carries a fix command.
    const QString fix = inputAccessFixCommand();
    showToast(tr("Dev: keystroke badge: %1; input access: %2")
                  .arg(keystrokeBadgeCheck(),
                       keystrokeCaptureBlockedReason().isEmpty()
                           ? QStringLiteral("OK")
                           : QStringLiteral("blocked, fix: %1").arg(fix)));
}

void AppContext::devTestCustomTheme()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: custom theme: %1").arg(customThemeCheck()));
}

void AppContext::devTestClipboardPaste()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: clipboard paste: %1").arg(clipboardPasteCheck()));
}

void AppContext::devTestCaptureDelay()
{
    if (!devBuild())
        return;
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    setNextCaptureDelayMs(1100);
    withDelay([this, elapsed] {
        showToast(tr("Dev: capture delay: %1")
                  .arg(elapsed->elapsed() >= 1000 ? QStringLiteral("PASS")
                                                   : QStringLiteral("FAIL")));
    });
}

void AppContext::devTestCopyAs()
{
    if (!devBuild())
        return;
    const QString path = QDir::temp().filePath(QStringLiteral("unisic-copy-as-test.png"));
    const QString url = QStringLiteral("https://example.invalid/capture.png");
    copyImageAs({}, path, {}, QStringLiteral("path"));
    const bool pathOk = QGuiApplication::clipboard()->text() == path;
    copyImageAs({}, path, url, QStringLiteral("markdown"));
    const bool markdownOk = QGuiApplication::clipboard()->text() == QStringLiteral("![](%1)").arg(url);
    copyImageAs({}, path, url, QStringLiteral("html"));
    const bool htmlOk = QGuiApplication::clipboard()->text()
                        == QStringLiteral("<img src=\"%1\" alt=\"\">").arg(url);
    showToast(tr("Dev: copy as: %1")
              .arg(pathOk && markdownOk && htmlOk
                       ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
}

void AppContext::devTestWatermark()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: watermark: %1").arg(watermarkCheck(m_settings)));
}

// The Settings preview is not a second renderer: it paints a mock capture and
// hands it to the SAME stampWatermark the after-capture pipeline calls, so this
// verifies the mock exists, keeps its size, and actually carries the mark when
// the watermark is on (and is left untouched when it is off).
QString AppContext::watermarkPreviewCheck() const
{
    const QSize want(440, 260);
    const QImage mock = UnisicImageEffects::mockCapture(want);
    if (mock.isNull() || mock.size() != want)
        return QStringLiteral("FAIL (mock capture missing)");
    // Through the provider itself, not just the pipeline step behind it: the
    // Settings page reaches this only as image://watermark/<rev>, so the id and
    // size handling are part of what has to work.
    WatermarkPreviewProvider provider(this);
    QSize reported;
    const QImage shown = provider.requestImage(QStringLiteral("7"), &reported, want);
    if (shown.size() != want || reported != want)
        return QStringLiteral("FAIL (preview resized the mock)");
    // A QML Image with no sourceSize must still get a picture, not a null one.
    if (provider.requestImage(QString(), nullptr, QSize()).size() != want)
        return QStringLiteral("FAIL (preview has no default size)");
    const bool on = m_settings->watermarkEnabled();
    if (on && shown == mock)
        return QStringLiteral("FAIL (watermark on, preview unmarked)");
    if (!on && shown != mock)
        return QStringLiteral("FAIL (watermark off, preview marked)");
    return QStringLiteral("PASS (%1x%2, watermark %3)")
        .arg(want.width()).arg(want.height())
        .arg(on ? m_settings->watermarkPattern() : QStringLiteral("off"));
}

void AppContext::devTestWatermarkPreview()
{
    if (!devBuild())
        return;
    const QString result = watermarkPreviewCheck();
    // Opened at twice the Settings size so the stamp can actually be judged,
    // which is the whole point of a preview check being clickable.
    const QImage shown = stampWatermark(UnisicImageEffects::mockCapture(QSize(880, 520)));
    if (!shown.isNull())
        openPreview(shown);
    showToast(tr("Dev: watermark preview: %1").arg(result));
}

void AppContext::devTestCallout()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: callout: %1").arg(calloutCheck()));
}

void AppContext::devTestShiftSnap()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: Shift snap: %1").arg(shiftSnapCheck()));
}

void AppContext::devTestPenLine()
{
    if (!devBuild())
        return;
    const QString r = penLineCheck();
    showToast(tr("Dev: pen line click: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestQrPreview()
{
    if (!devBuild())
        return;
    showQr(QStringLiteral("https://example.invalid/unisic-qr-test"));
}

// A QR code of text that is no link: the Edit page and tray turn copied text
// into one, so the old "links only" rule must stay gone.
void AppContext::devTestQrText()
{
    if (!devBuild())
        return;
    showQr(QStringLiteral("Unisic QR code from plain text, no link"));
}

// Upload a file / the clipboard / QR of copied text: what each clipboard
// payload is routed as, the name copied text goes up under, and that a QR code
// takes plain text but refuses a payload past its cap. Never uploads: the
// chain would walk onto real public hosts.
static QString shareSourcesCheck(const AppContext *app)
{
    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(QStringLiteral("/nonexistent/a.zip")),
                   QUrl(QStringLiteral("https://example.invalid/b.png"))});
    files.setText(QStringLiteral("/nonexistent/a.zip"));
    QImage pixels(4, 4, QImage::Format_ARGB32_Premultiplied);
    pixels.fill(Qt::red);
    QMimeData image;
    image.setImageData(pixels);
    image.setText(QStringLiteral("caption"));
    QMimeData text;
    text.setText(QStringLiteral("hello"));
    QMimeData blank;
    blank.setText(QStringLiteral("  \n"));
    QMimeData remote;
    remote.setUrls({QUrl(QStringLiteral("https://example.invalid/a.png"))});
    if (AppContext::clipboardUploadKind(&files) != QLatin1String("files"))
        return QStringLiteral("FAIL (a copied file is not sent as the file)");
    if (AppContext::clipboardUploadKind(&image) != QLatin1String("image"))
        return QStringLiteral("FAIL (copied pixels are not sent as an image)");
    if (AppContext::clipboardUploadKind(&text) != QLatin1String("text"))
        return QStringLiteral("FAIL (copied text is not sent as text)");
    // Qt 6 reads a url list as text too: a copied link goes up as that text.
    if (AppContext::clipboardUploadKind(&remote) != QLatin1String("text"))
        return QStringLiteral("FAIL (a copied link is not sent as text)");
    if (!AppContext::clipboardUploadKind(&blank).isEmpty()
        || !AppContext::clipboardUploadKind(nullptr).isEmpty())
        return QStringLiteral("FAIL (blank text or nothing would be uploaded)");
    if (!app->clipboardTextFileName().endsWith(QLatin1String(".txt")))
        return QStringLiteral("FAIL (copied text goes up as %1)").arg(app->clipboardTextFileName());
    if (qrPreviewImage(QStringLiteral("plain text, no link")).isNull())
        return QStringLiteral("FAIL (no QR code for plain text)");
    if (!qrPreviewImage(QString(kQrMaxBytes + 1, QLatin1Char('x'))).isNull())
        return QStringLiteral("FAIL (QR code past the %1 byte cap)").arg(kQrMaxBytes);
    return QStringLiteral("PASS (file, image, text, link as text, refusals, .txt name, QR of text, QR cap)");
}

void AppContext::devTestShareSources()
{
    if (!devBuild())
        return;
    const QString r = shareSourcesCheck(this);
    showToast(tr("Dev: share sources: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

// Offline: is.gd's answers as documented, TinyURL's as observed, and the
// ones that must not pass for a link.
static QString shortenReplyCheck()
{
    const QString isgd = QStringLiteral("isgd"), tiny = QStringLiteral("tinyurl");
    QString err;
    if (UploadManager::parseShortenReply(isgd, 200, "https://is.gd/R709K6\n", &err) != QLatin1String("https://is.gd/R709K6"))
        return QStringLiteral("FAIL (a good is.gd answer was refused)");
    if (UploadManager::parseShortenReply(tiny, 200, "https://tinyurl.com/26bpbn69", &err)
        != QLatin1String("https://tinyurl.com/26bpbn69"))
        return QStringLiteral("FAIL (a good TinyURL answer was refused)");
    if (!UploadManager::parseShortenReply(isgd, 400, "Error: Please specify a URL to shorten.", &err).isEmpty()
        || err != QLatin1String("Please specify a URL to shorten."))
        return QStringLiteral("FAIL (is.gd's error text lost: %1)").arg(err);
    if (!UploadManager::parseShortenReply(tiny, 400, "Error", &err).isEmpty() || !err.isEmpty())
        return QStringLiteral("FAIL (TinyURL's bare Error passed or made up a reason)");
    // Each service's link is foreign to the other.
    if (!UploadManager::parseShortenReply(isgd, 200, "https://tinyurl.com/26bpbn69", &err).isEmpty()
        || !UploadManager::parseShortenReply(tiny, 200, "https://is.gd/R709K6", &err).isEmpty())
        return QStringLiteral("FAIL (one service's link passed for the other's)");
    const QList<QByteArray> bad = {"<html><body>maintenance</body></html>", "https://evil.example/x",
                                   "https://is.gd/a\nhttps://is.gd/b", "http://is.gd/R709K6", "https://is.gd/"};
    for (const QByteArray &body : bad)
        if (!UploadManager::parseShortenReply(isgd, 200, body, &err).isEmpty())
            return QStringLiteral("FAIL (taken for a link: %1)").arg(QString::fromUtf8(body));
    if (!UploadManager::parseShortenReply(isgd, 502, {}, &err).isEmpty() || !err.isEmpty())
        return QStringLiteral("FAIL (an empty 502 passed or made up an error)");
    return QStringLiteral("PASS (is.gd and TinyURL links, both errors, crossed hosts, html, other host, "
                          "two lines, http, bare host, empty 502)");
}

void AppContext::devTestShortenLink()
{
    if (!devBuild())
        return;
    const QString r = shortenReplyCheck();
    showToast(tr("Dev: link shortener: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

// Print layout, offline: the page size the PDF asks for in each orientation
// and paper convention, the image at its on-screen size or shrunk to fit.
static QString printCheck()
{
    const QRectF a4(0, 0, 595.276, 841.89);
    QRectF r = AppContext::printImageRect(QSize(400, 300), a4);
    if (qAbs(r.width() - 300) > 0.01 || qAbs(r.height() - 225) > 0.01 || r.center() != a4.center())
        return QStringLiteral("FAIL (a small image was scaled or moved: %1x%2)").arg(r.width()).arg(r.height());
    const QRectF inner = a4.adjusted(28, 28, -28, -28);
    r = AppContext::printImageRect(QSize(4000, 1000), inner);
    if (qAbs(r.width() - inner.width()) > 0.01 || qAbs(r.width() / r.height() - 4.0) > 0.001
        || !inner.adjusted(-0.01, -0.01, 0.01, 0.01).contains(r))
        return QStringLiteral("FAIL (a wide image did not shrink to the margins: %1x%2)")
            .arg(r.width()).arg(r.height());

    static const QRegularExpression mediaBox(QStringLiteral("/MediaBox \\[\\s*0 0 ([\\d.]+) ([\\d.]+)\\s*\\]"));
    QImage img(1600, 900, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    struct Case { QVariantMap setup; double w, h; const char *what; };
    const Case cases[] = {
        {{}, 595.3, 841.9, "no paper"},
        {{{QStringLiteral("Width"), 297.0}, {QStringLiteral("Height"), 210.0}}, 595.3, 841.9, "turned paper"},
        {{{QStringLiteral("Width"), 210.0}, {QStringLiteral("Height"), 297.0},
          {QStringLiteral("Orientation"), QStringLiteral("landscape")}}, 841.9, 595.3, "landscape"},
        {{{QStringLiteral("Width"), 279.4}, {QStringLiteral("Height"), 215.9},
          {QStringLiteral("Orientation"), QStringLiteral("reverse-landscape")},
          {QStringLiteral("MarginTop"), 6.35}}, 792, 612, "Letter reverse-landscape"},
    };
    for (const Case &c : cases) {
        const QByteArray pdf = AppContext::printPdf(img, c.setup);
        const QRegularExpressionMatch m = mediaBox.match(QString::fromLatin1(pdf));
        if (!pdf.startsWith("%PDF") || !pdf.contains("/Subtype /Image") || !m.hasMatch())
            return QStringLiteral("FAIL (%1: no PDF page with the image)").arg(QLatin1String(c.what));
        if (qAbs(m.captured(1).toDouble() - c.w) > 1 || qAbs(m.captured(2).toDouble() - c.h) > 1)
            return QStringLiteral("FAIL (%1: page %2 x %3 pt)").arg(QLatin1String(c.what), m.captured(1), m.captured(2));
    }
    // The cost the user waits through after the dialog, at 4K.
    QImage big(3840, 2160, QImage::Format_RGB32);
    big.fill(Qt::darkCyan);
    QElapsedTimer t;
    t.start();
    const qsizetype bytes = AppContext::printPdf(big, {}).size();
    return QStringLiteral("PASS (on-screen size, shrink to margins, A4 fallback, both paper conventions, "
                          "landscape, Letter; 4K page in %1 ms, %2 KB)").arg(t.elapsed()).arg(bytes / 1024);
}

void AppContext::devTestPrint()
{
    if (!devBuild())
        return;
    const QString r = printCheck();
    showToast(tr("Dev: print: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
    printImage(devTestImage(), QStringLiteral("Unisic dev test"));
}

// Move to the trash after upload, against the real trash: kept while the
// setting is off and while an after-capture program has the file, then
// trashed with the history entry and its link kept through a prune.
QString AppContext::trashAfterUploadCheck()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString path = dir + QStringLiteral("/smoke-trash-%1.png")
                                   .arg(QUuid::createUuid().toString(QUuid::Id128));
    if (!QDir().mkpath(dir) || !devTestImage().save(path))
        return QStringLiteral("FAIL (cannot write %1)").arg(path);
    const QString link = QStringLiteral("https://example.invalid/smoke-trash.png");
    const quint64 id = m_history->addEntry(path, devTestImage(), QStringLiteral("image"), link);
    CaptureNotification card(this, devTestImage(), path, QStringLiteral("image"));
    const bool wasOn = m_settings->afterUploadTrashFile();
    const bool extOn = m_settings->externalActionEnabled();
    const QString extCmd = m_settings->externalActionCommand();
    QStringList fails;

    m_settings->setAfterUploadTrashFile(false);
    if (!trashAfterUpload(path, id, &card).isEmpty() || !QFile::exists(path))
        fails << QStringLiteral("trashed with the setting off");
    m_settings->setAfterUploadTrashFile(true);
    m_settings->setExternalActionEnabled(true);
    m_settings->setExternalActionCommand(QStringLiteral("true"));
    if (!trashAfterUpload(path, id, &card).isEmpty() || !QFile::exists(path))
        fails << QStringLiteral("trashed while a program had the file");
    m_settings->setExternalActionEnabled(false);
    const QString inTrash = trashAfterUpload(path, id, &card);
    if (inTrash.isEmpty() || QFile::exists(path) || !QFile::exists(inTrash))
        fails << QStringLiteral("not moved to the trash");
    const QVariantMap e = m_history->entryById(id);
    if (!e.value(QStringLiteral("filePath")).toString().isEmpty()
        || e.value(QStringLiteral("url")).toString() != link)
        fails << QStringLiteral("history entry kept the path or lost the link");
    m_history->pruneMissing();
    if (m_history->entryById(id).isEmpty())
        fails << QStringLiteral("pruned, link and all");
    if (!card.filePath().isEmpty())
        fails << QStringLiteral("card kept the path");

    m_settings->setAfterUploadTrashFile(wasOn);
    m_settings->setExternalActionEnabled(extOn);
    m_settings->setExternalActionCommand(extCmd);
    m_history->removeByIds({QVariant(id)});
    QFile::remove(path);
    if (!inTrash.isEmpty()) {
        const QFileInfo fi(inTrash);
        QFile::remove(inTrash);
        QFile::remove(QDir::cleanPath(fi.absolutePath() + QStringLiteral("/../info/") + fi.fileName()
                                      + QStringLiteral(".trashinfo")));
    }
    return fails.isEmpty() ? QStringLiteral("PASS (kept while off, kept for a program, trashed, link kept "
                                            "through a prune, card detached)")
                           : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral(", ")));
}

void AppContext::devTestTrashAfterUpload()
{
    if (!devBuild())
        return;
    const QString r = trashAfterUploadCheck();
    showToast(tr("Dev: trash after upload: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

static QString procStatusKb(const char *field)
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("n/a");
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith(field))
            return QString::number(line.mid(qstrlen(field)).trimmed().split(' ').value(0).toLongLong() / 1024)
                   + QStringLiteral(" MB");
    return QStringLiteral("n/a");
}

// Background removal on a synthetic picture: a red disc on flat grey must come
// back opaque in the middle and transparent in a corner. SKIP without the
// runtime or the model, which are the one optional part of Unisic.
void AppContext::backgroundRemovalCheck(std::function<void(const QString &)> done)
{
    BackgroundRemover *br = m_bgRemover;
    if (!br->runtimeFound()) {
        done(QStringLiteral("SKIP (no ONNX Runtime%1)")
                 .arg(br->runtimeInfo().isEmpty() ? QString() : QStringLiteral(": ") + br->runtimeInfo()));
        return;
    }
    if (!br->modelInstalled()) {
        QString err;
        br->remove(devTestImage(), this, [&err](const QImage &, const QString &e) { err = e; });
        done(err.isEmpty() ? QStringLiteral("FAIL (ran without the model)")
                           : QStringLiteral("SKIP (model not downloaded; refused cleanly)"));
        return;
    }
    if (br->busy()) {
        done(QStringLiteral("SKIP (a removal is already running)"));
        return;
    }
    QImage img(640, 480, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(128, 128, 128));
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(220, 30, 30));
        p.drawEllipse(QPointF(320, 240), 150, 150);
    }
    auto t = std::make_shared<QElapsedTimer>();
    t->start();
    // A refusal arrives before remove() returns. The only one left at this
    // point is too little free memory, which is the machine, not a defect.
    auto refusing = std::make_shared<bool>(true);
    br->remove(img, this, [done, t, refusing, size = img.size()](const QImage &out, const QString &err) {
        const qint64 ms = t->elapsed();
        if (!err.isEmpty()) {
            done(QStringLiteral("%1 (%2)").arg(*refusing ? QStringLiteral("SKIP") : QStringLiteral("FAIL"), err));
            return;
        }
        const int centre = out.isNull() ? -1 : qAlpha(out.pixel(320, 240));
        const int corner = out.isNull() ? -1 : qAlpha(out.pixel(10, 10));
        const bool pass = out.size() == size && centre > 200 && corner >= 0 && corner < 50;
        done(QStringLiteral("%1 (centre alpha %2, corner alpha %3; %4 ms, peak RSS %5, now %6)")
                 .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                 .arg(centre).arg(corner).arg(ms)
                 .arg(procStatusKb("VmHWM:"), procStatusKb("VmRSS:")));
    });
    *refusing = false;
}

void AppContext::devTestBackgroundRemoval()
{
    if (!devBuild())
        return;
    backgroundRemovalCheck([this](const QString &r) {
        showToast(tr("Dev: background removal: %1").arg(r),
                  !r.startsWith(QLatin1String("PASS")) && !r.startsWith(QLatin1String("SKIP")));
    });
}

// Watched folder: a file that was there first stays, a new one is handed over
// once it holds still, a dotfile and a partial download never are, and a path
// that is not a folder is refused. The check owns its FolderWatch, so nothing
// is uploaded.
static QString watchFolderCheck()
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return QStringLiteral("SKIP (no temporary folder)");
    const auto write = [&dir](const QString &name) {
        QFile f(dir.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write("x") == 1;
    };
    if (!write(QStringLiteral("old.txt")))
        return QStringLiteral("FAIL (could not write into %1)").arg(dir.path());
    FolderWatch watch;
    QStringList got;
    QObject::connect(&watch, &FolderWatch::fileReady, &watch,
                     [&got](const QString &path) { got << QFileInfo(path).fileName(); });
    if (watch.setPath(dir.filePath(QStringLiteral("old.txt"))) || !watch.path().isEmpty())
        return QStringLiteral("FAIL (a file was taken for a folder)");
    if (!watch.setPath(dir.path()))
        return QStringLiteral("FAIL (a temporary folder could not be watched)");
    QElapsedTimer t;
    t.start();
    write(QStringLiteral("new.txt"));
    write(QStringLiteral(".hidden"));
    write(QStringLiteral("download.part"));
    while (got.isEmpty() && t.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    const qint64 after = t.elapsed();
    // One more settle period, so a second hand-over would show up.
    while (t.elapsed() < after + 2 * FolderWatch::kSettleMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    if (got != QStringList{QStringLiteral("new.txt")})
        return QStringLiteral("FAIL (handed over: [%1])").arg(got.join(QLatin1String(", ")));
    return QStringLiteral("PASS (new file after %1 ms; the old one, a dotfile and a .part stayed)").arg(after);
}

void AppContext::devTestWatchFolder()
{
    if (!devBuild())
        return;
    const QString r = watchFolderCheck();
    showToast(tr("Dev: watched folder: %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestDiagnostics()
{
    if (!devBuild())
        return;
    const QString d = systemDiagnostics();
    copyText(d);
    showToast(tr("Dev: diagnostics copied (%1 chars)").arg(d.size()));
}

void AppContext::devTestSystemCheck()
{
    if (!devBuild())
        return;
    const QVariantList rep = dependencyReport();
    int missing = 0;
    for (const QVariant &v : rep) {
        if (!v.toMap().value(QStringLiteral("ok")).toBool())
            ++missing;
    }
    showToast(tr("Dev: system check: %1 checks, %2 missing")
                  .arg(rep.size()).arg(missing));
}

void AppContext::devTestWelcome()
{
    if (!devBuild())
        return;
    showWelcome();
}

void AppContext::devTestDoNotDisturb()
{
    if (!devBuild())
        return;
    if (!capDoNotDisturb()) {
        showToast(tr("Dev: do not disturb: unsupported on this desktop"), true);
        return;
    }
    m_dnd->acquire();
    const bool active = m_dnd->active();
    QTimer::singleShot(800, this, [this, active] {
        m_dnd->release();
        showToast(tr("Dev: do not disturb: %1")
                      .arg(active ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    });
}

void AppContext::devTestHideOnCapture()
{
    if (!devBuild())
        return;
    hideOnCaptureCheck([this](const QString &r) {
        showToast(tr("Dev: hide while capturing: %1").arg(r));
    });
}

void AppContext::devTestExternalAction()
{
    if (devBuild())
        showToast(tr("Dev: external action: %1").arg(externalActionCheck()));
}

void AppContext::devTestExternalActionTimeout()
{
    if (!devBuild())
        return;
    externalActionTimeoutCheck([this](const QString &r) {
        showToast(tr("Dev: external action timeout: %1").arg(r));
    });
}

void AppContext::devTestTaskPreset()
{
    if (!devBuild())
        return;
    const CaptureTask copy = taskFromId(QStringLiteral("copy"));
    const CaptureTask all = taskFromId(QStringLiteral("all"));
    const CaptureTask normal = taskFromId(QStringLiteral("default"));
    showToast(tr("Dev: task preset: %1")
                  .arg(copy.active && copy.copy && !copy.save && !copy.edit
                               && !copy.upload && !normal.active
                               && all.active && all.copy && all.save && all.edit && all.upload
                           ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
}

void AppContext::devTestCliOutput()
{
    if (!devBuild())
        return;
    QTemporaryDir dir;
    const QString path = dir.isValid()
                             ? saveImageTo(devTestImage(), dir.path(),
                                           QStringLiteral("cli-output.png"))
                             : QString();
    QImageReader reader(path);
    showToast(tr("Dev: CLI output: %1")
                  .arg(!path.isEmpty() && reader.format().toLower() == "png"
                           ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
}

void AppContext::devTestMeasureTools()
{
    if (devBuild())
        showToast(tr("Dev: measure tools: %1").arg(measureToolsCheck()));
}

// One short HEVC encode through the recorder's own arguments, verified with
// ffprobe. Shared by the Developer button and the F8 step, so the harness runs
// the exact command the recorder would run. Returns false with a human-readable
// reason in `detail` (SKIP when nothing here can encode HEVC at all).
static bool hevcEncodeCheck(const QString &requested, QString *encoderId, QString *detail)
{
    QString encoder = requested;
    if (encoder != QLatin1String("software") && !encoder.startsWith(QLatin1String("hevc-")))
        encoder = QStringLiteral("hevc-") + encoder;
    *encoderId = encoder;
    const QStringList encArgs =
        GifRecorder::videoEncoderArgs(GifRecorder::Mp4, encoder, 25, true);
    if (encArgs.isEmpty()) {
        *detail = QStringLiteral("SKIP (no HEVC encoder)");
        return false;
    }
    const QString out = QDir::tempPath()
                        + QStringLiteral("/unisic-hevc-check-%1.mp4")
                              .arg(QCoreApplication::applicationPid());
    QFile::remove(out);
    QStringList args{QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
                     QStringLiteral("error"), QStringLiteral("-y"),
                     QStringLiteral("-f"), QStringLiteral("lavfi"),
                     QStringLiteral("-i"),
                     QStringLiteral("testsrc2=size=640x360:rate=30:duration=1")};
    args << encArgs << QStringLiteral("-an") << out;
    QProcess enc;
    enc.setProcessChannelMode(QProcess::MergedChannels);
    enc.start(QStringLiteral("ffmpeg"), args);
    const bool ran = enc.waitForFinished(30000)
                     && enc.exitStatus() == QProcess::NormalExit && enc.exitCode() == 0;
    if (!ran) {
        *detail = QStringLiteral("FAIL: %1")
                      .arg(QString::fromUtf8(enc.readAll()).right(120).trimmed());
        QFile::remove(out);
        return false;
    }
    QProcess probe;
    probe.start(QStringLiteral("ffprobe"),
                {QStringLiteral("-v"), QStringLiteral("error"),
                 QStringLiteral("-select_streams"), QStringLiteral("v:0"),
                 QStringLiteral("-show_entries"), QStringLiteral("stream=codec_name"),
                 QStringLiteral("-of"), QStringLiteral("csv=p=0"), out});
    const bool probed = probe.waitForFinished(5000);
    const QString codec = QString::fromUtf8(probe.readAllStandardOutput()).trimmed();
    QFile::remove(out);
    if (!probed || codec != QLatin1String("hevc")) {
        *detail = QStringLiteral("FAIL: codec=%1").arg(codec.isEmpty() ? "?" : codec);
        return false;
    }
    *detail = QStringLiteral("hevc");
    return true;
}

void AppContext::devTestLiveEncode()
{
    if (!devBuild())
        return;
    // Reports what fast save WOULD do here. The real end-to-end check is the
    // recording smoke with video/liveEncode on (NVENC/QSV/AMF/MF required), so
    // this stays a one-line eligibility probe instead of starting a recording
    // from a settings button.
    static const QSet<QString> realtime{
        QStringLiteral("nvenc"), QStringLiteral("qsv"), QStringLiteral("amf"),
        QStringLiteral("mf"), QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
        QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf")};
    const QString encoder = m_recorder ? m_recorder->resolvedVideoEncoder()
                                       : QStringLiteral("?");
    const QString state = !m_settings->liveEncode()
                              ? QStringLiteral("off")
                              : (realtime.contains(encoder) ? QStringLiteral("armed")
                                                            : QStringLiteral("lossless (no realtime encoder)"));
    showToast(tr("Dev: fast save: %1 (%2)").arg(state, encoder));
}

void AppContext::devTestHevcEncode()
{
    if (!devBuild())
        return;
    QString encoder;
    QString detail;
    const bool ok = hevcEncodeCheck(
        m_recorder ? m_recorder->resolvedVideoEncoder() : QStringLiteral("software"),
        &encoder, &detail);
    showToast(tr("Dev: HEVC encode: %1 (%2)")
                  .arg(ok ? QStringLiteral("PASS") : detail, encoder));
}

void AppContext::devTestHardwareEncoder()
{
    if (!devBuild()) return;
    // Verify the WORKING probe, not just the listing: "auto" resolves through
    // it, and a listed-but-broken encoder (seen in the wild with vp9_vaapi)
    // must resolve to software, never be handed out.
    const bool nv = FfmpegUtil::hardwareEncoderWorks(QStringLiteral("nvenc"));
    const bool va = FfmpegUtil::hardwareEncoderWorks(QStringLiteral("vaapi"));
    const bool av1 = FfmpegUtil::hardwareEncoderWorks(QStringLiteral("av1-nvenc"));
    const QString resolved = m_recorder ? m_recorder->resolvedVideoEncoder()
                                        : QStringLiteral("?");
    showToast(tr("Dev: hardware encoder: %1 (auto→%2, nvenc=%3, vaapi=%4, av1-nvenc=%5)")
                  .arg(nv || va || av1 ? QStringLiteral("PASS")
                                       : QStringLiteral("SKIP (software only)"),
                       resolved,
                       nv ? QStringLiteral("works") : QStringLiteral("no"),
                       va ? QStringLiteral("works") : QStringLiteral("no"),
                       av1 ? QStringLiteral("works") : QStringLiteral("no")));
}

// Hidden CI smoke (--record-smoke): the whole real path, not a synthetic
// ffmpeg run. Windows CI has a desktop session, so the direct grabber can
// capture it; two non-empty GIFs is the pass condition (GIF avoids depending on
// a particular H.264 encoder in a minimal CI ffmpeg). The SECOND recording
// starts at the moment the first one hands its save to a background SaveJob, so
// a recorder that stays busy until the encode finishes fails the smoke.
// Exit codes: 2 recording unavailable, 3 timeout, 4 empty file, 5 failed(),
// 6 no recording could start during the save.
void AppContext::recordSmoke()
{
    if (!recordingAvailable()) {
        qWarning() << "record-smoke: recording unavailable";
        QCoreApplication::exit(2);
        return;
    }
    auto *deadline = new QTimer(this);
    deadline->setSingleShot(true);
    deadline->setInterval(40000);
    connect(deadline, &QTimer::timeout, this, [this, deadline] {
        qWarning() << "record-smoke: timed out";
        deadline->deleteLater();
        if (recording())
            m_recorder->abort();
        QCoreApplication::exit(3);
    });
    deadline->start();

    const auto finished = std::make_shared<int>(0);
    const auto secondStarted = std::make_shared<bool>(false);
    const auto allNonEmpty = std::make_shared<bool>(true);

    // Each recording runs two seconds. The FIRST one's end hands its save to a
    // background SaveJob; the second one must start from that exact moment,
    // which proves the recorder went back to Idle instead of sitting in
    // Converting until the encode finished.
    connect(m_recorder, &GifRecorder::started, this, [this] {
        QTimer::singleShot(2000, this, [this] {
            if (recording())
                m_recorder->stop();
        });
    });
    connect(m_recorder, &GifRecorder::saveStateChanged, this, [this, secondStarted] {
        if (*secondStarted || !m_recorder->saving() || m_recorder->recording())
            return;
        *secondStarted = true;
        qInfo() << "record-smoke: starting the next recording while the previous save runs";
        RecordingTarget target;
        target.source = RecordSource::Screen;
        target.screen = QGuiApplication::primaryScreen();
        m_recorder->start(GifRecorder::Gif, target, false);
    });
    connect(m_recorder, &GifRecorder::finished, this,
            [this, deadline, finished, secondStarted, allNonEmpty](const QString &path,
                                                                   bool) {
        const qint64 bytes = QFileInfo(path).size();
        qInfo() << "record-smoke: finished" << path << bytes;
        if (bytes <= 0)
            *allNonEmpty = false;
        if (++*finished == 1 && !*secondStarted) {
            // The save finished without ever letting a new recording start:
            // the recorder stayed busy. That is the regression this checks.
            qWarning() << "record-smoke: no recording could start during the save";
            deadline->stop();
            deadline->deleteLater();
            QCoreApplication::exit(6);
            return;
        }
        // Defer the file check to the next event-loop pass: the SaveJob deletes
        // itself there, and a destructor that cleans up "just in case" must not
        // remove the finished file. Exit 7 is that bug.
        QTimer::singleShot(0, this, [this, path, deadline, finished, allNonEmpty] {
            if (!QFile::exists(path)) {
                qWarning() << "record-smoke: saved file disappeared after the job was freed";
                deadline->stop();
                deadline->deleteLater();
                QCoreApplication::exit(7);
                return;
            }
            QFile::remove(path);
            if (*finished < 2)
                return;
            deadline->stop();
            deadline->deleteLater();
            QCoreApplication::exit(*allNonEmpty ? 0 : 4);
        });
    });
    connect(m_recorder, &GifRecorder::failed, this, [this, deadline](const QString &e) {
        deadline->stop();
        deadline->deleteLater();
        qWarning() << "record-smoke: failed" << e;
        QCoreApplication::exit(5);
    });
    RecordingTarget target;
    target.source = RecordSource::Screen;
    target.screen = QGuiApplication::primaryScreen();
    m_recorder->start(GifRecorder::Gif, target, false);
}

static WindowsWindowInfo launchNotepadWindow();

// Hidden CI smoke (--record-window-smoke): the Windows single-window path end
// to end. It opens a real native Win32 window with a system title bar, records two
// seconds of it as a GIF, and checks the encoder output is both non-empty and
// tall enough to contain the title bar. Exit codes: 2 the source is
// unavailable, 3 timeout, 4 empty file, 5 failed(), 6 no native window id,
// 7 the recorded frame is client-only.
void AppContext::recordWindowSmoke()
{
    if (!WindowsWindowGrabber::isAvailable() || !capRecordWindowSource()) {
        qWarning() << "record-window-smoke: Windows window recording is unavailable";
        QCoreApplication::exit(2);
        return;
    }

    const WindowsWindowInfo info = launchNotepadWindow();
    if (info.window == 0) {
        qWarning() << "record-window-smoke: could not open Notepad";
        QCoreApplication::exit(6);
        return;
    }
    const int clientHeight = info.clientSize.height();

    auto *deadline = new QTimer(this);
    deadline->setSingleShot(true);
    deadline->setInterval(30000);
    connect(deadline, &QTimer::timeout, this, [this, deadline, hwnd = info.window] {
        qWarning() << "record-window-smoke: timed out";
        deadline->deleteLater();
        WindowsWindowList::closeWindow(hwnd);
        if (recording())
            m_recorder->abort();
        QCoreApplication::exit(3);
    });
    deadline->start();

    connect(m_recorder, &GifRecorder::started, this, [this] {
        QTimer::singleShot(2000, this, [this] {
            if (recording())
                m_recorder->stop();
        });
    });
    connect(m_recorder, &GifRecorder::finished, this,
            [this, deadline, hwnd = info.window, clientHeight](const QString &path, bool) {
                deadline->stop();
                deadline->deleteLater();
                const qint64 bytes = QFileInfo(path).size();
                QImageReader reader(path);
                const QSize frame = reader.size();
                qInfo() << "record-window-smoke: finished" << path << bytes
                        << "frame" << frame << "clientHeight" << clientHeight;
                QFile::remove(path);
                WindowsWindowList::closeWindow(hwnd);
                if (bytes <= 0) {
                    QCoreApplication::exit(4);
                    return;
                }
                if (frame.isValid() && frame.height() <= clientHeight) {
                    qWarning() << "record-window-smoke: frame is client-only, title bar missing";
                    QCoreApplication::exit(7);
                    return;
                }
                QCoreApplication::exit(0);
            });
    connect(m_recorder, &GifRecorder::failed, this,
            [this, deadline, hwnd = info.window](const QString &e) {
                deadline->stop();
                deadline->deleteLater();
                WindowsWindowList::closeWindow(hwnd);
                qWarning() << "record-window-smoke: failed" << e;
                QCoreApplication::exit(5);
            });

    qInfo() << "record-window-smoke: starting" << info.title << info.frameGeometry;
    RecordingTarget target;
    target.source = RecordSource::Window;
    target.windowId = WindowsWindowList::idString(info.window);
    target.windowLabel = info.title;
    target.screen = QGuiApplication::screenAt(info.frameGeometry.center());
    if (!target.screen)
        target.screen = QGuiApplication::primaryScreen();
    m_recorder->start(GifRecorder::Gif, target, false);
}

void AppContext::devTestFreezeRecorder()
{
    if (!devBuild()) return;
    // SIGSTOP the live recording encoder, then press Stop: the stop-flush
    // watchdog must kill it (~25 s, UNISIC_STOP_STALL_MS to shorten) and the
    // salvage path must still convert the temp into a finished file.
    const bool frozen = m_recorder && m_recorder->devFreezeEncoderForTest();
    showToast(frozen
                  ? tr("Dev: recording encoder frozen (SIGSTOP) - press Stop to exercise the watchdog")
                  : tr("Dev: no live recording encoder to freeze - start a recording first"));
}

void AppContext::devTestPerAppAudio()
{
    if (!devBuild()) return;
    const QVariantList nodes = audioApplicationNodes();
    showToast(tr("Dev: per-app audio: %1")
                  .arg(!perAppAudioAvailable() ? QStringLiteral("SKIP")
                                               : QStringLiteral("PASS (%1 applications)").arg(nodes.size())));
}

void AppContext::devTestInstantReplay()
{
    if (!devBuild()) return;
    if (!recordingAvailable()) {
        showToast(tr("Dev: instant replay: recording unavailable"), true);
        return;
    }
    if (instantReplayActive())
        saveInstantReplay();
    else if (!recording())
        startInstantReplay();
}

// Encoder for the trim self-test fixtures: the checks exercise trimming, not a
// specific codec, and a mandatory libx264 failed fixture creation outright on
// GPL-less ffmpeg builds. Same fallback order as the recorder — x264, OpenH264,
// then the always-built-in mpeg4 (stream copy and packet keyframe flags are
// codec-agnostic, so every trim path still gets exercised).
static QStringList trimFixtureEncoderArgs()
{
    if (FfmpegUtil::encoderUsable(QStringLiteral("libx264")))
        return {QStringLiteral("-c:v"), QStringLiteral("libx264"),
                QStringLiteral("-preset"), QStringLiteral("ultrafast"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    if (FfmpegUtil::encoderUsable(QStringLiteral("libopenh264")))
        return {QStringLiteral("-c:v"), QStringLiteral("libopenh264"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
    return {QStringLiteral("-c:v"), QStringLiteral("mpeg4"),
            QStringLiteral("-q:v"), QStringLiteral("5"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")};
}

void AppContext::devTestTrimRecording()
{
    if (!devBuild()) return;
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty()) {
        showToast(tr("Dev: trim recording: ffmpeg unavailable"), true);
        return;
    }
    const QString path = QDir::temp().filePath(QStringLiteral("unisic-trim-dev.mp4"));
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this,
            [this, process, path](int code, QProcess::ExitStatus) {
        process->deleteLater();
        if (code == 0)
            openTrimRecording(path);
        else
            showToast(tr("Dev: trim recording: FAIL"), true);
    });
    // FailedToStart never emits finished — reap the QProcess on that path too.
    connect(process, &QProcess::errorOccurred, this,
            [this, process](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        process->deleteLater();
        showToast(tr("Dev: trim recording: FAIL"), true);
    });
    // Long enough, moving, and with a keyframe every second: the window has a
    // filmstrip whose tiles differ and real keyframe ticks to snap onto.
    QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-f"), QStringLiteral("lavfi"),
                     QStringLiteral("-i"), QStringLiteral("testsrc=size=320x180:rate=30:duration=8"),
                     QStringLiteral("-g"), QStringLiteral("30")};
    args << trimFixtureEncoderArgs() << path;
    process->start(ffmpeg, args);
}

void AppContext::devTestTrimCut()
{
    if (!devBuild()) return;
    trimCutCheck([this](const QString &result) {
        showToast(tr("Dev: trim cut: %1").arg(result), result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::trimCutCheck(std::function<void(const QString &)> done)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffmpeg.isEmpty() || ffprobe.isEmpty()) {
        done(QStringLiteral("SKIP (ffmpeg/ffprobe missing)"));
        return;
    }
    // A clip with a keyframe every 15 frames: the copy path needs somewhere to
    // snap to, and the moving pattern makes the filmstrip tiles differ.
    const QString source = QDir::temp().filePath(QStringLiteral("unisic-trimcheck.mp4"));
    QFile::remove(source);
    QStringList fixtureArgs{QStringLiteral("-y"), QStringLiteral("-nostats"),
                            QStringLiteral("-loglevel"), QStringLiteral("error"),
                            QStringLiteral("-f"), QStringLiteral("lavfi"),
                            QStringLiteral("-i"),
                            QStringLiteral("testsrc=size=160x90:rate=30:duration=3"),
                            QStringLiteral("-g"), QStringLiteral("15")};
    fixtureArgs << trimFixtureEncoderArgs() << source;
    QProcess::execute(ffmpeg, fixtureArgs);
    if (!QFileInfo::exists(source)) {
        done(QStringLiteral("FAIL (test clip)"));
        return;
    }
    const QString exact = QDir::temp().filePath(QStringLiteral("unisic-trimcheck-trimmed.mp4"));
    const QString copied = QDir::temp().filePath(QStringLiteral("unisic-trimcheck-copy-trimmed.mp4"));
    const QString copySource = QDir::temp().filePath(QStringLiteral("unisic-trimcheck-copy.mp4"));
    QFile::remove(exact);
    QFile::remove(copied);
    QFile::copy(source, copySource);

    // Same window the trim editor builds, on the same file.
    auto *probe = new TrimController(source, 3.0, 1.0 / 30, this);
    probe->buildFilmstrip(8, 48);
    probe->loadKeyframes();

    trimRecording(source, 0.5, 1.5, false);       // exact: re-encode
    trimRecording(copySource, 0.0, 1.0, true);    // lossless: stream copy

    QTimer::singleShot(3000, this, [this, probe, ffprobe, source, copySource,
                                    exact, copied, done] {
        const auto durationOf = [&ffprobe](const QString &path) -> qreal {
            QProcess p;
            p.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                              QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
                              QStringLiteral("-of"), QStringLiteral("default=nw=1:nk=1"), path});
            if (!p.waitForFinished(2000))
                return -1;
            return QString::fromLatin1(p.readAllStandardOutput().trimmed()).toDouble();
        };
        const qreal exactDuration = durationOf(exact);
        const qreal copyDuration = durationOf(copied);
        const bool exactOk = qAbs(exactDuration - 1.0) < 0.15;
        const bool copyOk = qAbs(copyDuration - 1.0) < 0.25;   // ends on a whole packet
        const bool stripOk = probe->filmstripState() == TrimController::Ready;
        const bool keyframesOk = probe->keyframes().size() >= 2;
        // Snapping may only move the in-point backwards, never past the ask.
        const bool snapOk = keyframesOk && probe->snapStart(1.2) <= 1.2 + 0.001;
        probe->deleteLater();
        // The cuts stay: they went through the real path, so history now points
        // at them. Only the generated sources are scratch. A stale pair from an
        // earlier run is what the removals at the top of this check clear.
        QFile::remove(source);
        QFile::remove(copySource);
        done(QStringLiteral("exact %1 (%2s), lossless %3 (%4s), filmstrip %5, keyframes %6")
                 .arg(exactOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                 .arg(exactDuration, 0, 'f', 2)
                 .arg(copyOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                 .arg(copyDuration, 0, 'f', 2)
                 .arg(stripOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                      keyframesOk && snapOk ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    });
}

void AppContext::devTestPauseExcise()
{
    if (!devBuild()) return;
    pauseExciseCheck([this](const QString &result) {
        showToast(tr("Dev: pause excise: %1").arg(result),
                  result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::pauseExciseCheck(std::function<void(const QString &)> done)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffmpeg.isEmpty() || ffprobe.isEmpty()) {
        done(QStringLiteral("SKIP (ffmpeg/ffprobe missing)"));
        return;
    }
    // A 3 s clip with audio; excising the middle second must yield ~2 s. This is
    // the same filtergraph the recorder runs when the user paused mid-capture.
    const QString source = QDir::temp().filePath(QStringLiteral("unisic-pausecheck-src.mkv"));
    const QString out = QDir::temp().filePath(QStringLiteral("unisic-pausecheck-out.mkv"));
    QFile::remove(source);
    QFile::remove(out);
    QStringList fixture{QStringLiteral("-y"), QStringLiteral("-nostats"),
                        QStringLiteral("-loglevel"), QStringLiteral("error"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("testsrc=size=160x120:rate=15:duration=3"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=3")};
    fixture << trimFixtureEncoderArgs() << QStringLiteral("-c:a") << QStringLiteral("flac")
            << QStringLiteral("-shortest") << source;
    QProcess::execute(ffmpeg, fixture);
    if (!QFileInfo::exists(source)) {
        done(QStringLiteral("FAIL (test clip)"));
        return;
    }
    const QList<QPair<qint64, qint64>> intervals{{1000, 2000}};
    QProcess::execute(ffmpeg, GifRecorder::pauseExciseArgs(source, out, intervals, true));
    if (!QFileInfo::exists(out)) {
        QFile::remove(source);
        done(QStringLiteral("FAIL (excise produced nothing)"));
        return;
    }
    QProcess p;
    p.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                      QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
                      QStringLiteral("-of"), QStringLiteral("default=nw=1:nk=1"), out});
    p.waitForFinished(2000);
    const qreal dur = QString::fromLatin1(p.readAllStandardOutput().trimmed()).toDouble();
    QFile::remove(source);
    QFile::remove(out);
    const bool ok = qAbs(dur - 2.0) < 0.3;
    done(QStringLiteral("%1 (%2s, expected ~2.0)")
             .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
             .arg(dur, 0, 'f', 2));
}

// The quality percent the user sets and the CRF ffmpeg gets are two units for
// one number. This pins the anchors and the round trip an upgraded config
// takes, so a config written before 0.8.3 keeps encoding exactly as it did.
static QString videoQualityCheck()
{
    if (UnisicVideo::crfFromPercent(0) != UnisicVideo::kCrfWorst
        || UnisicVideo::crfFromPercent(50) != 20
        || UnisicVideo::crfFromPercent(100) != 0)
        return QStringLiteral("FAIL (anchors moved)");
    for (int crf = 0; crf <= UnisicVideo::kCrfWorst; ++crf)
        if (UnisicVideo::crfFromPercent(UnisicVideo::percentFromCrf(crf)) != crf)
            return QStringLiteral("FAIL (crf %1 does not survive the migration)").arg(crf);
    int previous = UnisicVideo::crfFromPercent(0);
    for (int p = 1; p <= 100; ++p) {
        const int crf = UnisicVideo::crfFromPercent(p);
        if (crf > previous)
            return QStringLiteral("FAIL (%1%% is worse than %2%%)").arg(p).arg(p - 1);
        previous = crf;
    }
    return QStringLiteral("PASS (0%%=CRF%1, 50%%=CRF20, 100%%=CRF0, round trip exact)")
        .arg(UnisicVideo::kCrfWorst);
}

void AppContext::devTestVideoQuality()
{
    if (devBuild())
        showToast(tr("Dev: video quality scale: %1").arg(videoQualityCheck()));
}

void AppContext::devTestAudioTracks()
{
    if (!devBuild()) return;
    audioTracksCheck([this](const QString &result) {
        showToast(tr("Dev: separate audio tracks: %1").arg(result),
                  result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::audioTracksCheck(std::function<void(const QString &)> done)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffmpeg.isEmpty() || ffprobe.isEmpty()) {
        done(QStringLiteral("SKIP (ffmpeg/ffprobe missing)"));
        return;
    }
    const QStringList titles{tr("Mix"), tr("System audio"), tr("Microphone")};
    const QString source = QDir::temp().filePath(QStringLiteral("unisic-tracks-src.mkv"));
    const QString excised = QDir::temp().filePath(QStringLiteral("unisic-tracks-cut.mkv"));
    const QString out = QDir::temp().filePath(QStringLiteral("unisic-tracks-out.mp4"));
    for (const QString &f : {source, excised, out})
        QFile::remove(f);

    // Two sine tones stand in for the two capture sources, named and muxed the
    // way GifRecorder::start() names and muxes them with separate tracks on:
    // a full amix as track 1 (what a player plays), the stems behind it.
    QStringList fixture{QStringLiteral("-y"), QStringLiteral("-nostats"),
                        QStringLiteral("-loglevel"), QStringLiteral("error"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("testsrc=size=160x120:rate=15:duration=2"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=2"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("sine=frequency=880:sample_rate=48000:duration=2")};
    fixture << trimFixtureEncoderArgs()
            << QStringLiteral("-filter_complex")
            << QStringLiteral("[1:a][2:a]amix=inputs=2:duration=longest:normalize=0[mix]")
            << QStringLiteral("-map") << QStringLiteral("0:v:0")
            << QStringLiteral("-map") << QStringLiteral("[mix]")
            << QStringLiteral("-map") << QStringLiteral("1:a")
            << QStringLiteral("-map") << QStringLiteral("2:a");
    for (int i = 0; i < titles.size(); ++i)
        fixture << QStringLiteral("-metadata:s:a:%1").arg(i)
                << QStringLiteral("title=%1").arg(titles.at(i));
    fixture << QStringLiteral("-c:a") << QStringLiteral("flac")
            << QStringLiteral("-shortest") << source;
    QProcess::execute(ffmpeg, fixture);
    if (!QFileInfo::exists(source)) {
        done(QStringLiteral("FAIL (test clip)"));
        return;
    }

    // Matroska keeps a stream title; MP4 has no such field and stores the same
    // text as handler_name, so each container is probed for its own tag.
    const auto probe = [&ffprobe](const QString &file, const QString &tag) {
        QProcess p;
        p.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                          QStringLiteral("-select_streams"), QStringLiteral("a"),
                          QStringLiteral("-show_entries"),
                          QStringLiteral("stream_tags=%1").arg(tag),
                          QStringLiteral("-of"), QStringLiteral("default=nw=1:nk=1"), file});
        p.waitForFinished(4000);
        // ffprobe on Windows ends its lines in CRLF.
        QStringList tags;
        for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n')))
            if (!line.trimmed().isEmpty())
                tags << line.trimmed();
        return tags;
    };

    QProcess::execute(ffmpeg, GifRecorder::pauseExciseArgs(source, excised, {{500, 1000}}, true));
    const QStringList afterExcise = QFileInfo::exists(excised)
                                        ? probe(excised, QStringLiteral("title"))
                                        : QStringList();

    QStringList convert{QStringLiteral("-y"), QStringLiteral("-nostats"),
                        QStringLiteral("-loglevel"), QStringLiteral("error"),
                        QStringLiteral("-i"), QFileInfo::exists(excised) ? excised : source,
                        QStringLiteral("-c:v"), QStringLiteral("copy"),
                        QStringLiteral("-map"), QStringLiteral("0:v:0")};
    convert << GifRecorder::finalAudioArgs(/*webm=*/false, titles) << out;
    QProcess::execute(ffmpeg, convert);
    const QStringList afterConvert = QFileInfo::exists(out)
                                         ? probe(out, QStringLiteral("handler_name"))
                                         : QStringList();

    for (const QString &f : {source, excised, out})
        QFile::remove(f);
    const bool exciseOk = afterExcise == titles;
    const bool convertOk = afterConvert == titles;
    done(QStringLiteral("excise %1 (%2), MP4 %3 (%4)")
             .arg(exciseOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                  afterExcise.isEmpty() ? QStringLiteral("no tracks") : afterExcise.join(QStringLiteral(" + ")),
                  convertOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                  afterConvert.isEmpty() ? QStringLiteral("no tracks") : afterConvert.join(QStringLiteral(" + "))));
}

void AppContext::devTestAudioInputs()
{
    if (!devBuild()) return;
    if (!audioInputListAvailable()) {
        showToast(tr("Dev: audio inputs: %1").arg(QStringLiteral("SKIP (pw-dump missing)")));
        return;
    }
    const QVariantList devices = audioInputDevices();
    QStringList labels;
    for (const QVariant &device : devices)
        labels << device.toMap().value(QStringLiteral("label")).toString();
    showToast(tr("Dev: audio inputs: %1")
                  .arg(QStringLiteral("PASS (%1: %2)")
                           .arg(devices.size())
                           .arg(labels.join(QStringLiteral(", ")))));
}

void AppContext::devTestAudioCapture()
{
    if (!devBuild()) return;
    audioCaptureCheck([this](const QString &result) {
        showToast(tr("Dev: audio capture: %1").arg(result), result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::audioCaptureCheck(std::function<void(const QString &)> done)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffmpeg.isEmpty() || ffprobe.isEmpty()) {
        done(QStringLiteral("SKIP (ffmpeg/ffprobe missing)"));
        return;
    }
    struct Source {
        AudioCapture::Source source;
        QString name;
    };
    QList<Source> sources{{AudioCapture::Source::System, QStringLiteral("system")}};
    QStringList results;
    if (audioInputListAvailable() && audioInputDevices().isEmpty())
        results << QStringLiteral("microphone SKIP (no input device)");
    else
        sources.append({AudioCapture::Source::Microphone, QStringLiteral("microphone")});

    // One ffmpeg per source, one after the other, so a source that floods the
    // pipe faster than real time cannot hide behind one that does not.
    struct State {
        QList<Source> sources;
        QStringList results;
        std::function<void()> next;
    };
    auto state = std::make_shared<State>();
    state->sources = sources;
    state->results = results;
    state->next = [this, state, ffmpeg, ffprobe, done] {
        if (state->sources.isEmpty()) {
            done(state->results.join(QStringLiteral(", ")));
            state->next = nullptr; // breaks the self-reference
            return;
        }
        const Source s = state->sources.takeFirst();
        QString error;
        std::shared_ptr<AudioCapture> capture =
            AudioCapture::open(s.source, m_settings->microphoneSource(), &error);
        if (!capture) {
            state->results << QStringLiteral("%1 FAIL (%2)").arg(s.name, error);
            QTimer::singleShot(0, this, state->next);
            return;
        }
        const QString out = QDir::temp().filePath(QStringLiteral("unisic-audiocapture-%1.wav").arg(s.name));
        QFile::remove(out);
        QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                         QStringLiteral("-loglevel"), QStringLiteral("error")};
        args << capture->ffmpegInput() << QStringLiteral("-t") << QStringLiteral("1") << out;
        auto *proc = new QProcess(this);
        proc->setProcessChannelMode(QProcess::MergedChannels);
        auto clock = std::make_shared<QElapsedTimer>();
        // A source that delivers nothing at all would hold ffmpeg forever.
        QTimer::singleShot(10000, proc, [proc] { proc->kill(); });
        connect(proc, &QProcess::errorOccurred, this, [this, proc, state, s](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            proc->deleteLater();
            state->results << QStringLiteral("%1 FAIL (ffmpeg did not start)").arg(s.name);
            QTimer::singleShot(0, this, state->next);
        });
        connect(proc, &QProcess::finished, this,
                [this, proc, state, s, out, ffprobe, clock, capture](int code, QProcess::ExitStatus status) mutable {
            const qint64 ms = clock->elapsed();
            const QString log = QString::fromUtf8(proc->readAll()).trimmed();
            proc->deleteLater();
            capture.reset();
            QProcess probe;
            probe.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                                  QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
                                  QStringLiteral("-of"), QStringLiteral("csv=p=0"), out});
            probe.waitForFinished(4000);
            bool parsed = false;
            const double seconds = QString::fromUtf8(probe.readAllStandardOutput()).trimmed().toDouble(&parsed);
            QFile::remove(out);
            // ffmpeg stops after one second of samples: a file that is a second
            // long but filled faster than that would be silence pulled forward.
            const bool ok = status == QProcess::NormalExit && code == 0 && parsed
                            && seconds > 0.95 && seconds < 1.05 && ms >= 900;
            state->results << QStringLiteral("%1 %2 (%3 s in %4 ms%5)")
                                  .arg(s.name, ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                                       parsed ? QString::number(seconds, 'f', 3) : QStringLiteral("?"))
                                  .arg(ms)
                                  .arg(ok || log.isEmpty() ? QString() : QStringLiteral(": ") + log.left(160));
            QTimer::singleShot(0, this, state->next);
        });
        clock->start();
        proc->start(ffmpeg, args);
    };
    // Never state->next() directly: its last run clears state->next, which
    // must not be the object executing.
    QTimer::singleShot(0, this, state->next);
}

void AppContext::devTestTrimAudio()
{
    if (!devBuild()) return;
    trimAudioCheck([this](const QString &result) {
        showToast(tr("Dev: trim audio edit: %1").arg(result),
                  result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::trimAudioCheck(std::function<void(const QString &)> done)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffmpeg.isEmpty() || ffprobe.isEmpty()) {
        done(QStringLiteral("SKIP (ffmpeg/ffprobe missing)"));
        return;
    }
    const QString source = QDir::temp().filePath(QStringLiteral("unisic-trimaudio-src.mkv"));
    const QString out = QDir::temp().filePath(QStringLiteral("unisic-trimaudio-out.mp4"));
    for (const QString &f : {source, out})
        QFile::remove(f);

    QStringList fixture{QStringLiteral("-y"), QStringLiteral("-nostats"),
                        QStringLiteral("-loglevel"), QStringLiteral("error"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("testsrc=size=160x120:rate=15:duration=2"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=2"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("sine=frequency=880:sample_rate=48000:duration=2")};
    fixture << trimFixtureEncoderArgs()
            << QStringLiteral("-map") << QStringLiteral("0:v:0")
            << QStringLiteral("-map") << QStringLiteral("1:a")
            << QStringLiteral("-map") << QStringLiteral("2:a")
            << QStringLiteral("-c:a") << QStringLiteral("flac")
            << QStringLiteral("-shortest") << source;
    QProcess::execute(ffmpeg, fixture);
    if (!QFileInfo::exists(source)) {
        done(QStringLiteral("FAIL (test clip)"));
        return;
    }

    // The exact shape trimRecording builds for an edited lossless cut: video
    // stream copy, first track dropped, second attenuated to 50%.
    QStringList cut{QStringLiteral("-y"), QStringLiteral("-nostats"),
                    QStringLiteral("-loglevel"), QStringLiteral("error"),
                    QStringLiteral("-ss"), QStringLiteral("0.000"),
                    QStringLiteral("-i"), source,
                    QStringLiteral("-t"), QStringLiteral("1.000"),
                    QStringLiteral("-avoid_negative_ts"), QStringLiteral("make_zero"),
                    QStringLiteral("-map"), QStringLiteral("0:v:0"),
                    QStringLiteral("-c:v"), QStringLiteral("copy")};
    cut << GifRecorder::audioEditArgs(/*webm=*/false, {-1.0, 0.5}) << out;
    QProcess::execute(ffmpeg, cut);

    const auto countAudio = [&ffprobe](const QString &file) {
        if (!QFileInfo::exists(file))
            return -1;
        QProcess probe;
        probe.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                              QStringLiteral("-select_streams"), QStringLiteral("a"),
                              QStringLiteral("-show_entries"), QStringLiteral("stream=index"),
                              QStringLiteral("-of"), QStringLiteral("csv=p=0"), file});
        probe.waitForFinished(4000);
        return int(QString::fromUtf8(probe.readAllStandardOutput())
                       .split(QLatin1Char('\n'), Qt::SkipEmptyParts).size());
    };
    const int editStreams = countAudio(out);

    // Remix variant: the same cut on a mix+stems recording - the mix (track 0)
    // must come back rebuilt, the muted stem gone: 2 streams survive of 3.
    const QString remixOut = QDir::temp().filePath(QStringLiteral("unisic-trimaudio-remix.mkv"));
    QFile::remove(remixOut);
    QStringList remixCut{QStringLiteral("-y"), QStringLiteral("-nostats"),
                         QStringLiteral("-loglevel"), QStringLiteral("error"),
                         QStringLiteral("-ss"), QStringLiteral("0.000"),
                         QStringLiteral("-i"), source,
                         QStringLiteral("-t"), QStringLiteral("1.000"),
                         QStringLiteral("-avoid_negative_ts"), QStringLiteral("make_zero"),
                         QStringLiteral("-map"), QStringLiteral("0:v:0"),
                         QStringLiteral("-c:v"), QStringLiteral("copy")};
    // The 2-track fixture stands in for mix+stem: track 0 as "mix", track 1
    // kept at 50% - remix output = rebuilt mix + that stem.
    remixCut << GifRecorder::audioRemixArgs(/*webm=*/false, {1.0, 0.5}, 0,
                                            QStringLiteral("Mix"))
             << remixOut;
    QProcess::execute(ffmpeg, remixCut);
    const int remixStreams = countAudio(remixOut);

    for (const QString &f : {source, out, remixOut})
        QFile::remove(f);
    const bool editOk = editStreams == 1;
    const bool remixOk = remixStreams == 2;
    done(QStringLiteral("edit %1 (%2 streams), remix %3 (%4 streams)")
             .arg(editOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
             .arg(editStreams)
             .arg(remixOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
             .arg(remixStreams));
}

void AppContext::devTestCursorCapability()
{
    if (devBuild())
        showToast(tr("Dev: screenshot cursor: %1")
                      .arg(capScreenshotCursor() ? QStringLiteral("PASS")
                                                 : QStringLiteral("SKIP")));
}

// EditShapes round-trip: place a text shape, select it, restyle + move it,
// assert the item changed and one undo restores it.
static QString shapeEditCheck()
{
    AnnotationCanvas c;
    QImage base(200, 120, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    c.setImage(base);
    c.commitText(40, 40, QStringLiteral("hi"));
    if (c.annotCount() != 1)
        return QStringLiteral("FAIL (text not placed)");
    c.setTool(AnnotationCanvas::EditShapes);
    c.selectAnnotAt(45, 45);
    if (!c.hasAnnotSelection())
        return QStringLiteral("FAIL (hit-test missed the text)");
    const QImage before = c.rendered();
    c.setStrokeColor(QColor(Qt::blue));
    c.nudgeSelectedAnnot(15, 0);
    const QImage after = c.rendered();
    if (before == after)
        return QStringLiteral("FAIL (restyle/move did not change the render)");
    c.undo(); // undoes the nudge...
    c.undo(); // ...and the color change (coalesced separately)
    if (c.annotCount() != 1)
        return QStringLiteral("FAIL (undo lost the shape)");

    // Rotation: a drawn rectangle keeps its handles and grip, and turning it has
    // to move the render AND the hit test together (a rotated shape that still
    // selects at its old, axis-aligned place is the failure mode).
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } r;
    r.setWidth(200);
    r.setHeight(120);
    r.setImage(base);
    r.setTool(AnnotationCanvas::Rect);
    r.setShapeFillEnabled(true);
    {
        const QPointF from(40, 50), to(160, 70); // 120x20 about (100,60)
        QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        r.mousePressEvent(&p);
        QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        r.mouseMoveEvent(&m);
        QMouseEvent rel(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        r.mouseReleaseEvent(&rel);
    }
    if (r.annotCount() != 1 || !r.hasAnnotSelection())
        return QStringLiteral("FAIL (drawn rectangle did not stay selected)");
    const QImage flat = r.rendered();
    r.rotateSelectedAnnot(90);
    if (r.rendered() == flat)
        return QStringLiteral("FAIL (rotation did not change the render)");
    r.selectAnnotAt(100, 20); // inside only once turned (20x120 about (100,60))
    if (!r.hasAnnotSelection())
        return QStringLiteral("FAIL (hit-test did not follow the rotation)");
    return QStringLiteral("PASS (select, restyle, move, rotate, undo)");
}

void AppContext::devTestShapeEdit()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: shape edit: %1").arg(shapeEditCheck()));
}

// Capture-on-release: a synthetic selection drag must confirm exactly once on
// release with the toggle on, and never with it off (dev button + smoke step).
static QString captureOnReleaseCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } c;
    c.setWidth(100);
    c.setHeight(100);
    QImage base(100, 100, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    c.setImage(base);
    c.setSelectionMode(true);
    c.setConfirmOnRelease(true);
    int confirms = 0;
    QObject::connect(&c, &AnnotationCanvas::selectionConfirmed, &c, [&confirms] { ++confirms; });
    const auto drag = [&c](QPointF from, QPointF to) {
        QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        c.mousePressEvent(&p);
        QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        c.mouseMoveEvent(&m);
        QMouseEvent r(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        c.mouseReleaseEvent(&r);
    };
    drag({10, 10}, {80, 60});
    if (confirms != 1)
        return QStringLiteral("FAIL (drag release confirmed %1x, expected once)").arg(confirms);
    c.setConfirmOnRelease(false);
    drag({85, 80}, {95, 95}); // outside the first selection: a fresh drag
    if (confirms != 1)
        return QStringLiteral("FAIL (confirmed with the toggle off)");
    return QStringLiteral("PASS (release confirms once; off = no confirm)");
}

void AppContext::devTestCaptureOnRelease()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: capture on release: %1").arg(captureOnReleaseCheck()));
}

// Overlay mode identity (issue #98): the overlay must be able to say which
// capture opened it. The name is what crosses into QML as the `overlayPurpose`
// context property, so every purpose needs its own, and every one of them has
// to be a string OverlayWindow.qml actually switches on - a typo on either side
// silently falls back to "screenshot" over a running recording, which is
// exactly the confusion the badge exists to end (dev button + smoke step).
static QString overlayModeCheck(Settings *settings)
{
    using P = OverlayController::Purpose;
    const struct { P purpose; const char *name; } expected[] = {
        {P::Shot, "shot"}, {P::Measure, "measure"}, {P::Ocr, "ocr"},
        {P::Gif, "gif"}, {P::Video, "video"},
    };
    QStringList seen;
    for (const auto &e : expected) {
        const QString got = OverlayController::purposeName(e.purpose);
        if (got != QLatin1String(e.name))
            return QStringLiteral("FAIL (%1 named '%2', expected '%3')")
                .arg(QLatin1String(e.name), got, QLatin1String(e.name));
        if (seen.contains(got))
            return QStringLiteral("FAIL ('%1' used by two modes)").arg(got);
        seen.append(got);
    }
    if (!settings)
        return QStringLiteral("FAIL (no settings)");
    const bool was = settings->overlayModeBadge();
    settings->setOverlayModeBadge(!was);
    const bool flipped = settings->overlayModeBadge() != was;
    settings->setOverlayModeBadge(was);
    if (!flipped || settings->overlayModeBadge() != was)
        return QStringLiteral("FAIL (the preference does not round-trip)");
    return QStringLiteral("PASS (%1; preference round-trips, left %2)")
        .arg(seen.join(QLatin1Char('/')), was ? QStringLiteral("on") : QStringLiteral("off"));
}

void AppContext::devTestOverlayMode()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: overlay mode badge: %1").arg(overlayModeCheck(settings())));
}

// A Repeater delegate has no QObject parent, so findChild never reaches it;
// only the visual tree does.
static QQuickItem *findVisualChild(QQuickItem *root, const QString &name)
{
    for (QQuickItem *child : root->childItems()) {
        if (child->objectName() == name)
            return child;
        if (QQuickItem *hit = findVisualChild(child, name))
            return hit;
    }
    return nullptr;
}

// The overlay-settings preview is the only place those options can be SEEN
// without starting a capture, so a preview that has drifted from the overlay is
// worse than none: it teaches the wrong thing. Two ways it can drift, both
// checked here against the real component - a capture purpose it has no entry
// for (the badge would read "Screenshot" over a recording), and a toolbar
// position whose clamp lets the bar leave the mock screen (the drop-down would
// look broken for a position that works).
QString AppContext::overlayPreviewCheck()
{
    if (!m_engine)
        return QStringLiteral("FAIL (no QML engine)");
    Settings *s = settings();
    if (!s)
        return QStringLiteral("FAIL (no settings)");

    QQmlComponent component(m_engine,
                            QUrl(QStringLiteral("qrc:/qt/qml/Unisic/qml/components/UOverlayPreview.qml")));
    if (component.status() != QQmlComponent::Ready)
        return QStringLiteral("FAIL (preview %1: %2)")
            .arg(component.status() == QQmlComponent::Loading ? QStringLiteral("still loading")
                                                              : QStringLiteral("not ready"),
                 component.errorString().simplified());
    std::unique_ptr<QObject> obj(component.create());
    auto *item = qobject_cast<QQuickItem *>(obj.get());
    if (!item)
        return QStringLiteral("FAIL (preview create: %1)").arg(component.errorString().simplified());

    // A size the mock scene can be laid out in; nothing is shown on screen.
    constexpr qreal kW = 400;
    constexpr qreal kH = 200;
    item->setWidth(kW);
    item->setHeight(kH);

    const QVariantList modes = item->property("modes").toList();
    for (const auto purpose : {OverlayController::Purpose::Shot, OverlayController::Purpose::Measure,
                               OverlayController::Purpose::Ocr, OverlayController::Purpose::Gif,
                               OverlayController::Purpose::Video}) {
        const QString name = OverlayController::purposeName(purpose);
        bool found = false;
        for (const QVariant &m : modes) {
            const QVariantMap entry = m.toMap();
            if (entry.value(QStringLiteral("id")).toString() != name)
                continue;
            found = true;
            if (entry.value(QStringLiteral("label")).toString().isEmpty()
                || entry.value(QStringLiteral("iconName")).toString().isEmpty())
                return QStringLiteral("FAIL ('%1' has no label or icon)").arg(name);
            break;
        }
        if (!found)
            return QStringLiteral("FAIL (no preview entry for '%1')").arg(name);
        item->setProperty("purpose", name);
        if (!item->property("modeColor").value<QColor>().isValid())
            return QStringLiteral("FAIL ('%1' has no mode colour)").arg(name);
    }
    if (modes.size() != 5)
        return QStringLiteral("FAIL (%1 preview entries, expected 5)").arg(modes.size());

    auto *bar = item->findChild<QQuickItem *>(QStringLiteral("overlayPreviewToolbar"));
    if (!bar)
        return QStringLiteral("FAIL (no toolbar in the preview)");
    const QString wasPos = s->overlayToolbarPosition();
    const QStringList positions = {QStringLiteral("follow"),        QStringLiteral("top-left"),
                                   QStringLiteral("top-center"),    QStringLiteral("top-right"),
                                   QStringLiteral("middle-left"),   QStringLiteral("middle-center"),
                                   QStringLiteral("middle-right"),  QStringLiteral("bottom-left"),
                                   QStringLiteral("bottom-center"), QStringLiteral("bottom-right")};
    for (const QString &pos : positions) {
        s->setOverlayToolbarPosition(pos);
        if (bar->x() < 0 || bar->y() < 0 || bar->x() + bar->width() > kW
            || bar->y() + bar->height() > kH) {
            s->setOverlayToolbarPosition(wasPos);
            return QStringLiteral("FAIL ('%1' puts the toolbar at %2,%3 outside the screen)")
                .arg(pos)
                .arg(qRound(bar->x()))
                .arg(qRound(bar->y()));
        }
    }
    s->setOverlayToolbarPosition(wasPos);

    // Icon size: the preview's toolbar icons follow the setting, an odd size
    // snaps to the even step, and a value outside the slider falls back to 24.
    // The icon is a ToolChip, the overlay's own: the chip stays 40 px and its
    // iconSize is what the icon inside is drawn at.
    auto *icon = findVisualChild(bar, QStringLiteral("overlayPreviewToolbarIcon"));
    if (!icon)
        return QStringLiteral("FAIL (no icon in the preview toolbar)");
    const int wasIconSize = s->overlayIconSize();
    for (const auto &[stored, shown] : {std::pair{16, 16}, std::pair{24, 24}, std::pair{26, 26}, std::pair{19, 20}, std::pair{7, 24}, std::pair{40, 24}}) {
        s->setOverlayIconSize(stored);
        const int drawn = icon->property("iconSize").toInt();
        if (drawn != shown) {
            s->setOverlayIconSize(wasIconSize);
            return QStringLiteral("FAIL (icon size %1 draws %2 px, expected %3)")
                .arg(stored).arg(drawn).arg(shown);
        }
    }
    s->setOverlayIconSize(wasIconSize);

    // The two mode-indicator styles: exactly one indicator is drawn for each,
    // and the glyph one has to be BOTH cut and still standing - the selection
    // is a hole in it, so a mock selection that missed it entirely would show
    // an uncut glyph and one that swallowed it whole would show nothing.
    auto *badge = item->findChild<QQuickItem *>(QStringLiteral("overlayPreviewBadge"));
    auto *glyph = item->findChild<QQuickItem *>(QStringLiteral("overlayPreviewModeIcon"));
    auto *scene = item->findChild<QQuickItem *>(QStringLiteral("overlayPreviewScene"));
    if (!badge || !glyph || !scene)
        return QStringLiteral("FAIL (no mode indicator in the preview)");
    const bool wasBadge = s->overlayModeBadge();
    const QString wasStyle = s->overlayModeStyle();
    const auto restore = [&] {
        s->setOverlayModeBadge(wasBadge);
        s->setOverlayModeStyle(wasStyle);
    };
    s->setOverlayModeBadge(true);
    for (const QString &style : {QStringLiteral("badge"), QStringLiteral("icon")}) {
        s->setOverlayModeStyle(style);
        const bool wantIcon = style == QStringLiteral("icon");
        if (badge->isVisible() == wantIcon || glyph->isVisible() != wantIcon) {
            restore();
            return QStringLiteral("FAIL ('%1' draws badge=%2 icon=%3)")
                .arg(style)
                .arg(badge->isVisible())
                .arg(glyph->isVisible());
        }
        if (!wantIcon)
            continue;
        const QRectF sel = scene->property("sel").toRectF();
        if (glyph->property("hole").toRectF() != sel) {
            restore();
            return QStringLiteral("FAIL (the glyph is not cut by the selection)");
        }
        const qreal side = glyph->property("box").toReal();
        const QRectF box(glyph->property("glyphX").toReal(), glyph->property("glyphY").toReal(),
                         side, side);
        if (!sel.intersects(box) || sel.contains(box)) {
            restore();
            return QStringLiteral("FAIL (the mock selection %1 the glyph instead of cutting it)")
                .arg(sel.intersects(box) ? QStringLiteral("swallows") : QStringLiteral("misses"));
        }
    }
    s->setOverlayModeBadge(false);
    if (badge->isVisible() || glyph->isVisible()) {
        restore();
        return QStringLiteral("FAIL (the mode indicator survives its own switch)");
    }
    restore();
    return QStringLiteral("PASS (5 modes, %1 toolbar positions on screen, 6 icon sizes, 2 indicator styles)")
        .arg(positions.size());
}

void AppContext::devTestOverlayPreview()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: overlay preview: %1").arg(overlayPreviewCheck()));
}

// Magnifier round-trip: a synthetic drag over a marked source region must place
// a loupe that shows those pixels enlarged (2x, centred on the source). The
// probe point 6 px off-centre is inside the MAGNIFIED marker but outside the
// source marker, so it distinguishes a real 2x loupe from a 1:1 copy.
static QString magnifyCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } c;
    c.setWidth(200);
    c.setHeight(200);
    QImage base(200, 200, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    {
        QPainter p(&base);
        p.fillRect(QRect(66, 66, 8, 8), QColor(220, 30, 40)); // marker at the source centre
    }
    c.setImage(base);
    c.setTool(AnnotationCanvas::Magnify);
    const auto drag = [&c](QPointF from, QPointF to) {
        QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        c.mousePressEvent(&p);
        QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        c.mouseMoveEvent(&m);
        QMouseEvent r(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        c.mouseReleaseEvent(&r);
    };
    drag({50, 50}, {90, 90});   // source = 40x40 centred on (70,70)
    if (c.annotCount() != 1)
        return QStringLiteral("FAIL (loupe not placed)");
    const QImage out = c.rendered();
    const QColor centre = out.pixelColor(70, 70);
    if (centre.red() < 150 || centre.green() > 120)
        return QStringLiteral("FAIL (loupe centre is not the magnified marker)");
    const QColor offCentre = out.pixelColor(76, 70);
    if (offCentre.red() < 150 || offCentre.green() > 120)
        return QStringLiteral("FAIL (loupe does not magnify - 2x expected)");
    return QStringLiteral("PASS (loupe placed, centred, 2x)");
}

void AppContext::devTestMagnify()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: magnifier: %1").arg(magnifyCheck()));
}

// Spotlight: a drag cuts an undimmed hole, the rest of the picture is darkened
// (dev button + smoke step).
static QString spotlightCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } c;
    c.setWidth(200);
    c.setHeight(200);
    QImage base(200, 200, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    c.setImage(base);
    c.setTool(AnnotationCanvas::Spotlight);
    c.setSpotlightShape(1);
    const QPointF from(40, 40), to(160, 160);
    QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    c.mousePressEvent(&p);
    QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    c.mouseMoveEvent(&m);
    QMouseEvent r(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    c.mouseReleaseEvent(&r);
    if (c.annotCount() != 1)
        return QStringLiteral("FAIL (spotlight not placed)");
    const QImage out = c.rendered();
    if (out.pixelColor(100, 100).lightness() < 240)
        return QStringLiteral("FAIL (the hole is dimmed)");
    if (out.pixelColor(10, 10).lightness() > 200)
        return QStringLiteral("FAIL (outside the hole is not dimmed)");
    if (out.pixelColor(44, 44).lightness() > 200)
        return QStringLiteral("FAIL (ellipse hole left its corners undimmed)");
    return QStringLiteral("PASS (ellipse hole lit, the rest dimmed)");
}

void AppContext::devTestSpotlight()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: spotlight: %1").arg(spotlightCheck()));
}

// Whole-picture rotate, flip and resize from the editor's More menu: a corner
// marker lands where each step says, and undo walks all three back
// (dev button + smoke step).
static QString imageTransformCheck()
{
    AnnotationCanvas c;
    QImage base(30, 20, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    base.setPixelColor(0, 0, Qt::red);
    c.setImage(base);
    const auto redAt = [&c](int x, int y) {
        const QColor px = c.rendered().pixelColor(x, y);
        return px.red() > 200 && px.green() < 60;
    };
    c.rotateImage(true);
    if (c.imageSize() != QSize(20, 30) || !redAt(19, 0))
        return QStringLiteral("FAIL (rotate right)");
    c.flipImage(true);
    if (!redAt(0, 0))
        return QStringLiteral("FAIL (flip horizontally)");
    if (!c.scaleImage(40, 60) || c.imageSize() != QSize(40, 60) || !redAt(0, 0))
        return QStringLiteral("FAIL (resize)");
    if (c.scaleImage(16385, 1))
        return QStringLiteral("FAIL (resize over the cap accepted)");
    c.undo();
    c.undo();
    c.undo();
    if (c.imageSize() != QSize(30, 20) || !redAt(0, 0) || c.canUndo())
        return QStringLiteral("FAIL (undo did not restore the original)");
    return QStringLiteral("PASS (rotate, flip, resize, undo)");
}

void AppContext::devTestImageTransform()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: rotate and resize: %1").arg(imageTransformCheck()));
}

// Cut out: a drag taller than wide removes those rows and joins the rest, a
// strip as wide as the picture is refused, undo restores (dev button + smoke
// step).
static QString cutOutCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } c;
    c.setWidth(200);
    c.setHeight(200);
    QImage base(200, 200, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    QPainter(&base).fillRect(QRect(0, 100, 200, 20), Qt::red);
    c.setImage(base);
    c.setTool(AnnotationCanvas::CutOut);
    const QPointF from(50, 100), to(55, 120);
    QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    c.mousePressEvent(&p);
    QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    c.mouseMoveEvent(&m);
    QMouseEvent r(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    c.mouseReleaseEvent(&r);
    if (c.imageSize() != QSize(200, 180))
        return QStringLiteral("FAIL (the drag did not cut 20 rows)");
    if (c.rendered().pixelColor(50, 105).red() < 200 || c.rendered().pixelColor(50, 105).green() < 200)
        return QStringLiteral("FAIL (the cut strip is still in the picture)");
    if (!c.cutOut(true, 0, 50) || c.imageSize() != QSize(150, 180))
        return QStringLiteral("FAIL (cutting columns)");
    if (c.cutOut(true, 0, 150))
        return QStringLiteral("FAIL (a strip as wide as the picture was accepted)");
    c.undo();
    c.undo();
    if (c.imageSize() != QSize(200, 200) || c.canUndo())
        return QStringLiteral("FAIL (undo did not restore the original)");
    return QStringLiteral("PASS (rows by drag, columns, refusal, undo)");
}

void AppContext::devTestCutOut()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: cut out: %1").arg(cutOutCheck()));
}

// Sticker tool: a click stamps the mouse pointer, a drag stamps an emoji sized
// to the box (in colour when the system has a colour emoji font), and a
// picture file goes in as an image. Each is one undo step.
static QString stickerCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
        using AnnotationCanvas::mouseMoveEvent;
        using AnnotationCanvas::mouseReleaseEvent;
    } c;
    c.setWidth(300);
    c.setHeight(300);
    QImage base(300, 300, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    c.setImage(base);
    c.setTool(AnnotationCanvas::Sticker);
    c.setSticker(QStringLiteral("pointer"));
    const auto gesture = [&c](QPointF from, QPointF to) {
        QMouseEvent p(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        c.mousePressEvent(&p);
        if (to != from) {
            QMouseEvent m(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            c.mouseMoveEvent(&m);
        }
        QMouseEvent r(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        c.mouseReleaseEvent(&r);
    };
    const auto count = [&c](const QRect &r, auto pred) {
        const QImage out = c.rendered();
        int n = 0;
        for (int y = r.top(); y <= r.bottom(); ++y)
            for (int x = r.left(); x <= r.right(); ++x)
                n += pred(out.pixelColor(x, y));
        return n;
    };
    const auto dark = [](const QColor &col) { return col.lightness() < 100; };
    gesture({50, 50}, {50, 50});
    if (c.annotCount() != 1 || count(QRect(50, 50, 18, 26), dark) < 20)
        return QStringLiteral("FAIL (a click did not stamp the pointer at its tip)");

    c.setSticker(QStringLiteral("\U0001F600"));
    gesture({150, 150}, {250, 250});
    if (c.annotCount() != 2)
        return QStringLiteral("FAIL (no glyph for the emoji - is an emoji font installed?)");
    const int colour = count(QRect(150, 150, 100, 100),
                             [](const QColor &col) { return col.hsvSaturation() > 120 && col.value() > 120; });
    const QString emoji = colour > 500 ? QStringLiteral("colour emoji")
                                       : QStringLiteral("monochrome emoji, no colour emoji font");

    QTemporaryDir dir;
    QImage red(40, 30, QImage::Format_RGB32);
    red.fill(Qt::red);
    const QString path = dir.filePath(QStringLiteral("sticker.png"));
    if (!dir.isValid() || !red.save(path) || !c.insertImageFile(path, 100, 250)
        || c.rendered().pixelColor(100, 250) != QColor(Qt::red))
        return QStringLiteral("FAIL (a picture file was not inserted)");
    for (int i = 0; i < 3; ++i)
        c.undo();
    if (c.annotCount() != 0 || c.canUndo())
        return QStringLiteral("FAIL (three stickers were not three undo steps)");
    return QStringLiteral("PASS (pointer by click, %1 by drag, picture file, undo)").arg(emoji);
}

void AppContext::devTestStickers()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: stickers: %1").arg(stickerCheck()));
}

// Eyedropper tool: a click adopts the pixel under the cursor as the stroke
// colour (dev button + smoke step).
static QString eyedropperCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::mousePressEvent;
    } c;
    c.setWidth(200);
    c.setHeight(200);
    QImage base(200, 200, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    const QColor target(17, 153, 59);
    {
        QPainter p(&base);
        p.fillRect(QRect(80, 80, 20, 20), target); // a known opaque patch
    }
    c.setImage(base);
    c.setStrokeColor(Qt::white);
    c.setTool(AnnotationCanvas::Eyedropper);
    const QPointF at(90, 90); // renderScale is 1.0 in tests, so item == image
    QMouseEvent press(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    c.mousePressEvent(&press);
    const QColor got = c.strokeColor();
    if (got.red() != target.red() || got.green() != target.green() || got.blue() != target.blue())
        return QStringLiteral("FAIL (picked %1, expected %2)").arg(got.name(), target.name());
    return QStringLiteral("PASS (stroke colour adopted from pixel)");
}

void AppContext::devTestEyedropper()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: eyedropper: %1").arg(eyedropperCheck()));
}

// Pixel loupe (region overlay): the panel must appear once the pointer hovers
// in selection mode, flip away from the item edges so it never covers the
// pixels being aimed at, zoom one step per scroll notch within its 5–16 range,
// collapse when scrolled out below the minimum (and revive on scroll up),
// report the centre pixel's hex for the overlay's C key (and nothing once it is
// gone), and stay out of the exported render (dev button + smoke step).
static QString pixelLoupeCheck()
{
    struct Probe final : AnnotationCanvas {
        using AnnotationCanvas::hoverMoveEvent;
        using AnnotationCanvas::wheelEvent;
    } c;
    c.setWidth(500);
    c.setHeight(400);
    QImage base(500, 400, QImage::Format_ARGB32_Premultiplied);
    base.fill(Qt::white);
    base.setPixelColor(50, 50, QColor(0x12, 0xAB, 0xEF));
    c.setImage(base);
    c.setSelectionMode(true);
    c.setPixelLoupe(true);
    c.setPixelLoupeZoom(8);
    if (!c.pixelLoupeRect().isEmpty() || !c.loupeColorHex().isEmpty())
        return QStringLiteral("FAIL (loupe visible before any hover)");
    const auto hover = [&c](QPointF at) {
        QHoverEvent e(QEvent::HoverMove, at, at, at);
        c.hoverMoveEvent(&e);
    };
    hover({50, 50});
    const QRectF nearOrigin = c.pixelLoupeRect();
    if (nearOrigin.isEmpty() || nearOrigin.left() <= 50 || nearOrigin.top() <= 50)
        return QStringLiteral("FAIL (loupe not offset below-right of the cursor)");
    if (c.loupeColorHex() != QLatin1String("#12ABEF"))
        return QStringLiteral("FAIL (C would copy %1, not the hovered #12ABEF)").arg(c.loupeColorHex());
    hover({490, 390});
    const QRectF nearCorner = c.pixelLoupeRect();
    if (nearCorner.isEmpty() || nearCorner.right() >= 490 || nearCorner.bottom() >= 390)
        return QStringLiteral("FAIL (loupe does not flip away from the item edge)");
    const auto wheel = [&c](int delta) {
        QWheelEvent e(c.hoverPoint(), c.hoverPoint(), QPoint(), QPoint(0, delta),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        c.wheelEvent(&e);
    };
    wheel(120);
    if (c.pixelLoupeZoom() != 9)
        return QStringLiteral("FAIL (scroll did not raise the zoom by one)");
    for (int i = 0; i < 20; ++i)
        wheel(-120);
    if (c.pixelLoupeZoom() != 5)
        return QStringLiteral("FAIL (zoom did not clamp at 5)");
    if (!c.pixelLoupeRect().isEmpty())
        return QStringLiteral("FAIL (loupe did not collapse when scrolled out)");
    if (!c.loupeColorHex().isEmpty())
        return QStringLiteral("FAIL (C still copies a colour with the loupe collapsed)");
    wheel(120);
    if (c.pixelLoupeRect().isEmpty())
        return QStringLiteral("FAIL (scroll up did not revive the collapsed loupe)");
    if (c.rendered() != base)
        return QStringLiteral("FAIL (loupe leaked into the exported render)");
    return QStringLiteral("PASS (follows hover, edge flip, scroll 5-16, collapse/revive, C copies hex, not exported)");
}

void AppContext::devTestPixelLoupe()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: pixel loupe: %1").arg(pixelLoupeCheck()));
}

// Applies both OCR text-selection actions to real Tesseract glyph geometry.
// The canvas API itself owns the per-line batching; this harness verifies the
// action leaves exportable annotations and still has exactly one undo step.
static QString ocrHighlightCheck(const QVector<OcrWord> &words)
{
    if (words.isEmpty())
        return QStringLiteral("FAIL (no glyphs)");
    AnnotationCanvas canvas;
    const QImage base = ocrBoxTestImage();
    canvas.setImage(base);
    canvas.setOcrMode(true);
    canvas.setOcrWords(words);
    canvas.ocrSelectAll();
    if (!canvas.highlightOcrSelection() || canvas.annotCount() == 0)
        return QStringLiteral("FAIL (highlight not added)");
    const int highlighted = canvas.annotCount();
    canvas.undo();
    if (canvas.annotCount() != 0)
        return QStringLiteral("FAIL (highlight batch needs more than one undo)");
    canvas.redo();
    if (canvas.annotCount() != highlighted)
        return QStringLiteral("FAIL (highlight redo)");
    // highlightOcrSelection deliberately leaves OCR mode (it turns the transient
    // text selection into permanent marks), which clears the words + selection.
    // A second OCR action is a fresh pick, so re-enter and re-select before
    // redacting — exactly what the UI does for a new selection.
    canvas.setOcrMode(true);
    canvas.setOcrWords(words);
    canvas.ocrSelectAll();
    if (!canvas.redactOcrSelection(false) || canvas.annotCount() <= highlighted)
        return QStringLiteral("FAIL (redaction not added)");
    if (canvas.rendered() == base)
        return QStringLiteral("FAIL (annotations missing from export)");
    return QStringLiteral("PASS (%1 highlight bars + redaction, one undo)").arg(highlighted);
}

// Pattern redaction over real Tesseract geometry. The fixture's glyphs are
// digits, so the "long numbers" preset must black them out with no selection
// made at all, while the e-mail preset must leave them alone — a pattern that
// matched everything would be indistinguishable from a broken one here.
static QString ocrRedactPatternCheck(const QVector<OcrWord> &words)
{
    if (words.isEmpty())
        return QStringLiteral("FAIL (no glyphs)");
    AnnotationCanvas canvas;
    const QImage base = ocrBoxTestImage();
    canvas.setImage(base);
    canvas.setOcrMode(true);
    canvas.setOcrWords(words);
    // Deliberately no ocrSelectAll(): redacting WITHOUT a selection is the path.
    if (canvas.redactTextMatching(QStringLiteral("([")) != -1)
        return QStringLiteral("FAIL (invalid pattern not rejected)");
    if (canvas.redactTextMatching(QStringLiteral("[\\w.%+-]+@[\\w.-]+\\.[A-Za-z]{2,}")) != 0)
        return QStringLiteral("FAIL (e-mail pattern matched digits)");
    if (canvas.annotCount() != 0)
        return QStringLiteral("FAIL (non-matching pattern still drew a bar)");
    const int n = canvas.redactTextMatching(QStringLiteral("\\d[\\d -]{5,}\\d"));
    if (n <= 0 || canvas.annotCount() == 0)
        return QStringLiteral("FAIL (long-number pattern found nothing)");
    canvas.undo();
    if (canvas.annotCount() != 0)
        return QStringLiteral("FAIL (pattern batch needs more than one undo)");
    canvas.redo();
    if (canvas.rendered() == base)
        return QStringLiteral("FAIL (redaction missing from export)");
    return QStringLiteral("PASS (%1 match(es) redacted, no selection, one undo)").arg(n);
}

// Style presets are stored as one JSON string in a settings key. The QML side
// owns the schema, but the STORAGE is the part that can fail silently: INI
// treats an unquoted comma-bearing value as a QStringList, and a preset object
// is nothing but commas. Round-trip a realistic payload through the real
// Settings object and compare byte for byte.
static QString stylePresetsCheck(Settings *s)
{
    if (!s)
        return QStringLiteral("FAIL (no settings)");
    const QString saved = s->editorStylePresets();
    const QString payload = QStringLiteral(
        "[{\"stroke\":\"#ff4757\",\"width\":4,\"fontFamily\":\"Noto Sans, Bold\","
        "\"fillOn\":false,\"hlMode\":2}]");
    s->setEditorStylePresets(payload);
    const QString back = s->editorStylePresets();
    s->setEditorStylePresets(saved); // never clobber the user's real presets
    if (back != payload)
        return QStringLiteral("FAIL (round-trip mangled: %1)").arg(back);
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(back.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray() || doc.array().size() != 1)
        return QStringLiteral("FAIL (not parseable back into one preset)");
    return QStringLiteral("PASS (JSON survives the INI round-trip)");
}

// The cursor overlay, end to end minus the compositor: paint a pointer, a halo
// and a click ripple into a frame-shaped buffer and prove the pixels changed.
// This is the part that silently produces a cursor-less recording if it breaks
// — in metadata cursor mode nothing else draws the pointer.
static QString cursorOverlayCheck()
{
    const int w = 200, h = 120;
    QImage frame(w, h, QImage::Format_RGB32);   // same wrap the recorder uses for "bgr0"
    frame.fill(Qt::black);
    const QImage clean = frame;

    CursorOverlayPainter painter;
    CursorOverlayPainter::Style style;
    style.highlight = true;
    style.ripple = true;
    painter.setStyle(style);

    const qint64 now = 1000000000LL;
    // No position yet: painting must be a no-op rather than stamp the origin.
    {
        QPainter p(&frame);
        painter.paint(p, now);
    }
    if (frame != clean)
        return QStringLiteral("FAIL (drew a cursor before one was known)");

    painter.setCursor(QPointF(w / 2, h / 2), /*visible=*/true, /*shapeId=*/0);
    {
        QPainter p(&frame);
        painter.paint(p, now);
    }
    if (frame == clean)
        return QStringLiteral("FAIL (pointer + halo drew nothing)");
    // The fallback pointer must appear even with no bitmap from the compositor.
    if (frame.pixelColor(w / 2 + 1, h / 2 + 4) == QColor(Qt::black))
        return QStringLiteral("FAIL (no pointer where the cursor is)");

    // A click ripple must expire on its own, or a long recording accumulates them.
    painter.addClick(now);
    if (!painter.hasContent(now))
        return QStringLiteral("FAIL (ripple not live at t=0)");
    const qint64 afterMs = now + qint64(style.rippleMs + 50) * 1000000LL;
    QImage expired(w, h, QImage::Format_RGB32);
    expired.fill(Qt::black);
    {
        // Cursor hidden + halo/pointer off: the only thing left that could draw
        // is the ripple, so an unchanged frame proves it really expired.
        CursorOverlayPainter rippleOnly;
        CursorOverlayPainter::Style s;
        s.highlight = false;
        s.drawCursor = false;
        rippleOnly.setStyle(s);
        rippleOnly.setCursor(QPointF(w / 2, h / 2), true, 0);
        rippleOnly.addClick(now);
        if (rippleOnly.hasContent(afterMs))
            return QStringLiteral("FAIL (ripple outlived its lifetime)");
        QPainter p(&expired);
        rippleOnly.paint(p, afterMs);
    }
    if (expired != clean)
        return QStringLiteral("FAIL (expired ripple still painted)");

    // Premultiplied-alpha fidelity: cursor bitmaps arrive premultiplied (Wayland
    // ARGB8888 and the XCursor themes both store them that way). A half-opaque
    // WHITE edge pixel is therefore (128,128,128,128). If any stage treats it as
    // straight alpha it gets premultiplied a second time — the classic soft/dark
    // cursor edge. Composite it over black and check the visible result did not
    // darken past what a single, correct premultiply gives (~128, i.e. white*0.5).
    {
        QImage frame2(w, h, QImage::Format_RGB32);
        frame2.fill(Qt::black);
        QImage cur(4, 4, QImage::Format_ARGB32_Premultiplied);
        cur.fill(qRgba(128, 128, 128, 128)); // premultiplied half-opaque white
        CursorOverlayPainter cp;
        CursorOverlayPainter::Style cs;
        cs.highlight = false;
        cs.ripple = false;
        cp.setStyle(cs);
        cp.setShape(1, cur, QPoint(0, 0));
        cp.setCursor(QPointF(w / 2, h / 2), true, 1);
        {
            QPainter p(&frame2);
            cp.paint(p, now);
        }
        const int v = frame2.pixelColor(w / 2, h / 2).red();
        // Correct: ~128. Double-premultiplied would land near 64.
        if (v < 110)
            return QStringLiteral("FAIL (cursor alpha double-premultiplied: %1, want ~128)").arg(v);
    }

    const bool meta = ScreenCastSession::availableCursorModes()
                      & uint(ScreenCastSession::CursorMode::Metadata);
    return QStringLiteral("PASS (portal metadata cursor: %1, clicks: %2)")
        .arg(meta ? QStringLiteral("yes") : QStringLiteral("NO - would fall back to embedded"),
             InputPermission::probe() == InputPermission::Available
                 ? QStringLiteral("yes") : QStringLiteral("no (needs the input group)"));
}

// Loads every bundled non-English .qm and checks a known string translates.
static QString languageCheck()
{
    const QStringList codes = {QStringLiteral("pl"), QStringLiteral("es"), QStringLiteral("it"),
                                QStringLiteral("fr"), QStringLiteral("ru"),
                                QStringLiteral("de"), QStringLiteral("zh_CN")};
    QStringList parts;
    for (const QString &c : codes) {
        QTranslator tr;
        if (!tr.load(QStringLiteral(":/i18n/unisic_%1.qm").arg(c)))
            return QStringLiteral("FAIL (unisic_%1.qm not loadable)").arg(c);
        const QString q = tr.translate("AppContext", "Quit");
        if (q.isEmpty() || q == QLatin1String("Quit"))
            return QStringLiteral("FAIL ('Quit' not translated in %1)").arg(c);
        parts << QStringLiteral("%1: '%2'").arg(c, q);
    }
    return QStringLiteral("PASS (Quit → %1)").arg(parts.join(QStringLiteral(", ")));
}

void AppContext::devTestLanguage()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: language: %1").arg(languageCheck()));
}

void AppContext::devTestUpdateCheck()
{
    if (!devBuild())
        return;
    // manual=true: visible errors, no toast/once-per-version bookkeeping.
    m_updater->check(true, [this](const UpdateChecker::Result &r) {
        showToast(tr("Dev: update check: %1")
                      .arg(r.ok ? QStringLiteral("PASS (latest %1 - %2)")
                                      .arg(r.latestVersion.isEmpty() ? QStringLiteral("none")
                                                                     : r.latestVersion,
                                           r.updateAvailable ? QStringLiteral("update available")
                                                             : QStringLiteral("up to date"))
                                : QStringLiteral("FAIL (%1)").arg(r.error)),
                  !r.ok);
    });
}

void AppContext::devTestUpdateAvailable()
{
    if (!devBuild())
        return;
    // Fake "update available" state: exercises the toast, the tray entry and
    // the Settings → General card without a newer release existing. "Update
    // now" then fails gracefully (no asset) unless UNISIC_UPDATE_FEED_URL
    // points at a fake feed.
    m_updater->simulateAvailable(QStringLiteral("99.0"));
}

void AppContext::devTestAutoRestart()
{
    if (!devBuild())
        return;
    const QString b = autoRestartBlockers();
    showToast(b.isEmpty() ? tr("Dev: auto-restart gate: idle - an installed update would restart now")
                          : tr("Dev: auto-restart gate: deferred (%1)").arg(b));
}

void AppContext::devTestInstallerUpdate()
{
    if (!devBuild())
        return;
    // Dry-run only: fetches + validates install.sh and detects a terminal, but
    // never spawns one or installs anything (a dev build can't self-install).
    // installKind() is "system" && dev, so canInstallViaScript is false here —
    // the dry-run deliberately ignores that gate to exercise the machinery.
    showToast(tr("Dev: installer update: checking…"));
    m_updater->verifyInstallerReady([this](bool ok, const QString &detail) {
        showToast(ok ? tr("Dev: installer update: PASS (%1)").arg(detail)
                     : tr("Dev: installer update: FAIL (%1)").arg(detail),
                  !ok);
    });
}

void AppContext::devTestStagedUpdate()
{
    if (!devBuild())
        return;
    // Dry-run only: unpacks a generated stand-in package and flips a scratch
    // pointer under the staging dir, then removes both. The live pointer and
    // every staged version stay as they are (a dev build never stages).
    m_updater->verifyStagingReady([this](bool ok, const QString &detail) {
        showToast(ok ? tr("Dev: staged update: PASS (%1)").arg(detail)
                     : tr("Dev: staged update: FAIL (%1)").arg(detail),
                  !ok);
    });
}

void AppContext::devTestOcrBoxes()
{
    if (!devBuild())
        return;
    ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
        if (!err.isEmpty())
            showToast(tr("Dev: OCR boxes: FAIL (%1)").arg(err), true);
        else
            showToast(tr("Dev: OCR boxes: %1 (%2 glyphs)")
                          .arg(words.size() >= 4 ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                          .arg(words.size()));
    });
}

void AppContext::devTestOcrHighlight()
{
    if (!devBuild())
        return;
    ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
        showToast(!err.isEmpty() ? tr("Dev: OCR highlight + redact: FAIL (%1)").arg(err)
                                 : tr("Dev: OCR highlight + redact: %1").arg(ocrHighlightCheck(words)),
                  !err.isEmpty());
    });
}

void AppContext::devTestCursorOverlay()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: cursor overlay: %1").arg(cursorOverlayCheck()));
}

void AppContext::devTestStylePresets()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: style presets: %1").arg(stylePresetsCheck(m_settings)));
}

// Pure translation plumbing, shared by the Developer button and the F8 step:
// no endpoint is contacted.
static QString translationCheck()
{
    QString error;
    const QString text =
        Translator::parseResponse(R"({"choices":[{"message":{"content":"ok"}}]})", &error);
    const bool shapes = Translator::endpointUrl(QStringLiteral("https://api.openai.com/v1")).toString()
                            == QStringLiteral("https://api.openai.com/v1/chat/completions")
                        && Translator::endpointUrl(QStringLiteral("http://localhost:11434")).toString()
                            == QStringLiteral("http://localhost:11434/v1/chat/completions")
                        && Translator::endpointUrl(
                               QStringLiteral("https://api.example.test/v1/chat/completions")).toString()
                            == QStringLiteral("https://api.example.test/v1/chat/completions")
                        && Translator::systemPrompt(QStringLiteral("Polish"))
                               .contains(QStringLiteral("Polish"));
    if (!shapes || text != QLatin1String("ok") || !error.isEmpty())
        return QStringLiteral("FAIL (URL shapes, prompt or response)");
    const QString failure =
        Translator::parseResponse(R"({"error":{"message":"bad key"}})", &error);
    if (!failure.isEmpty() || error != QLatin1String("bad key"))
        return QStringLiteral("FAIL (service error)");
    // Numbered lines: the prompt has to ask for the same count back and the
    // parser has to reject anything that lost the layout.
    error.clear();
    const QStringList numbered =
        Translator::parseNumberedLines(QStringLiteral("1. One\n2. Two"), 2, &error);
    const bool numberedOk = numbered.size() == 2 && numbered.at(0) == QLatin1String("One")
                            && numbered.at(1) == QLatin1String("Two") && error.isEmpty()
                            && Translator::numberedPrompt(QStringLiteral("Polish"))
                                   .contains(QStringLiteral("Polish"))
                            && Translator::numberedRequest({QStringLiteral("a"), QStringLiteral("b")})
                                   == QLatin1String("1. a\n2. b");
    error.clear();
    const bool rejects =
        Translator::parseNumberedLines(QStringLiteral("One two"), 2, &error).isEmpty()
        && !error.isEmpty();
    // Real answers often carry a preamble, markdown fences or no numbering at
    // all; the parser still maps one line per input line.
    const bool tolerant =
        Translator::parseNumberedLines(QStringLiteral("Here it is:\n1. One\n2. Two"), 2, &error)
            == QStringList({QStringLiteral("One"), QStringLiteral("Two")})
        && error.isEmpty()
        && Translator::parseNumberedLines(QStringLiteral("One\nTwo"), 2, &error)
               == QStringList({QStringLiteral("One"), QStringLiteral("Two")})
        && error.isEmpty();
    // A service that echoes the input must be caught, or the source would be
    // shown as if it were the translation.
    const bool unchangedOk =
        OcrResultController::translationLooksUnchanged(QStringLiteral("你好世界"),
                                                       QStringLiteral("你好世界"))
        && !OcrResultController::translationLooksUnchanged(QStringLiteral("你好世界"),
                                                           QStringLiteral("Hello world"));
    if (!numberedOk || !rejects || !tolerant || !unchangedOk)
        return QStringLiteral("FAIL (numbered lines)");
    return QStringLiteral(
        "PASS (URL shapes, prompt, numbered lines, tolerant mapping, unchanged answer, response, "
        "service error)");
}

// Translation laid over the picture: every line box gets its own translation,
// the [start, length) ranges index the joined text the pane shows, and the
// sampled background/ink pair is readable. Synthetic image, no OCR, no network.
static QString translationOverlayCheck()
{
    QImage image(240, 90, QImage::Format_RGB32);
    image.fill(QColor(250, 250, 245));
    QPainter painter(&image);
    // A glyph stroke inside each line box, not a filled box: a REAL line box is
    // mostly page with strokes in it, and the sampled background comes from
    // that majority. A filled box would test a picture, not a line of text.
    painter.fillRect(QRect(12, 17, 86, 6), QColor(20, 20, 20));
    painter.fillRect(QRect(12, 53, 136, 6), QColor(20, 20, 20));
    painter.end();

    const QVariantList lines = {
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Hello")},
                    {QStringLiteral("x"), 10},
                    {QStringLiteral("y"), 12},
                    {QStringLiteral("width"), 90},
                    {QStringLiteral("height"), 16},
                    {QStringLiteral("start"), 0},
                    {QStringLiteral("length"), 5}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Second line")},
                    {QStringLiteral("x"), 10},
                    {QStringLiteral("y"), 48},
                    {QStringLiteral("width"), 140},
                    {QStringLiteral("height"), 16},
                    {QStringLiteral("start"), 6},
                    {QStringLiteral("length"), 11}},
    };
    const QStringList translated{QStringLiteral("Translated one"),
                                 QStringLiteral("Translated two")};
    QString joined;
    const QVariantList overlay =
        OcrResultController::translatedLineMap(lines, translated, image, &joined);
    if (overlay.size() != lines.size())
        return QStringLiteral("FAIL (line map size)");
    if (joined != translated.join(QLatin1Char('\n')))
        return QStringLiteral("FAIL (joined text)");
    for (int i = 0; i < overlay.size(); ++i) {
        const QVariantMap entry = overlay.at(i).toMap();
        const int start = entry.value(QStringLiteral("start")).toInt();
        const int length = entry.value(QStringLiteral("length")).toInt();
        if (start < 0 || length <= 0 || start + length > joined.size()
            || joined.mid(start, length) != entry.value(QStringLiteral("text")).toString())
            return QStringLiteral("FAIL (line %1 range)").arg(i + 1);
        const QColor background(entry.value(QStringLiteral("background")).toString());
        const QColor foreground(entry.value(QStringLiteral("foreground")).toString());
        if (!background.isValid() || !foreground.isValid())
            return QStringLiteral("FAIL (line %1 colours)").arg(i + 1);
        // Near-white paper, near-black ink: a cover with the page colour has to
        // take the ink colour with it or the translation stays unreadable.
        if (background.lightnessF() < 0.8f || foreground.lightnessF() > 0.35f)
            return QStringLiteral("FAIL (line %1 contrast)").arg(i + 1);
    }
    return QStringLiteral("PASS (line map, ranges, colours)");
}

void AppContext::devTestTranslationOverlay()
{
    if (!devBuild())
        return;
    const QString result = translationOverlayCheck();
    showToast(tr("Dev: translation overlay: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

// Selection, token budget and SSE parsing, with no endpoint: the part of the
// M3 paths that can be checked without a service.
static QString translationStreamPureCheck()
{
    const QVariantList lines{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("One")},
                    {QStringLiteral("start"), 0}, {QStringLiteral("length"), 3}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Two")},
                    {QStringLiteral("start"), 4}, {QStringLiteral("length"), 3}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Three")},
                    {QStringLiteral("start"), 8}, {QStringLiteral("length"), 5}},
    };
    if (OcrResultController::selectedLineIndexes(lines, 2, 3) != QVector<int>{0, 1})
        return QStringLiteral("FAIL (selection maps to the wrong lines)");
    if (!OcrResultController::selectedLineIndexes(lines, 3, 1).isEmpty())
        return QStringLiteral("FAIL (a newline selected a line)");

    QString longLine;
    for (int i = 0; i < 160; ++i)
        longLine += QStringLiteral("Sentence number %1 is here. ").arg(i);
    const QStringList parts =
        Translator::splitLongLine(longLine.trimmed(), Translator::kItemTokenBudget);
    if (parts.size() < 2)
        return QStringLiteral("FAIL (long line not split)");
    for (const QString &part : parts) {
        if (Translator::estimateTokens(part) > Translator::kItemTokenBudget)
            return QStringLiteral("FAIL (split part over budget)");
    }

    QStringList texts;
    for (int i = 0; i < 45; ++i)
        texts.append(QStringLiteral("line %1").arg(i));
    const QVector<QStringList> chunks = Translator::chunkTexts(texts, 500, 40);
    if (chunks.size() < 2)
        return QStringLiteral("FAIL (budget did not split the page)");
    QStringList rejoined;
    for (const QStringList &chunk : chunks)
        rejoined += chunk;
    if (rejoined != texts)
        return QStringLiteral("FAIL (chunk order)");

    bool finished = false;
    QString error;
    QByteArray frame =
        "data: {\"choices\":[{\"delta\":{\"content\":\"ok\"}}]}\n\ndata: [DONE]\n\n";
    if (Translator::takeSseDeltas(frame, &finished, &error) != QLatin1String("ok")
        || !finished || !error.isEmpty())
        return QStringLiteral("FAIL (SSE frames)");
    return {};
}

// The transport half of the same check: a local QTcpServer answers one SSE
// request and then refuses `stream: true` on another path, so the buffered
// fallback is exercised too. No real service and no configured endpoint.
static void translationStreamCheck(AppContext *context,
                                   std::function<void(const QString &)> done)
{
    const QString pure = translationStreamPureCheck();
    if (!pure.isEmpty()) {
        done(pure);
        return;
    }
    auto *server = new QTcpServer(context);
    if (!server->listen(QHostAddress::LocalHost)) {
        delete server;
        done(QStringLiteral("FAIL (no local port)"));
        return;
    }
    auto *translator = new Translator(nullptr, context);
    auto finished = std::make_shared<bool>(false);
    auto requests = std::make_shared<int>(0);
    struct StreamState {
        QStringList deltas;
    };
    auto state = std::make_shared<StreamState>();
    const auto finish = [server, translator, finished, done](const QString &verdict) {
        if (*finished)
            return;
        *finished = true;
        server->deleteLater();
        translator->deleteLater();
        done(verdict);
    };

    const auto writeJson = [](QTcpSocket *socket, int status, const QByteArray &body) {
        socket->write("HTTP/1.1 " + QByteArray::number(status)
                      + (status == 200 ? QByteArray(" OK") : QByteArray(" Error"))
                      + "\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n");
        socket->write(body);
        socket->disconnectFromHost();
    };

    QObject::connect(server, &QTcpServer::newConnection, server, [server, requests, writeJson] {
        QTcpSocket *socket = server->nextPendingConnection();
        auto request = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, request, handled, requests, writeJson] {
            *request += socket->readAll();
            const qsizetype headEnd = request->indexOf("\r\n\r\n");
            if (headEnd < 0)
                return;
            static const QRegularExpression lengthRe(
                QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
            const qsizetype bodyLength = lengthRe
                                             .match(QString::fromLatin1(request->left(headEnd)))
                                             .captured(1)
                                             .toLongLong();
            if (request->size() < headEnd + 4 + bodyLength || *handled)
                return;
            *handled = true;
            ++*requests;
            const bool wantsStream = request->contains("\"stream\":true");
            const bool reject = request->contains(" /reject/");
            const bool fail = request->contains(" /fail/");
            if (fail) {
                writeJson(socket, 500, R"({"error":{"message":"server is down"}})");
                return;
            }
            if (reject && wantsStream) {
                writeJson(socket, 400, R"({"error":{"message":"stream is not supported"}})");
                return;
            }
            if (reject) {
                writeJson(socket, 200,
                          R"({"choices":[{"message":{"content":"Buffered answer"}}]})");
                return;
            }
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                          "Cache-Control: no-cache\r\nConnection: close\r\n\r\n");
            socket->write("data: {\"choices\":[{\"delta\":{\"content\":\"Hello\"}}]}\n\n");
            socket->write("data: {\"choices\":[{\"delta\":{\"content\":\" world\"}}]}\n\n");
            socket->write("data: [DONE]\n\n");
            socket->disconnectFromHost();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    });

    const QUrl sseUrl(QStringLiteral("http://127.0.0.1:%1/sse/chat/completions")
                          .arg(server->serverPort()));
    const QUrl rejectUrl(QStringLiteral("http://127.0.0.1:%1/reject/chat/completions")
                             .arg(server->serverPort()));
    const QUrl failUrl(QStringLiteral("http://127.0.0.1:%1/fail/chat/completions")
                           .arg(server->serverPort()));
    // Phase 1: SSE. Phase 2 starts from its callback: an endpoint that refuses
    // streaming and must be retried with the buffered request.
    translator->translateStreamingTo(
        sseUrl, QStringLiteral("mock"), QString(), QStringLiteral("Translate."),
        QStringLiteral("Hello"),
        [state](const QString &partial) { state->deltas.append(partial); },
        [translator, rejectUrl, failUrl, state, requests, finish](const QString &text,
                                                         const QString &error, bool) {
            if (!error.isEmpty() || text != QLatin1String("Hello world")
                || state->deltas.join(QString()) != QLatin1String("Hello world")) {
                finish(QStringLiteral("FAIL (SSE: %1)")
                           .arg(error.isEmpty() ? QStringLiteral("wrong text") : error));
                return;
            }
            translator->translateStreamingTo(
                rejectUrl, QStringLiteral("mock"), QString(), QStringLiteral("Translate."),
                QStringLiteral("Hello"), {},
                [translator, failUrl, requests, finish](const QString &buffered,
                                                        const QString &failure, bool) {
                    if (!failure.isEmpty() || buffered != QLatin1String("Buffered answer")) {
                        finish(QStringLiteral("FAIL (fallback: %1)")
                                   .arg(failure.isEmpty() ? QStringLiteral("wrong text") : failure));
                        return;
                    }
                    if (*requests != 3) {
                        finish(QStringLiteral("FAIL (fallback took %1 requests)").arg(*requests));
                        return;
                    }
                    // Phase 3: a 5xx must come back flagged retryable, which is
                    // what the controller turns into its one retry per chunk.
                    translator->translateStreamingTo(
                        failUrl, QStringLiteral("mock"), QString(), QStringLiteral("Translate."),
                        QStringLiteral("Hello"), {},
                        [requests, finish](const QString &, const QString &failure, bool retryable) {
                            if (failure.isEmpty() || !retryable) {
                                finish(QStringLiteral("FAIL (a 5xx was not flagged retryable)"));
                                return;
                            }
                            if (*requests != 4) {
                                finish(QStringLiteral("FAIL (retry check took %1 requests)")
                                           .arg(*requests));
                                return;
                            }
                            finish(QStringLiteral(
                                "PASS (selection, sentence split, token budget, SSE frames, "
                                "buffered fallback, retryable 5xx)"));
                        });
                });
        });
    QTimer::singleShot(20000, server,
                       [finish] { finish(QStringLiteral("FAIL (no answer in 20 s)")); });
}

void AppContext::devTestTranslationStream()
{
    if (!devBuild())
        return;
    translationStreamCheck(this, [this](const QString &result) {
        showToast(tr("Dev: translation stream: %1").arg(result),
                  !result.startsWith(QLatin1String("PASS")));
    });
}

// T4.1: Settings' Test connection. A local mock answers one path, returns the
// service's own error object on another, and holds a third one open so the hard
// timeout is real too. No configured endpoint, no network.
static void translationConnectionCheck(AppContext *context,
                                       std::function<void(const QString &)> done)
{
    Q_UNUSED(context);
    auto *server = new QTcpServer();
    if (!server->listen(QHostAddress::LocalHost)) {
        delete server;
        done(QStringLiteral("FAIL (cannot listen on a local port)"));
        return;
    }
    auto finished = std::make_shared<bool>(false);
    auto *translator = new Translator();
    const auto finish = [server, translator, finished, done](const QString &verdict) {
        if (*finished)
            return;
        *finished = true;
        server->deleteLater();
        translator->deleteLater();
        done(verdict);
    };

    const auto writeJson = [](QTcpSocket *socket, int status, const QByteArray &body) {
        socket->write("HTTP/1.1 " + QByteArray::number(status)
                      + (status == 200 ? QByteArray(" OK") : QByteArray(" Error"))
                      + "\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n");
        socket->write(body);
        socket->disconnectFromHost();
    };

    QObject::connect(server, &QTcpServer::newConnection, server, [server, writeJson] {
        QTcpSocket *socket = server->nextPendingConnection();
        auto request = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [socket, request, handled, writeJson] {
                             *request += socket->readAll();
                             const qsizetype headEnd = request->indexOf("\r\n\r\n");
                             if (headEnd < 0)
                                 return;
                             static const QRegularExpression lengthRe(
                                 QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
                             const qsizetype bodyLength =
                                 lengthRe.match(QString::fromLatin1(request->left(headEnd)))
                                     .captured(1)
                                     .toLongLong();
                             if (request->size() < headEnd + 4 + bodyLength || *handled)
                                 return;
                             *handled = true;
                             // The slow path never answers: the probe's own hard
                             // timeout has to end it, not the socket.
                             if (request->contains(" /slow/"))
                                 return;
                             if (request->contains(" /bad/")) {
                                 writeJson(socket, 401,
                                           R"({"error":{"message":"invalid api key"}})");
                                 return;
                             }
                             writeJson(socket, 200,
                                       R"({"choices":[{"message":{"content":"Connection OK"}}]})");
                         });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    });

    const QUrl okUrl(QStringLiteral("http://127.0.0.1:%1/ok/chat/completions")
                         .arg(server->serverPort()));
    const QUrl badUrl(QStringLiteral("http://127.0.0.1:%1/bad/chat/completions")
                          .arg(server->serverPort()));
    const QUrl slowUrl(QStringLiteral("http://127.0.0.1:%1/slow/chat/completions")
                           .arg(server->serverPort()));

    translator->testConnectionTo(
        okUrl, QStringLiteral("mock"), QStringLiteral("test-key"), QStringLiteral("Polish"),
        5000,
        [finish, translator, badUrl, slowUrl](const QString &answer, const QString &error,
                                              qint64 elapsed) {
            if (!error.isEmpty() || answer != QLatin1String("Connection OK") || elapsed < 0) {
                finish(QStringLiteral("FAIL (success: %1)")
                           .arg(error.isEmpty() ? QStringLiteral("wrong answer") : error));
                return;
            }
            translator->testConnectionTo(
                badUrl, QStringLiteral("mock"), QString(), QStringLiteral("Polish"), 5000,
                [finish, translator, slowUrl](const QString &, const QString &failure, qint64) {
                    // Verbatim: the service's own message, with no wrapper of ours.
                    if (failure != QLatin1String("invalid api key")) {
                        finish(QStringLiteral("FAIL (service error was not verbatim: %1)")
                                   .arg(failure));
                        return;
                    }
                    translator->testConnectionTo(
                        slowUrl, QStringLiteral("mock"), QString(), QStringLiteral("Polish"),
                        300,
                        [finish](const QString &, const QString &timeout, qint64 elapsed) {
                            // The timeout text is localized, so assert the
                            // shape (an error after the hard deadline), never
                            // an English phrase.
                            if (timeout.isEmpty() || elapsed < 250) {
                                finish(QStringLiteral("FAIL (timeout: %1 after %2 ms)")
                                           .arg(timeout)
                                           .arg(elapsed));
                                return;
                            }
                            finish(QStringLiteral(
                                "PASS (answer and round trip, verbatim service error, hard "
                                "timeout)"));
                        });
                });
        });
    QTimer::singleShot(20000, server,
                       [finish] { finish(QStringLiteral("FAIL (no answer in 20 s)")); });
}

void AppContext::devTestTranslationConnection()
{
    if (!devBuild())
        return;
    translationConnectionCheck(this, [this](const QString &result) {
        showToast(tr("Dev: translation connection: %1").arg(result),
                  !result.startsWith(QLatin1String("PASS")));
    });
}

// T4.3: which endpoints stay on this machine. Pure, so the check never touches
// the configured endpoint or the network.
static QString translationPrivacyCheck()
{
    if (!Translator::isLocalEndpoint(QUrl(QStringLiteral("http://127.0.0.1:11434/v1"))))
        return QStringLiteral("FAIL (127.0.0.1 is not local)");
    if (!Translator::isLocalEndpoint(
            Translator::endpointUrl(QStringLiteral("http://localhost:11434"))))
        return QStringLiteral("FAIL (localhost is not local)");
    if (!Translator::isLocalEndpoint(QUrl(QStringLiteral("http://[::1]:8080/v1"))))
        return QStringLiteral("FAIL (::1 is not local)");
    if (Translator::isLocalEndpoint(QUrl(QStringLiteral("https://api.openai.com/v1"))))
        return QStringLiteral("FAIL (a remote host was treated as local)");
    if (Translator::isLocalEndpoint(QUrl(QStringLiteral("https://192.168.1.5/v1"))))
        return QStringLiteral("FAIL (a LAN address was treated as local)");
    // The notice names this host; it must be the one the request goes to.
    if (Translator::endpointUrl(QStringLiteral("https://api.example.test/v1")).host()
        != QLatin1String("api.example.test"))
        return QStringLiteral("FAIL (notice host)");
    return QStringLiteral("PASS (local endpoints, notice names the remote host)");
}

void AppContext::devTestTranslationPrivacy()
{
    if (!devBuild())
        return;
    const QString result = translationPrivacyCheck();
    showToast(tr("Dev: translation privacy: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

// ------------------------------------------------- built-in translation pack

// The real Opus-MT decode through the seam, with no endpoint in play. SKIP
// when no pack is installed: an installer never carries one, so that is the
// normal state, not a failure.
static QString translationLocalCheck(Settings *settings)
{
    if (!TranslationModels::installed(QStringLiteral("en-zh")))
        return QStringLiteral("SKIP (en-zh pack not installed)");
    const QString previous = settings->translationEngine();
    settings->setTranslationEngine(QStringLiteral("local"));
    TranslationEngine engine(settings);
    TranslationEngine::Request request;
    request.kind = TranslationEngine::Request::Numbered;
    request.target = QStringLiteral("Simplified Chinese");
    request.lines = {QStringLiteral("Language"), QStringLiteral("Settings")};
    QStringList lines;
    QString error;
    bool done = false;
    QEventLoop loop;
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    engine.translate(request, {},
                     [&](const QString &, const QStringList &out, const QString &message, bool) {
                         lines = out;
                         error = message;
                         done = true;
                         loop.quit();
                     });
    if (!done)
        loop.exec();
    settings->setTranslationEngine(previous);
    if (!done)
        return QStringLiteral("FAIL (no answer in 30 s)");
    if (!error.isEmpty())
        return QStringLiteral("FAIL (%1)").arg(error);
    if (lines.size() != 2)
        return QStringLiteral("FAIL (the model returned %1 lines, expected 2)").arg(lines.size());
    if (!lines.at(0).contains(QStringLiteral("语言")))
        return QStringLiteral("FAIL (en-zh output was %1)").arg(lines.at(0));
    return QStringLiteral("PASS (%1 / %2)").arg(lines.at(0), lines.at(1));
}

// The missing-pack path: the error has to name the model, the pack has to
// report its size, and nothing may be contacted. A temporary empty root makes
// this independent of whether the user has the packs.
static QString translationMissingModelCheck(Settings *settings)
{
    QTemporaryDir empty;
    if (!empty.isValid())
        return QStringLiteral("FAIL (no temporary folder)");
    const QByteArray previousRoot = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    const QString previousEngine = settings->translationEngine();
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", empty.path().toLocal8Bit());
    settings->setTranslationEngine(QStringLiteral("local"));
    const auto restore = qScopeGuard([previousRoot, settings, previousEngine] {
        settings->setTranslationEngine(previousEngine);
        if (previousRoot.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previousRoot);
    });
    Q_UNUSED(restore);

    TranslationEngine engine(settings);
    if (engine.backendFor(QStringLiteral("Hello"), QStringLiteral("Simplified Chinese"))
        != TranslationEngine::Backend::None)
        return QStringLiteral("FAIL (a missing pack still offered a backend)");
    TranslationEngine::Request request;
    request.kind = TranslationEngine::Request::WholeText;
    request.text = QStringLiteral("Hello");
    request.target = QStringLiteral("Simplified Chinese");
    QString error;
    bool done = false;
    engine.translate(request, {},
                     [&](const QString &, const QStringList &, const QString &message, bool) {
                         error = message;
                         done = true;
                     });
    if (!done || error.isEmpty())
        return QStringLiteral("FAIL (no error for a missing pack)");
    // The name is localized, so compare against the same accessor the error
    // used; matching an English phrase would fail under a Chinese UI.
    if (!error.contains(TranslationModels::packName(QStringLiteral("en-zh"))))
        return QStringLiteral("FAIL (the error does not name the model: %1)").arg(error);
    // The exact zip sizes are pinned by TranslationEngineTest; this step is
    // about the user-visible path, so only insist that a size is published.
    if (TranslationModels::packBytes(QStringLiteral("en-zh")) <= 0
        || TranslationModels::packBytes(QStringLiteral("zh-en")) <= 0)
        return QStringLiteral("FAIL (the pack reports no size)");
    return QStringLiteral("PASS (%1)").arg(error);
}

// Cancel a real transfer: a local server answers the first request with a
// short body and a much larger declared length, then stalls. The downloader
// must stop on cancel, keep the .part for a later resume and report failure.
static QString translationDownloadCancelCheck()
{
    QTemporaryDir root;
    if (!root.isValid())
        return QStringLiteral("FAIL (no temporary folder)");
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0))
        return QStringLiteral("FAIL (no local server)");
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server] {
        while (QTcpSocket *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                // The declared length has to be the pinned zip size, or the
                // downloader refuses the response before a .part exists.
                QByteArray response =
                    "HTTP/1.1 200 OK\r\nContent-Length: "
                    + QByteArray::number(
                          TranslationModels::packBytes(QStringLiteral("en-zh")))
                    + "\r\nContent-Type: application/octet-stream\r\n\r\n";
                response.append(QByteArray(64, '\0'));
                socket->write(response);
                socket->flush();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket,
                             &QTcpSocket::deleteLater);
        }
    });
    const QByteArray previousRoot = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    const QByteArray previousBase = qgetenv("UNISIC_TRANSLATION_MODEL_BASE");
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", root.path().toLocal8Bit());
    qputenv("UNISIC_TRANSLATION_MODEL_BASE",
            QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()).toLocal8Bit());
    const auto restore = qScopeGuard([previousRoot, previousBase] {
        if (previousRoot.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previousRoot);
        if (previousBase.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_BASE");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_BASE", previousBase);
    });
    Q_UNUSED(restore);

    TranslationModels models;
    QEventLoop loop;
    bool finished = false;
    bool ok = true;
    bool cancelled = false;
    QString error;
    QObject::connect(&models, &TranslationModels::downloadFinished, &loop,
                     [&](const QString &, bool good, const QString &message) {
                         finished = true;
                         ok = good;
                         error = message;
                         loop.quit();
                     });
    QObject::connect(&models, &TranslationModels::progressChanged, &loop, [&] {
        if (!cancelled && models.progress() > 0) {
            cancelled = true;
            models.cancelDownload();
        }
    });
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    models.download(QStringLiteral("en-zh"));
    loop.exec();
    if (!finished)
        return QStringLiteral("FAIL (the download did not stop)");
    // The message is localized; the server stalls, so the only way this
    // transfer stops before the 30 s watchdog is the cancel call above.
    if (ok || error.isEmpty())
        return QStringLiteral("FAIL (cancel reported success)");
    // One zip per direction lives in the model root, not in a per-pack folder
    // (the v1 five-file layout did that), so the resumable part is beside it.
    const QDir modelRoot(root.path());
    const QStringList parts = modelRoot.entryList({QStringLiteral("*.part")}, QDir::Files);
    if (parts.isEmpty())
        return QStringLiteral("FAIL (cancel did not keep a .part to resume)");
    return QStringLiteral("PASS (%1, kept %2)").arg(error, parts.first());
}

// The three preferences and the backend each one really chooses, with a
// temporary empty model root so no pack can mask the decision.
static QString translationEngineSwitchCheck(Settings *settings)
{
    QTemporaryDir empty;
    if (!empty.isValid())
        return QStringLiteral("FAIL (no temporary folder)");
    const QByteArray previousRoot = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    const QString previousEngine = settings->translationEngine();
    const QString previousEndpoint = settings->translationEndpoint();
    const QString previousModel = settings->translationModel();
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", empty.path().toLocal8Bit());
    const auto restore = qScopeGuard([previousRoot, settings, previousEngine, previousEndpoint,
                                      previousModel] {
        settings->setTranslationEngine(previousEngine);
        settings->setTranslationEndpoint(previousEndpoint);
        settings->setTranslationModel(previousModel);
        if (previousRoot.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previousRoot);
    });
    Q_UNUSED(restore);

    settings->setTranslationEndpoint(QStringLiteral("https://api.example.test/v1"));
    settings->setTranslationModel(QStringLiteral("mock"));
    TranslationEngine engine(settings);
    const QString target = QStringLiteral("Simplified Chinese");
    settings->setTranslationEngine(QStringLiteral("local"));
    if (engine.backendFor(QStringLiteral("Hello"), target) != TranslationEngine::Backend::None)
        return QStringLiteral("FAIL (Local used the endpoint)");
    settings->setTranslationEngine(QStringLiteral("remote"));
    if (engine.backendFor(QStringLiteral("Hello"), target) != TranslationEngine::Backend::Remote)
        return QStringLiteral("FAIL (Remote did not use the endpoint)");
    settings->setTranslationEngine(QStringLiteral("auto"));
    if (engine.backendFor(QStringLiteral("Hello"), target) != TranslationEngine::Backend::Remote)
        return QStringLiteral("FAIL (Auto ignored the endpoint without a pack)");
    settings->setTranslationEndpoint(QString());
    settings->setTranslationModel(QString());
    if (engine.backendFor(QStringLiteral("Hello"), target) != TranslationEngine::Backend::None
        || engine.configured())
        return QStringLiteral("FAIL (Auto with no engine still reported ready)");
    return QStringLiteral("PASS (Local off, Remote on, Auto follows the endpoint)");
}

void AppContext::devTestTranslationLocal()
{
    if (!devBuild())
        return;
    const QString result = translationLocalCheck(m_settings);
    showToast(tr("Dev: translation local: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestTranslationMissingModel()
{
    if (!devBuild())
        return;
    const QString result = translationMissingModelCheck(m_settings);
    showToast(tr("Dev: translation missing model: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestTranslationDownloadCancel()
{
    if (!devBuild())
        return;
    const QString result = translationDownloadCancelCheck();
    showToast(tr("Dev: translation download cancel: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestTranslationEngineSwitch()
{
    if (!devBuild())
        return;
    const QString result = translationEngineSwitchCheck(m_settings);
    showToast(tr("Dev: translation engine switch: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

// T4.2: the export/import rule for destination credentials, without writing
// the user's config: strip, then put back exactly what the file left out.
static QString settingsSecretsCheck()
{
    const QJsonArray configured{
        QJsonObject{{QStringLiteral("name"), QStringLiteral("custom")},
                    {QStringLiteral("headers"),
                     QJsonObject{{QStringLiteral("Authorization"),
                                  QStringLiteral("Bearer secret")}}},
                    {QStringLiteral("arguments"),
                     QJsonObject{{QStringLiteral("reqtype"), QStringLiteral("fileupload")},
                                 {QStringLiteral("userkey"), QStringLiteral("abc123")}}},
                    {QStringLiteral("user"), QStringLiteral("me:password")},
                    {QStringLiteral("data"), QStringLiteral("token=abc123")}},
    };
    const QJsonArray redacted = UploadManager::redactSecrets(configured);
    const QJsonObject plain = redacted.first().toObject();
    if (plain.contains(QStringLiteral("headers")) || plain.contains(QStringLiteral("user"))
        || plain.contains(QStringLiteral("data")))
        return QStringLiteral("FAIL (a credential field survived the export)");
    const QJsonObject args = plain.value(QStringLiteral("arguments")).toObject();
    if (!args.contains(QStringLiteral("reqtype")))
        return QStringLiteral("FAIL (a non-secret argument was dropped)");
    if (args.contains(QStringLiteral("userkey")))
        return QStringLiteral("FAIL (the user key survived the export)");

    const QJsonArray merged = UploadManager::mergeSecrets(redacted, configured);
    if (merged.first().toObject() != configured.first().toObject())
        return QStringLiteral("FAIL (the import did not restore the configured keys)");

    // A file that does include secrets is authoritative: a cleared key stays
    // cleared instead of being resurrected by the merge.
    if (UploadManager::redactSecrets(configured) == configured)
        return QStringLiteral("FAIL (the redacted copy is identical)");

    return QStringLiteral("PASS (redacted, non-secret arguments kept, import restored)");
}

void AppContext::devTestSettingsSecrets()
{
    if (!devBuild())
        return;
    const QString result = settingsSecretsCheck();
    showToast(tr("Dev: settings secrets: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

// The two one-shot capture entries (the overlay's OCR and Translate chips):
// the name <-> Action mapping QML uses, the latch that is consumed exactly
// once, and the Translation-layer request that a new result clears. No
// overlay window and no endpoint.
static QString captureActionCheck(OcrResultController *result)
{
    using A = OverlayController::Action;
    if (OverlayController::actionFromName(QStringLiteral("ocr")) != A::Ocr
        || OverlayController::actionFromName(QStringLiteral("translate")) != A::Translate
        || OverlayController::actionFromName(QStringLiteral("OCR")) != A::None
        || OverlayController::actionFromName(QString()) != A::None)
        return QStringLiteral("FAIL (action names)");
    if (OverlayController::actionName(A::Ocr) != QLatin1String("ocr")
        || OverlayController::actionName(A::Translate) != QLatin1String("translate")
        || !OverlayController::actionName(A::None).isEmpty())
        return QStringLiteral("FAIL (action name round trip)");

    // The ctor only connects to qGuiApp, so a probe is safe here.
    OverlayController probe(nullptr);
    probe.setRequestedAction(A::Ocr);
    if (probe.takeRequestedAction() != A::Ocr || probe.takeRequestedAction() != A::None)
        return QStringLiteral("FAIL (action is not one-shot)");
    probe.setRequestedAction(A::Translate);
    if (probe.takeRequestedAction() != A::Translate)
        return QStringLiteral("FAIL (Translate request)");

    // Translate opens the window on the Translation layer; the NEXT result must
    // open on Original again, or a quick OCR read would land translated.
    const QImage image(8, 8, QImage::Format_ARGB32);
    result->setResult(image, {}, QStringLiteral("one"));
    result->setOpenInTranslation(true);
    if (!result->openInTranslation())
        return QStringLiteral("FAIL (Translation layer request)");
    result->setResult(image, {}, QStringLiteral("two"));
    if (result->openInTranslation())
        return QStringLiteral("FAIL (a new result kept the Translation layer)");

    return QStringLiteral("PASS (names, one-shot latch, Translation layer)");
}

// The one gate the overlay Translate chip, the editor Translate button and the
// result window's standing line all read. It is Translator::configured() on the
// live settings (never the wire), and text is a second condition of
// canTranslate() alone. No request is sent.
static QString translationActionCheck(OcrResultController *result, Settings *settings)
{
    Translator translator(settings);
    if (result->translationConfigured() != translator.configured())
        return QStringLiteral("FAIL (the gate disagrees with Translator)");

    const QImage image(32, 16, QImage::Format_ARGB32);
    result->setResult(image, {}, QStringLiteral("hello"));
    if (result->canTranslate() != result->translationConfigured())
        return QStringLiteral("FAIL (text gate)");
    result->setResult(image, {}, QString());
    if (result->canTranslate())
        return QStringLiteral("FAIL (empty text offered Translate)");

    return QStringLiteral("PASS (setup gate, text gate)");
}

// M4.5: the result window's two new interactions, without a network. The
// controller's selection model, the whole-line/partial classification and the
// exact-text prompt are what the window and the request path branch on.
static QString translationSelectionCheck()
{
    const QString prompt = Translator::partialPrompt(QStringLiteral("Polish"));
    if (!prompt.contains(QLatin1String("Polish"))
        || !prompt.contains(QLatin1String("only the text under")))
        return QStringLiteral("FAIL (partial prompt)");
    const QString request =
        Translator::partialRequest(QStringLiteral("One two two"), QStringLiteral("two"));
    if (!request.contains(QLatin1String("Context: One two two"))
        || !request.contains(QLatin1String("Selected text: two")))
        return QStringLiteral("FAIL (partial request)");

    OcrResultController result;
    QVector<OcrWord> words;
    const QStringList texts{QStringLiteral("One"), QStringLiteral("Two"),
                            QStringLiteral("Three")};
    for (int i = 0; i < texts.size(); ++i) {
        OcrWord word;
        word.line = i;
        word.text = texts.at(i);
        word.rect = QRect(10, 10 + i * 30, 100, 20);
        words.append(word);
    }
    result.setResult(QImage(140, 120, QImage::Format_RGB32), words, QString());
    if (result.lines().size() != 3)
        return QStringLiteral("FAIL (synthetic result)");

    result.selectLine(2);
    result.toggleLine(0);
    if (result.selectedLines() != (QVariantList{0, 2})
        || result.selectionText() != QLatin1String("One\nThree"))
        return QStringLiteral("FAIL (multi-select order)");
    result.selectLine(0);
    result.extendLineSelection(2);
    if (result.selectedLines() != (QVariantList{0, 1, 2}))
        return QStringLiteral("FAIL (shift range)");
    result.clearLineSelection();
    if (result.selectedLines().size() != 0)
        return QStringLiteral("FAIL (clear)");
    result.selectAllLines();
    if (result.selectedLines().size() != 3)
        return QStringLiteral("FAIL (select all)");

    // Whole lines keep the numbered path; a sub-range does not.
    if (!OcrResultController::rangeCoversWholeLines(result.lines(), 0, 3)
        || !OcrResultController::rangeCoversWholeLines(result.lines(), 4, 9)
        || OcrResultController::rangeCoversWholeLines(result.lines(), 1, 2))
        return QStringLiteral("FAIL (whole-line classification)");
    return QStringLiteral("PASS (multi-select order, whole-line classification, partial prompt)");
}

void AppContext::devTestTranslationSelection()
{
    if (!devBuild())
        return;
    const QString result = translationSelectionCheck();
    showToast(tr("Dev: translation selection: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

// M4.6: a word or partial-line answer on the picture. No endpoint: the preview
// seam applies a fixed answer, and the check reads the presentation decision,
// the screen-only cover and the callout it produced.
static QString translationPartialOverlayCheck()
{
    QImage image(400, 160, QImage::Format_RGB32);
    image.fill(QColor(250, 250, 245));
    const QStringList texts{QStringLiteral("One two three"), QStringLiteral("Second line")};
    const QVector<QRect> boxes{QRect(20, 16, 340, 28), QRect(20, 70, 340, 28)};
    QVector<OcrWord> words;
    for (int line = 0; line < texts.size(); ++line) {
        const QString &text = texts.at(line);
        const QRect box = boxes.at(line);
        const int step = qMax(1, box.width() / qMax(1, text.size()));
        int x = box.x();
        bool firstGlyph = true;
        for (const QString &token : text.split(QLatin1Char(' '))) {
            bool firstOfWord = true;
            for (const QChar c : token) {
                OcrWord word;
                word.line = line;
                word.text = QString(c);
                word.rect = QRect(x, box.y(), step, box.height());
                word.spaceBefore = firstOfWord && !firstGlyph;
                firstGlyph = false;
                firstOfWord = false;
                words.append(word);
                x += step;
            }
            x += step; // the space between two words is not a glyph
        }
    }

    OcrResultController result;
    result.setResult(image, words, QString());
    const QString text = result.text();
    if (text != QLatin1String("One two three\nSecond line"))
        return QStringLiteral("FAIL (synthetic text)");
    // The glyph list is the index every overlay rect is resolved against.
    if (result.glyphs().size() != words.size())
        return QStringLiteral("FAIL (glyph count)");
    for (const OcrResultController::Glyph &glyph : result.glyphs()) {
        if (glyph.start < 0 || glyph.length <= 0
            || glyph.start + glyph.length > text.size()
            || text.mid(glyph.start, glyph.length).isEmpty())
            return QStringLiteral("FAIL (a glyph range does not index the text)");
    }

    const int start = text.indexOf(QLatin1String("two"));
    if (start < 0)
        return QStringLiteral("FAIL (fixture word)");
    result.setPartialTranslationForPreview(start, 3, QStringLiteral("dwa"));
    if (result.partialPresentation() != QLatin1String("cover"))
        return QStringLiteral("FAIL (a short answer did not cover the word)");
    const QVariantList covers = result.translatedLines();
    if (covers.size() != 1
        || !covers.first().toMap().value(QStringLiteral("screenOnly")).toBool())
        return QStringLiteral("FAIL (the word cover is not one screen-only entry)");
    if (OcrResultController::composeOverlay(image, covers) != image)
        return QStringLiteral("FAIL (the word cover reached the saved picture)");
    if (!result.partialCallout().isEmpty())
        return QStringLiteral("FAIL (a cover left a callout behind)");

    result.setPartialTranslationForPreview(
        start, 3, QStringLiteral("A translation far too long to read on one short word"));
    if (result.partialPresentation() != QLatin1String("callout")
        || !result.translatedLines().isEmpty())
        return QStringLiteral("FAIL (a long answer did not use the callout)");
    const QVariantMap callout = result.partialCallout();
    if (callout.value(QStringLiteral("source")).toString() != QLatin1String("two")
        || callout.value(QStringLiteral("translation")).toString().isEmpty())
        return QStringLiteral("FAIL (callout content)");
    if (callout.value(QStringLiteral("width")).toInt() <= 0
        || callout.value(QStringLiteral("height")).toInt() <= 0)
        return QStringLiteral("FAIL (callout anchor)");

    // Crossing a line boundary: one callout, never a cover split across lines.
    const int end = text.indexOf(QLatin1String("Second")) + 6;
    result.setPartialTranslationForPreview(start, end - start, QStringLiteral("dwa druga"));
    if (result.partialFragments().size() != 2
        || result.partialPresentation() != QLatin1String("callout")
        || !result.translatedLines().isEmpty())
        return QStringLiteral("FAIL (a multi-line selection did not use one callout)");
    if (result.partialCallout().value(QStringLiteral("source")).toString()
        != QLatin1String("two three\nSecond"))
        return QStringLiteral("FAIL (multi-line callout source)");

    return QStringLiteral("PASS (glyph ranges, screen-only cover, callout, multi-line)");
}

// ---- the result window's picture (composite, fitted text, hit test) --------
//
// Its own synthetic capture, not ocrBoxTestImage(): these checks are about the
// picture the window saves and the covers it draws, not about OCR.
static QImage ocrResultPictureImage()
{
    QImage image(900, 420, QImage::Format_RGB32);
    image.fill(QColor(250, 250, 245));
    QPainter painter(&image);
    for (int i = 0; i < 4; ++i) {
        const int y = 60 + i * 90;
        // Thin strokes, not a filled box: a real line box is mostly page with
        // ink in it, and the cover colour is sampled from that majority.
        painter.fillRect(QRect(70, y + 14, 500 - (i % 2) * 90, 8), QColor(22, 22, 22));
    }
    painter.end();
    return image;
}

static QVariantList ocrResultPictureLines()
{
    const QStringList texts{QStringLiteral("Unisic captures"), QStringLiteral("Save the picture"),
                            QStringLiteral("Copy or edit it"), QStringLiteral("Zoom to 200%")};
    QVariantList lines;
    for (int i = 0; i < texts.size(); ++i) {
        lines.append(QVariantMap{{QStringLiteral("text"), texts.at(i)},
                                 {QStringLiteral("x"), 68},
                                 {QStringLiteral("y"), 60 + i * 90},
                                 {QStringLiteral("width"), 504 - (i % 2) * 90},
                                 {QStringLiteral("height"), 36},
                                 {QStringLiteral("start"), 0},
                                 {QStringLiteral("length"), texts.at(i).size()}});
    }
    return lines;
}

// The same four lines one glyph at a time, the way both OCR engines emit them:
// a partial selection then resolves to a real word rect instead of the whole
// line, which is what the M4.6 preview has to show by eye.
static QVector<OcrWord> ocrResultPictureWords()
{
    const QVariantList lines = ocrResultPictureLines();
    QVector<OcrWord> words;
    for (int line = 0; line < lines.size(); ++line) {
        const QVariantMap entry = lines.at(line).toMap();
        const QString text = entry.value(QStringLiteral("text")).toString();
        const QRect box(entry.value(QStringLiteral("x")).toInt(),
                        entry.value(QStringLiteral("y")).toInt(),
                        entry.value(QStringLiteral("width")).toInt(),
                        entry.value(QStringLiteral("height")).toInt());
        const int step = qMax(1, box.width() / qMax(1, text.size()));
        int x = box.x();
        bool firstGlyph = true;
        for (const QString &token : text.split(QLatin1Char(' '))) {
            bool firstOfWord = true;
            for (const QChar c : token) {
                OcrWord word;
                word.line = line;
                word.text = QString(c);
                word.rect = QRect(x, box.y(), step, box.height());
                word.spaceBefore = firstOfWord && !firstGlyph;
                firstGlyph = false;
                firstOfWord = false;
                words.append(word);
                x += step;
            }
            x += step; // the space between two words is not a glyph
        }
    }
    return words;
}

void AppContext::devTestTranslationPartialOverlay()
{
    if (!devBuild())
        return;
    // A synthetic result with per-glyph boxes, so a word's anchor is the word
    // and not its line. The first press opens the window with a short answer
    // (a cover), the next with a long one (a callout).
    const QImage image = ocrResultPictureImage();
    m_ocrResult->setResult(image, ocrResultPictureWords(), QString());
    const int start = m_ocrResult->text().indexOf(QStringLiteral("the"));
    if (start < 0) {
        showToast(tr("Dev: translation partial overlay: FAIL (fixture word)"), true);
        return;
    }
    const bool longAnswer = m_partialPreviewLong;
    m_partialPreviewLong = !m_partialPreviewLong;
    m_ocrResult->setPartialTranslationForPreview(
        start, 3,
        longAnswer ? tr("A translation far too long to fit on one short word, so it is anchored to it instead")
                   : tr("Captured"));
    emit ocrResultReady();
    showToast(tr("Dev: translation partial overlay: PASS (%1)")
                  .arg(m_ocrResult->partialPresentation()),
              m_ocrResult->partialPresentation() == QLatin1String("pane"));
}

static QString ocrResultImageCheck()
{
    const QImage image = ocrResultPictureImage();
    const QVariantList lines = ocrResultPictureLines();
    const QStringList translated{QStringLiteral("Unisic robi zrzuty"), QStringLiteral("Zapisz obraz"),
                                 QStringLiteral("Skopiuj albo edytuj"), QStringLiteral("Powieksz do 200%")};
    QString joined;
    const QVariantList overlay =
        OcrResultController::translatedLineMap(lines, translated, image, &joined);
    if (overlay.size() != lines.size())
        return QStringLiteral("FAIL (overlay size)");

    // Every cover carries the size the ONE fitting rule chose, and a click in
    // the middle of it finds that line.
    for (int i = 0; i < overlay.size(); ++i) {
        const QVariantMap entry = overlay.at(i).toMap();
        const QRect cover(entry.value(QStringLiteral("x")).toInt(),
                          entry.value(QStringLiteral("y")).toInt(),
                          entry.value(QStringLiteral("width")).toInt(),
                          entry.value(QStringLiteral("height")).toInt());
        const int fontSize = entry.value(QStringLiteral("fontSize")).toInt();
        if (fontSize < OcrResultController::kMinFitPixelSize
            || fontSize > qMax(8, cover.height()))
            return QStringLiteral("FAIL (fitted size)");
        if (entry.value(QStringLiteral("overflow")).toBool()
            || entry.value(QStringLiteral("rtl")).toBool())
            return QStringLiteral("FAIL (cover flags)");
        if (OcrResultController::lineIndexAt(overlay, cover.center()) != i)
            return QStringLiteral("FAIL (hit test)");
    }

    // The picture handed to Save, Copy image and the editor is the capture's
    // own, with the covers laid on it.
    const QImage composite = OcrResultController::composeOverlay(image, overlay);
    if (composite.size() != image.size())
        return QStringLiteral("FAIL (composite size)");
    const QRect first(overlay.at(0).toMap().value(QStringLiteral("x")).toInt(),
                      overlay.at(0).toMap().value(QStringLiteral("y")).toInt(),
                      overlay.at(0).toMap().value(QStringLiteral("width")).toInt(),
                      overlay.at(0).toMap().value(QStringLiteral("height")).toInt());
    const QColor ink(overlay.at(0).toMap().value(QStringLiteral("foreground")).toString());
    bool inkInside = false;
    for (int y = first.top(); y <= first.bottom() && !inkInside; ++y) {
        for (int x = first.left(); x <= first.right(); ++x) {
            const QRgb pixel = composite.pixel(x, y);
            if (qRed(pixel) == ink.red() && qGreen(pixel) == ink.green()
                && qBlue(pixel) == ink.blue()) {
                inkInside = true;
                break;
            }
        }
    }
    if (!inkInside)
        return QStringLiteral("FAIL (no text in the cover)");

    // A multi-column page: the sideways overshoot stops at the neighbour on the
    // same row instead of covering its first letter.
    const QVariantList columns{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Left")},
                    {QStringLiteral("x"), 40}, {QStringLiteral("y"), 40},
                    {QStringLiteral("width"), 180}, {QStringLiteral("height"), 40}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("Right")},
                    {QStringLiteral("x"), 260}, {QStringLiteral("y"), 40},
                    {QStringLiteral("width"), 180}, {QStringLiteral("height"), 40}}};
    QString stub;
    const QVariantList twoColumns = OcrResultController::translatedLineMap(
        columns, {QStringLiteral("Lewa kolumna"), QStringLiteral("Prawa kolumna")}, image, &stub);
    const QVariantMap left = twoColumns.at(0).toMap();
    const int leftRight = left.value(QStringLiteral("x")).toInt()
                          + left.value(QStringLiteral("width")).toInt() - 1;
    if (leftRight >= 260)
        return QStringLiteral("FAIL (cover reaches the next column)");

    // RTL and overflow are carried for the window and the composite to honour.
    const QVariantList oneLine{QVariantMap{{QStringLiteral("text"), QStringLiteral("x")},
                                           {QStringLiteral("x"), 40}, {QStringLiteral("y"), 200},
                                           {QStringLiteral("width"), 180},
                                           {QStringLiteral("height"), 40}}};
    const QVariantList rtl = OcrResultController::translatedLineMap(
        oneLine, {QStringLiteral("\u0645\u0631\u062d\u0628\u0627")}, image, &stub);
    if (rtl.isEmpty() || !rtl.at(0).toMap().value(QStringLiteral("rtl")).toBool())
        return QStringLiteral("FAIL (RTL flag)");
    const QVariantList narrow{QVariantMap{{QStringLiteral("text"), QStringLiteral("x")},
                                          {QStringLiteral("x"), 40}, {QStringLiteral("y"), 260},
                                          {QStringLiteral("width"), 18},
                                          {QStringLiteral("height"), 10}}};
    const QVariantList clipped = OcrResultController::translatedLineMap(
        narrow, {QStringLiteral("A translation that cannot fit an 18 px wide line")},
        image, &stub);
    if (clipped.isEmpty() || !clipped.at(0).toMap().value(QStringLiteral("overflow")).toBool())
        return QStringLiteral("FAIL (overflow flag)");

    return QStringLiteral("PASS (fitted text, composite at source size, hit test, neighbour cap, "
                          "RTL, overflow)");
}

void AppContext::devTestOcrResultImage()
{
    if (!devBuild())
        return;
    const QString result = ocrResultImageCheck();
    showToast(tr("Dev: OCR result image: %1").arg(result),
              !result.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestOcrResultWindow()
{
    if (!devBuild())
        return;
    // A complete result with a translation, from nothing but a synthetic image:
    // no OCR model and no endpoint, so the window's Save/Copy image, Edit in
    // editor, zoom and divider can all be exercised on any machine.
    const QImage image = ocrResultPictureImage();
    const QVariantList lines = ocrResultPictureLines();
    QVector<OcrWord> words;
    for (int i = 0; i < lines.size(); ++i) {
        const QVariantMap line = lines.at(i).toMap();
        OcrWord word;
        word.line = i;
        word.text = line.value(QStringLiteral("text")).toString();
        word.rect = QRect(line.value(QStringLiteral("x")).toInt(),
                          line.value(QStringLiteral("y")).toInt(),
                          line.value(QStringLiteral("width")).toInt(),
                          line.value(QStringLiteral("height")).toInt());
        words.append(word);
    }
    m_ocrResult->setResult(image, words, QString());
    m_ocrResult->setTranslationForPreview(
        {QStringLiteral("Unisic robi zrzuty"), QStringLiteral("Zapisz obraz"),
         QStringLiteral("Skopiuj albo edytuj"), QStringLiteral("Powieksz do 200%")});
    emit ocrResultReady();
    showToast(tr("Dev: OCR result window: PASS (%1 lines, translated)")
                  .arg(m_ocrResult->translatedLines().size()));
}

void AppContext::devTestOcrAction()
{
    if (!devBuild())
        return;
    // The OCR chip's path on the synthetic fixture: OCR, copy the text, open
    // the result window on Original. No overlay, nothing saved or uploaded.
    ocrImage(ocrBoxTestImage(), false);
    showToast(tr("Dev: OCR action: running (the result window follows)"));
}

void AppContext::devTestTranslationAction()
{
    if (!devBuild())
        return;
    // The Translate chip's path on the synthetic fixture. With an endpoint and
    // model configured this sends that fixed fixture text (never a capture);
    // without one it still opens the window on the Translation layer, where the
    // standing setup line and the error line are the state worth checking.
    ocrImage(ocrBoxTestImage(), true);
    showToast(tr("Dev: Translate action: running (the result window follows on Translation)"));
}

void AppContext::devTestPaddleOcr()
{
    if (!devBuild())
        return;
    PaddleOcr *paddle = m_ocr->paddle();
    if (!paddle || paddle->effectiveTier().isEmpty()) {
        showToast(tr("Dev: PaddleOCR: SKIP (no model)"));
        return;
    }
    if (!paddle->ready()) {
        showToast(tr("Dev: PaddleOCR: SKIP (no ONNX Runtime)"));
        return;
    }
    paddle->recognizeBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
        if (!err.isEmpty())
            showToast(tr("Dev: PaddleOCR: FAIL (%1)").arg(err), true);
        else
            showToast(tr("Dev: PaddleOCR: %1 (%2 glyphs)")
                          .arg(words.size() >= 4 ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                          .arg(words.size()),
                      words.size() < 4);
    });
}

void AppContext::devTestOcrScripts()
{
    if (!devBuild())
        return;
    PaddleOcr *paddle = m_ocr->paddle();
    if (!paddle) {
        showToast(tr("Dev: OCR scripts: SKIP (not built)"));
        return;
    }
    const bool routes = PaddleOcr::scriptForTesseractLanguages(QStringLiteral("kor"))
                            == QStringLiteral("korean")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("ara+fas"))
                               == QStringLiteral("arabic")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("rus+ukr"))
                               == QStringLiteral("cyrillic")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("hin"))
                               == QStringLiteral("devanagari")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tam"))
                               == QStringLiteral("tamil")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tel"))
                               == QStringLiteral("telugu")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tha"))
                               == QStringLiteral("thai")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("ell"))
                               == QStringLiteral("greek")
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("kor+jpn")).isEmpty()
                        && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("heb")).isEmpty();
    const QVariantList states = paddle->scriptStates();
    if (!routes || states.size() != 8) {
        showToast(tr("Dev: OCR scripts: FAIL (routing or state table)"), true);
        return;
    }
    QString installed;
    for (const QVariant &v : states) {
        if (v.toMap().value(QStringLiteral("state")).toString()
            == QLatin1String("downloaded")) {
            installed = v.toMap().value(QStringLiteral("id")).toString();
            break;
        }
    }
    if (installed.isEmpty()) {
        showToast(tr("Dev: OCR scripts: PASS (routing; no script model installed)"));
        return;
    }
    if (!paddle->ready()) {
        showToast(tr("Dev: OCR scripts: PASS (routing), SKIP (no ONNX Runtime)"));
        return;
    }
    paddle->recognizeScriptBoxes(
        ocrBoxTestImage(), installed,
        [this, installed](const QVector<OcrWord> &words, const QString &err) {
            if (!err.isEmpty()) {
                showToast(tr("Dev: OCR scripts: FAIL (%1)").arg(err), true);
                return;
            }
            const bool ok = words.size() >= 4;
            showToast(tr("Dev: OCR scripts: %1 (%2 read %3 glyphs)")
                          .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                               PaddleOcr::scriptName(installed))
                          .arg(words.size()),
                      !ok);
        });
}

void AppContext::devTestOcrResult()
{
    if (!devBuild())
        return;
    const QImage image = ocrBoxTestImage();
    ocrBoxes(image, [this, image](const QVector<OcrWord> &words, const QString &err) {
        if (!err.isEmpty() || words.isEmpty()) {
            showToast(tr("Dev: OCR result: FAIL (%1)")
                          .arg(err.isEmpty() ? tr("no text found") : err),
                      true);
            return;
        }
        m_ocrResult->setResult(image, words, QString());
        emit ocrResultReady();
        showToast(tr("Dev: OCR result: PASS (%1 lines)")
                      .arg(m_ocrResult->lines().size()));
    });
}

void AppContext::devTestTranslation()
{
    if (!devBuild())
        return;
    const QString result = translationCheck();
    showToast(tr("Dev: translation: %1").arg(result), !result.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestOcrRedactPattern()
{
    if (!devBuild())
        return;
    ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
        showToast(!err.isEmpty() ? tr("Dev: auto-redact pattern: FAIL (%1)").arg(err)
                                 : tr("Dev: auto-redact pattern: %1").arg(ocrRedactPatternCheck(words)),
                  !err.isEmpty());
    });
}

void AppContext::devTestOcrAutoLang()
{
    if (!devBuild())
        return;
    const QString detected = OcrEngine::detectedLanguages();
    // Pin the script→langpack mapping deterministically (no OSD traineddata
    // needed): a distinct script narrows to its pack + eng, Latin/Cyrillic keep
    // the full set. Uses a synthetic install list so the result is stable.
    const QString avail = QStringLiteral("eng+pol+ara+jpn+heb+rus");
    struct { const char *script; const char *want; } cases[] = {
        {"Arabic", "eng+ara"}, {"Japanese", "eng+jpn"}, {"Hebrew", "eng+heb"},
        {"Han", "eng+jpn"} /* no chi installed → nothing; falls to "" */,
        {"Latin", ""}, {"Cyrillic", ""},
    };
    QString mapErr;
    for (const auto &c : cases) {
        const QString got = OcrEngine::languagesForScript(QLatin1String(c.script), avail);
        // Han with no chi_* installed → "" (nothing to narrow to); accept that.
        const QString want = (QLatin1String(c.script) == QLatin1String("Han"))
                                 ? QString() : QString::fromLatin1(c.want);
        if (got != want) {
            mapErr = QStringLiteral("%1→'%2' (want '%3')")
                         .arg(QLatin1String(c.script), got, want);
            break;
        }
    }
    const QString osd = OcrEngine::scriptDetectionAvailable()
                            ? QStringLiteral("OSD ready") : QStringLiteral("no osd.traineddata");
    const bool ok = !detected.isEmpty() && mapErr.isEmpty();
    showToast(tr("Dev: OCR auto language: %1 (installed: %2; %3; map: %4)")
                  .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                       detected.isEmpty() ? QStringLiteral("none") : detected, osd,
                       mapErr.isEmpty() ? QStringLiteral("ok") : mapErr),
              !ok);
}

void AppContext::devTestZipExport()
{
    if (!devBuild())
        return;
    if (!zipUnavailableReason().isEmpty()) {
        showToast(tr("Dev: ZIP export: SKIP (zip not installed)"));
        return;
    }
    const QString dir = QDir::tempPath();
    QStringList files;
    for (int i = 1; i <= 2; ++i) {
        QImage im(64, 64, QImage::Format_ARGB32);
        im.fill(i == 1 ? Qt::red : Qt::blue);
        const QString p = dir + QStringLiteral("/unisic-zip-test-%1.png").arg(i);
        im.save(p, "PNG");
        files << p;
    }
    const QString dest = dir + QStringLiteral("/unisic-zip-test.zip");
    exportFilesToZip(files, dest, [this, files, dest](bool ok, const QString &msg) {
        showToast(tr("Dev: ZIP export: %1")
                      .arg(ok ? tr("PASS (%1)").arg(msg) : tr("FAIL (%1)").arg(msg)),
                  !ok);
        for (const QString &f : files)
            QFile::remove(f);
        QFile::remove(dest);
    });
}

void AppContext::devTestCaptureSound()
{
    if (!devBuild())
        return;
    playCaptureSound();
    showToast(tr("Dev: played capture sound '%1'").arg(m_settings->captureSound()));
}

void AppContext::devTestRecordingSound()
{
    if (!devBuild())
        return;
    playRecordingSound();
    showToast(tr("Dev: played recording sound '%1'").arg(m_settings->recordingSound()));
}

void AppContext::devTestRecordStartSound()
{
    if (!devBuild())
        return;
    playRecordStartSound();
    showToast(tr("Dev: played record-start sound '%1'").arg(m_settings->recordStartSound()));
}

void AppContext::devTestTrashSound()
{
    if (!devBuild())
        return;
    playTrashSound();
    showToast(tr("Dev: played the fixed trash sound"));
}

void AppContext::devTestCountdown()
{
    if (!devBuild())
        return;
    if (m_settings->recordCountdownSec() <= 0) {
        showToast(tr("Dev: countdown is 0s (off) - set it in Recording settings"));
        return;
    }
    // Exercise the real in-frame countdown: set a centered test region (same as
    // the record-border test) so startRecorderCountdown pops the frame with the
    // number ticking inside it, then tears it down at the end.
    QScreen *screen = QGuiApplication::primaryScreen();
    if (screen && capRecordBorder()) {
        const qreal dpr = screen->devicePixelRatio() > 0 ? screen->devicePixelRatio() : 1.0;
        const int pw = qRound(screen->geometry().width() * dpr);
        const int ph = qRound(screen->geometry().height() * dpr);
        m_pendingRecordRegion = QRect(pw * 3 / 10, ph * 3 / 10, pw * 2 / 5, ph * 2 / 5);
        m_pendingRecordScreen = screen;
    }
    // Dev: no real recorder/portal, so armed() never fires — drive the countdown
    // visuals directly (commit() no-ops with no recording), then tear the demo
    // frame down a moment after the countdown + start-cue tail.
    const int secs = qBound(1, m_settings->recordCountdownSec(), 10);
    m_recordHoldActive = true; // commitRecordingAfterCue clears it
    runRecordCountdownVisuals(secs);
    QTimer::singleShot(secs * 1000 + 1200, this, [this]() {
        if (!recording())
            hideRecordBorder();
        showToast(tr("Dev: countdown finished - recording would start now"));
    });
}

void AppContext::devTestFullscreenCountdown()
{
    if (!devBuild())
        return;
    if (m_settings->recordCountdownSec() <= 0) {
        showToast(tr("Dev: countdown is 0s (off) - set it in Recording settings"));
        return;
    }
    // The full-screen / window path: NO pending region, so runRecordCountdownVisuals
    // takes the countdownOnly branch (big number centered on the screen, torn down
    // when it hits 0). Mirrors what startVideoScreen/startGifFullScreen produce.
    m_pendingRecordRegion = QRect();
    m_pendingRecordScreen = nullptr;
    const int secs = qBound(1, m_settings->recordCountdownSec(), 10);
    m_recordHoldActive = true;
    runRecordCountdownVisuals(secs);
    const bool overlay = (m_recordBorderWindow != nullptr || m_recordBorderHelper != nullptr);
    QTimer::singleShot(secs * 1000 + 1200, this, [this, overlay]() {
        if (!recording())
            hideRecordBorder();
        showToast(overlay
                      ? tr("Dev: full-screen countdown finished - recording would start now")
                      : tr("Dev: full-screen countdown fell back to a toast (no record-border support)"),
                  !overlay);
    });
}

void AppContext::devTestSaveDialog()
{
    if (!devBuild())
        return;
    QImage img(320, 200, QImage::Format_ARGB32);
    img.fill(QColor(0x2E, 0x23, 0x6C));
    const QString chosen = QFileDialog::getSaveFileName(
        nullptr, tr("Save capture (dev test)"),
        m_settings->saveDirectory() + QLatin1Char('/') + makeFileName(),
        tr("Images (*.png *.jpg *.jpeg *.webp)"));
    if (chosen.isEmpty()) {
        showToast(tr("Dev: save dialog cancelled"));
        return;
    }
    const QFileInfo fi(chosen);
    const QString path = saveImageTo(img, fi.absolutePath(), fi.fileName());
    showToast(path.isEmpty() ? tr("Dev: save FAILED")
                             : tr("Dev: saved to %1").arg(path),
              path.isEmpty());
}

void AppContext::devTestFilename()
{
    if (!devBuild())
        return;
    QString dir = m_settings->saveDirectory();
    if (m_settings->dateSubfolders())
        dir += QLatin1Char('/')
             + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM"));
    showToast(tr("Dev: next file = %1/%2 (counter=%3, subfolders=%4, stripMeta=%5)")
                  .arg(dir, makeFileName())
                  .arg(m_settings->filenameCounter())
                  .arg(m_settings->dateSubfolders() ? tr("on") : tr("off"),
                       m_settings->stripMetadata() ? tr("on") : tr("off")));
}

void AppContext::devTestActiveWindowGeometry()
{
    if (!devBuild())
        return;
    if (!KWinWindowGeometry::isAvailable()) {
        showToast(tr("Dev: active-window geometry needs KWin on the session bus"), true);
        return;
    }
    // Deliberately reports the raw KWin answer, not the converted crop: when the
    // selected area is off, the first question is always whether KWin's rect or
    // our screen conversion is the wrong one.
    auto *geom = new KWinWindowGeometry(this);
    geom->queryActiveWindow([this, geom](const QRect &r, const QString &err) {
        geom->deleteLater();
        if (!err.isEmpty()) {
            showToast(tr("Dev: active-window geometry FAILED - %1").arg(err), true);
            return;
        }
        QScreen *s = QGuiApplication::screenAt(r.center());
        // Second half: what the overlay's W key would select on that screen,
        // at 1:1 freeze scale. Same answer as the rect above when the window
        // is fully on one monitor - a difference means the clip or the origin
        // shift is off, which is the only arithmetic between the two.
        const QRectF sel = OverlayController::selectionForScreen(
            r, s, s ? s->geometry().size() : QSize());
        showToast(tr("Dev: active window %1x%2 at %3,%4 (logical) on %5, DPR %6; overlay selects %7x%8 at %9,%10")
                      .arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y())
                      .arg(s ? s->name() : tr("no screen"))
                      .arg(s ? s->devicePixelRatio() : 0.0)
                      .arg(qRound(sel.width())).arg(qRound(sel.height()))
                      .arg(qRound(sel.x())).arg(qRound(sel.y())));
    });
}

void AppContext::devTestCardPreview()
{
    if (!devBuild())
        return;
    if (!m_settings->showCapturePopup() || !m_settings->showNotifications()) {
        showToast(tr("Dev: card preview needs the stylized card enabled "
                     "(Preferences → Show notifications / capture card)"), true);
        return;
    }
    previewCapturePopup();
    if (!m_previewNotif) {
        showToast(tr("Dev: card preview FAILED (no card was created)"), true);
        return;
    }
    showToast(tr("Dev: card preview - withdrawing in 3 s"));
    QTimer::singleShot(3000, this, [this] { hideCapturePopupPreview(); });
}

void AppContext::devTestNotification()
{
    if (!devBuild())
        return;
    // Full parity with a real capture — including the gates. A dev test that
    // bypassed them "worked" while every real capture card was suppressed,
    // which made the suppression look like a notification bug. Explain instead.
    if (!m_settings->showNotifications()) {
        showToast(tr("Dev: ALL notifications are disabled in Settings "
                     "(Preferences → Show notifications)"), true);
        return;
    }
    if (!m_settings->showCapturePopup())
        showToast(tr("Dev: stylized cards are off - falling back to a native "
                     "desktop notification"));
    const bool inhibited = nowInhibited();
    if (inhibited && m_settings->muteOnFullscreen())
        showToast(tr("Dev: cards are currently muted (fullscreen / Do Not Disturb "
                     "inhibition is active)"), true);
    showCaptureNotification(devTestImage(), QString(), QStringLiteral("image"), inhibited);
}

void AppContext::devTestNotificationOrder()
{
    if (!devBuild())
        return;
    if (!m_settings->showCapturePopup() || !m_settings->showNotifications()) {
        devTestCardPreview();
        return;
    }

    // The preview override exercises the exact settings snapshot and host path
    // a real card uses, but never dirties the user's persisted order.
    previewCapturePopup({
        {QStringLiteral("notificationActionOrder"),
         QStringLiteral("folder,upload,copy,edit,link,qr,ocr,trim,delete")},
        {QStringLiteral("hiddenNotifActions"), QString()},
        {QStringLiteral("capturePopupDurationSec"), 6},
    });
    QTimer::singleShot(6000, this, [this] { hideCapturePopupPreview(); });
}

// A window shown this turn is not laid out on every platform yet: on Windows
// its content item stays 0x0 until the native window is exposed, so an event
// sent before then reaches no item at all. Runs `then` once win is exposed and
// sized, or after 3 s, so a window that never shows still gets its check.
static void whenLaidOut(QQuickWindow *win, QObject *ctx, std::function<void()> then)
{
    const auto ready = [](QQuickWindow *w) {
        return !w || (w->isExposed() && w->contentItem()->width() > 0);
    };
    if (ready(win)) {
        then();
        return;
    }
    auto *poll = new QTimer(ctx);
    poll->setInterval(25);
    QObject::connect(poll, &QTimer::timeout, ctx,
                     [poll, ready, w = QPointer<QQuickWindow>(win), ticks = 0,
                      then = std::move(then)]() mutable {
                         if (!ready(w) && ++ticks < 120)
                             return;
                         poll->stop();
                         poll->deleteLater();
                         then();
                     });
    poll->start();
}

// Drives the editor's bottom-bar zoom control the way clicks do and reads the
// view zoom back: the percentage toggles fit <-> 100%, + and - step from
// there. Only the view property is read, so a pass also means nothing here
// went near the image.
static QString editorZoomCheck(QQuickWindow *win)
{
    if (!win)
        return QStringLiteral("FAIL (no editor window)");
    auto *flick = win->findChild<QQuickItem *>(QStringLiteral("editorCanvasFlick"));
    auto *pct = win->findChild<QQuickItem *>(QStringLiteral("editorZoomPct"));
    auto *in = win->findChild<QQuickItem *>(QStringLiteral("editorZoomIn"));
    auto *out = win->findChild<QQuickItem *>(QStringLiteral("editorZoomOut"));
    if (!flick || !pct || !in || !out)
        return QStringLiteral("FAIL (zoom control not found)");
    const auto zoom = [flick] { return flick->property("zoom").toDouble(); };
    if (zoom() != 0)
        return QStringLiteral("FAIL (opened at %1, not fit)").arg(zoom());
    // Ctrl+wheel through the window, the way a real notch arrives: delivery
    // picks the item under the point, so anything stacked over the canvas
    // that eats wheel events shows up here and not in the button checks.
    // Once per device class: Qt on Wayland tags some wheels as TouchPad, and
    // a handler left at its Mouse-only default declined exactly those.
    const QPointF at = flick->mapToScene(QPointF(flick->width() / 2, flick->height() / 2));
    int wheels = 0;
    const QPointingDevice *wheelDevice = nullptr;
    for (const QInputDevice *d : QInputDevice::devices()) {
        if (d->type() != QInputDevice::DeviceType::Mouse
            && d->type() != QInputDevice::DeviceType::TouchPad)
            continue;
        wheelDevice = static_cast<const QPointingDevice *>(d);
        QWheelEvent wheel(at, win->mapToGlobal(at), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::ControlModifier, Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                          wheelDevice);
        QCoreApplication::sendEvent(win, &wheel);
        if (zoom() == 0)
            return QStringLiteral("FAIL (Ctrl+wheel from %1 did not zoom)").arg(d->name());
        flick->setProperty("zoom", 0);
        ++wheels;
    }
    // A bare notch zooms too, as in a photo viewer: on Wayland a mouse wheel
    // arrives with pixelDelta (0,0), which is what tells it from a touchpad.
    if (wheelDevice) {
        QWheelEvent notch(at, win->mapToGlobal(at), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                          wheelDevice);
        QCoreApplication::sendEvent(win, &notch);
        if (zoom() == 0)
            return QStringLiteral("FAIL (a bare wheel notch did not zoom)");
        flick->setProperty("zoom", 0);
    }
    QMetaObject::invokeMethod(pct, "_activate");
    if (!qFuzzyCompare(zoom(), 1.0))
        return QStringLiteral("FAIL (percentage gave %1, not 100%)").arg(zoom());
    QMetaObject::invokeMethod(in, "clicked");
    const double zoomedIn = zoom();
    if (!(zoomedIn > 1.0))
        return QStringLiteral("FAIL (+ gave %1)").arg(zoomedIn);
    QMetaObject::invokeMethod(out, "clicked");
    if (!(zoom() < zoomedIn))
        return QStringLiteral("FAIL (- gave %1 from %2)").arg(zoom()).arg(zoomedIn);
    // Panning, at the largest zoom so the image overflows the view: a
    // touchpad scroll (real pixels) moves the view instead of zooming, and so
    // does a left drag, since the editor opens with no tool picked.
    flick->setProperty("zoom", flick->property("maxZoom"));
    if (!flick->property("canPan").toBool())
        return QStringLiteral("FAIL (nothing to pan at %1: content %2x%3 in %4x%5)")
            .arg(zoom())
            .arg(flick->property("contentWidth").toDouble())
            .arg(flick->property("contentHeight").toDouble())
            .arg(flick->width())
            .arg(flick->height());
    const auto contentY = [flick] { return flick->property("contentY").toDouble(); };
    const double zoomedMax = zoom();
    if (wheelDevice) {
        flick->setProperty("contentY", 0);
        QWheelEvent scroll(at, win->mapToGlobal(at), QPoint(0, -24), QPoint(0, -120), Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                           wheelDevice);
        QCoreApplication::sendEvent(win, &scroll);
        if (!(contentY() > 0) || zoom() != zoomedMax)
            return QStringLiteral("FAIL (touchpad scroll gave y %1, zoom %2)").arg(contentY()).arg(zoom());
    }
    flick->setProperty("contentY", 0);
    const QPointF up = at - QPointF(0, 24);
    QMouseEvent press(QEvent::MouseButtonPress, at, win->mapToGlobal(at), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, up, win->mapToGlobal(up), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, up, win->mapToGlobal(up), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(win, &press);
    QCoreApplication::sendEvent(win, &move);
    QCoreApplication::sendEvent(win, &release);
    if (!(contentY() > 0))
        return QStringLiteral("FAIL (dragging with no tool did not pan)");
    QMetaObject::invokeMethod(pct, "_activate");
    if (zoom() != 0)
        return QStringLiteral("FAIL (percentage did not return to fit)");
    return QStringLiteral("PASS (fit, Ctrl+wheel x%1, %2, 100%, +, -, %3, fit)")
        .arg(wheels)
        .arg(wheelDevice ? QStringLiteral("wheel") : QStringLiteral("no wheel device"))
        .arg(wheelDevice ? QStringLiteral("scroll and drag pan") : QStringLiteral("drag pan"));
}

void AppContext::devTestEditorZoom()
{
    if (!devBuild())
        return;
    QPointer<QQuickWindow> win;
    {
        CheckWindowCollector collect(this);
        openEditor(devTestImage());
        // Taken back from the collector, which would close the editor before
        // the check below gets to run on it.
        if (!m_checkWindows.isEmpty())
            win = m_checkWindows.takeLast();
    }
    whenLaidOut(win, this, [this, win] {
        const QString r = editorZoomCheck(win);
        if (win)
            win->close();
        showToast(tr("Dev: editor zoom %1").arg(r), !r.startsWith(QLatin1String("PASS")));
    });
}

// Scrolls the Flickable holding item so item is on screen, as a user would
// before pressing it: a press past the window edge reaches nothing.
static void scrollIntoView(QQuickItem *item)
{
    for (QQuickItem *f = item->parentItem(); f; f = f->parentItem()) {
        if (!f->property("contentY").isValid())
            continue;
        auto *content = f->property("contentItem").value<QQuickItem *>();
        if (!content)
            return;
        const qreal y = item->mapToItem(content, QPointF(0, 0)).y();
        const qreal maxY = qMax(0.0, f->property("contentHeight").toReal() - f->height());
        f->setProperty("contentY", qBound(0.0, y - 12, maxY));
        return;
    }
}

// Settings > Saving > filename template: a field once entered has to be
// leavable, by Escape and by a click on nothing (user-reported twice: "can't
// get out of the filename field"). Real key and mouse events through the
// window, so whatever eats them on the way shows up here.
static QString leaveFieldCheck(QQuickWindow *win)
{
    if (!win || !win->isVisible())
        return QStringLiteral("SKIP (main window not open)");
    const QVariant page0 = win->property("currentPage");
    win->setProperty("currentPage", 5);
    QCoreApplication::processEvents();
    auto *page = win->findChild<QQuickItem *>(QStringLiteral("settingsPage"));
    if (!page) {
        win->setProperty("currentPage", page0);
        return QStringLiteral("FAIL (settings page not found)");
    }
    const QVariant tab0 = page->property("tab");
    page->setProperty("tab", 4);
    QCoreApplication::processEvents();
    const auto restore = [&] { page->setProperty("tab", tab0); win->setProperty("currentPage", page0); };
    auto *field = win->findChild<QQuickItem *>(QStringLiteral("settingsTemplateField"));
    auto *caption = win->findChild<QQuickItem *>(QStringLiteral("settingsTemplateCaption"));
    if (!field || !caption) {
        restore();
        return QStringLiteral("FAIL (filename field not found)");
    }
    const auto focused = [field] { return field->property("inputActiveFocus").toBool(); };
    // Qt hands no item active focus in an inactive window. Ask for the window
    // once; the compositor may still say no, which is the SKIP below.
    if (!win->isActive()) {
        win->requestActivate();
        QElapsedTimer t;
        t.start();
        while (!win->isActive() && t.elapsed() < 1500)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    // Caption, field and switch fit one screen from the caption down. In a
    // short window (853x533 on a 150% 1280x800 screen) they sat below the
    // fold and the presses reached nothing, failing though nothing was wrong.
    scrollIntoView(caption);
    QMetaObject::invokeMethod(field, "forceFocus");
    if (!focused()) {
        restore();
        return QStringLiteral("SKIP (window inactive, the field cannot take focus)");
    }
    QKeyEvent escDown(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QKeyEvent escUp(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(win, &escDown);
    QCoreApplication::sendEvent(win, &escUp);
    if (focused()) {
        restore();
        return QStringLiteral("FAIL (Escape did not leave the field)");
    }
    QMetaObject::invokeMethod(field, "forceFocus");
    QKeyEvent retDown(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QKeyEvent retUp(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(win, &retDown);
    QCoreApplication::sendEvent(win, &retUp);
    if (focused()) {
        restore();
        return QStringLiteral("FAIL (Enter did not leave the field)");
    }
    const auto press = [win](const QPointF &at, const QPointF &releaseAt) {
        QMouseEvent down(QEvent::MouseButtonPress, at, win->mapToGlobal(at),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, releaseAt, win->mapToGlobal(releaseAt),
                       Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        // The move is what tells a MouseArea the pointer left it; without one
        // it still thinks it is hovered and calls the release a click.
        QMouseEvent move(QEvent::MouseMove, releaseAt, win->mapToGlobal(releaseAt),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &down);
        // Only when the release is elsewhere. On the first F8 after start the
        // settings pane took the grab from the switch on a move of 0 px, so
        // the click never landed (seen with mouseGrabberItem(); later runs
        // passed).
        if (releaseAt != at)
            QCoreApplication::sendEvent(win, &move);
        QCoreApplication::sendEvent(win, &up);
    };
    const QPointF beside = caption->mapToScene(QPointF(caption->width() / 2, caption->height() / 2));
    QMetaObject::invokeMethod(field, "forceFocus");
    press(beside, beside);
    if (focused()) {
        restore();
        return QStringLiteral("FAIL (a click beside the field did not leave it)");
    }
    // A press a control consumes: the switch takes it and takes no focus. The
    // release lands on the caption, so the switch never sees a click and the
    // user's setting stays as it was.
    auto *sw = win->findChild<QQuickItem *>(QStringLiteral("settingsOpenAfterSaveSwitch"));
    if (!sw) {
        restore();
        return QStringLiteral("FAIL (switch not found)");
    }
    const bool before = sw->property("checked").toBool();
    QMetaObject::invokeMethod(field, "forceFocus");
    press(sw->mapToScene(QPointF(sw->width() / 2, sw->height() / 2)), beside);
    const bool stuck = focused();
    const bool flipped = sw->property("checked").toBool() != before;
    if (flipped)
        QMetaObject::invokeMethod(sw, "toggled", Q_ARG(bool, before));
    // And whatever watches presses on the way must still let a real click
    // through: two clicks flip the switch and flip it back.
    const QPointF swAt = sw->mapToScene(QPointF(sw->width() / 2, sw->height() / 2));
    press(swAt, swAt);
    const bool clickWorks = sw->property("checked").toBool() != before;
    if (clickWorks)
        press(swAt, swAt);
    if (sw->property("checked").toBool() != before)
        QMetaObject::invokeMethod(sw, "toggled", Q_ARG(bool, before));
    restore();
    if (flipped)
        return QStringLiteral("FAIL (the switch toggled, the test changed a setting)");
    if (stuck)
        return QStringLiteral("FAIL (a press on a switch did not leave the field)");
    if (!clickWorks)
        return QStringLiteral("FAIL (a click no longer reaches the switch)");
    return QStringLiteral("PASS (Escape, Enter, click beside, press on a switch, switch still clicks)");
}

void AppContext::devTestLeaveField()
{
    if (!devBuild())
        return;
    const QString r = leaveFieldCheck(mainWindow());
    showToast(tr("Dev: leave filename field %1").arg(r), !r.startsWith(QLatin1String("PASS")));
}

void AppContext::devTestEditor()
{
    if (!devBuild())
        return;
    openEditor(devTestImage());
}

void AppContext::devTestHistory()
{
    if (!devBuild())
        return;
    m_history->addEntry(QString(), devTestImage(), QStringLiteral("image"));
    showToast(tr("Dev: added a test history entry"));
}

void AppContext::devTestFavoriteHistory()
{
    if (!devBuild())
        return;
    m_history->addEntry(QString(), devTestImage(), QStringLiteral("image"));
    m_history->setFavorite(0, true);
    showToast(tr("Dev: added a STARRED history entry; try Clear all / delete on it"));
}

void AppContext::devTestEditFromHistory()
{
    if (!devBuild())
        return;
    // Persist a throwaway image, register it in history, then open it in the
    // overwrite editor — the exact path the History "Edit" button drives.
    const QString p = saveImageAuto(devTestImage(), QStringLiteral("devtest-edit.png"));
    if (p.isEmpty()) {
        showToast(tr("Dev: couldn't save the test image"), true);
        return;
    }
    m_history->addEntry(p, devTestImage(), QStringLiteral("image"));
    editFromHistory(p);
}

void AppContext::devTestHistoryDrag()
{
    if (!devBuild())
        return;
    // The drag payload is built entirely by fileDragUri(); the QML drag gesture
    // itself can't be driven headlessly, so assert the uri-list string a drop
    // target would receive (spaces percent-encoded, empty path → empty).
    const QString uri = fileDragUri(QStringLiteral("/tmp/unisic drag test.png"));
    const bool ok = uri == QStringLiteral("file:///tmp/unisic%20drag%20test.png")
                    && fileDragUri(QString()).isEmpty();
    showToast(tr("Dev: history drag payload: %1")
                  .arg(ok ? QStringLiteral("PASS")
                          : QStringLiteral("FAIL (%1)").arg(uri)));
}

void AppContext::devTestNotificationDrag()
{
    if (!devBuild())
        return;
    // What the notification thumbnail hands a drop target: a saved capture drags
    // its real file (spaces percent-encoded); an unsaved one materializes a
    // private temp PNG on demand. The QML drag gesture can't run headlessly, so
    // assert only the payload. Stack notifications clean up their files on scope
    // exit (thumb + any temp drag file), so this leaves nothing behind.
    CaptureNotification saved(this, devTestImage(),
                              QStringLiteral("/tmp/unisic drag test.png"),
                              QStringLiteral("image"));
    const bool savedOk =
        saved.dragUri() == QStringLiteral("file:///tmp/unisic%20drag%20test.png");

    CaptureNotification unsaved(this, devTestImage(), QString(), QStringLiteral("image"));
    const QUrl du(unsaved.dragUri());
    const bool unsavedOk = du.isLocalFile() && QFile::exists(du.toLocalFile());

    const bool ok = savedOk && unsavedOk;
    showToast(tr("Dev: notification drag payload: %1")
                  .arg(ok ? QStringLiteral("PASS")
                          : QStringLiteral("FAIL (saved=%1 unsaved=%2)")
                                .arg(savedOk).arg(unsavedOk)),
              !ok);
}

void AppContext::devTestCopyLast()
{
    if (!devBuild())
        return;
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    devTestImage().save(&buf, "PNG");
    m_lastCaptureData = png;
    copyLastCapture();
    const bool ok = !QGuiApplication::clipboard()->image().isNull();
    showToast(tr("Dev: copy last capture: %1")
                  .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL (clipboard empty)")), !ok);
}

QString AppContext::copyFileCheck()
{
    // A space and a non-ASCII letter: the uri-list has to carry them encoded.
    const QString path = QDir::tempPath() + QStringLiteral("/unisic copy ż.gif");
    const QUrl url = QUrl::fromLocalFile(path);
    QScopedPointer<QMimeData> mime(makeFileMime(path));
    const bool built = mime->urls() == QList<QUrl>{url} && mime->text() == path
                       && mime->data(QStringLiteral("x-special/gnome-copied-files"))
                              == QByteArrayLiteral("copy\n") + url.toEncoded();
    copyFileToClipboard(path);
    const QMimeData *live = QGuiApplication::clipboard()->mimeData();
    const bool landed = live && live->urls() == QList<QUrl>{url};
    if (built && landed)
        return QStringLiteral("PASS (file, path text and GTK list)");
    return QStringLiteral("FAIL (offer=%1 clipboard=%2)").arg(built).arg(landed);
}

void AppContext::devTestCopyFile()
{
    if (!devBuild())
        return;
    const QString status = copyFileCheck();
    showToast(tr("Dev: copy recording file: %1").arg(status),
              status.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestClipboardHistory()
{
    if (!devBuild())
        return;
    // Live side effect first: on Plasma the image should now appear in the
    // clipboard applet's history (issue #51). Hand-checkable in Klipper.
    copyImageToClipboard(devTestImage());
    const QString status = clipboardHistoryHintCheck();
    showToast(tr("Dev: Klipper clipboard history: %1").arg(status),
              status.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestDiagLog()
{
    if (!devBuild())
        return;
    // Writes through the real handler, so this exercises redaction, the ring,
    // the file and the child-tag path exactly as a live run would.
    qWarning() << "Dev: diagnostic log check, Authorization: Bearer devtoken123 in"
               << QDir::homePath();
    DiagLog::appendRaw(QStringLiteral("dev"), QStringLiteral("synthetic helper line"));
    const QString tail = DiagLog::recentLines(4);
    const bool leaked = tail.contains(QStringLiteral("devtoken123"))
                        || tail.contains(QDir::homePath());
    const QString where = DiagLog::logFilePath().isEmpty()
                              ? tr("memory only")
                              : DiagLog::logFilePath();
    showToast(leaked ? tr("Dev: log FAILED to redact a secret")
                     : tr("Dev: log OK (%1 lines) - %2")
                           .arg(DiagLog::bufferedLineCount())
                           .arg(where),
              leaked);
}

void AppContext::devTestCrashReport()
{
    if (!devBuild())
        return;
    // Renders the REAL report through the same writer the signal handler uses,
    // into a temp file, without raising anything: the point is to check the
    // shape of what a user would paste, not to kill the app to get one.
    QTemporaryFile f;
    f.setAutoRemove(false);
    if (!f.open()) {
        showToast(tr("Dev: crash report: could not open a temp file"), true);
        return;
    }
    CrashHandler::devWriteSyntheticReport(f.handle(), SIGSEGV);
    f.flush();
    f.seek(0);
    const QString text = QString::fromUtf8(f.readAll());
    const bool ok = text.contains(QLatin1String("=== unisic crash report ==="))
                    && text.contains(QLatin1String("SIGSEGV"))
                    && text.contains(QLatin1String("backtrace"))
                    && text.count(QLatin1Char('\n')) > 6;
    showInFileManager(f.fileName());
    showToast(ok ? tr("Dev: crash report renders - opened it in the file manager")
                 : tr("Dev: crash report is malformed"),
              !ok);
}

void AppContext::devTestPreview()
{
    if (!devBuild())
        return;
    openPreview(devTestImage());
}

void AppContext::devTestShowInFolder()
{
    if (!devBuild())
        return;
    // Hand-checkable: the file manager should open the cache folder with this
    // file SELECTED (FileManager1, Explorer on Windows), not merely show the
    // folder (the fallback).
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/unisic-dev-show-in-folder.png");
    devTestImage().save(path);
    showInFileManager(path);
    showToast(tr("Dev: show in folder: check the file is selected in the file manager"));
}

void AppContext::devTestKWinRecord()
{
    if (!devBuild())
        return;
    if (!capKWinRecord()) {
        showToast(tr("Dev: KWin record: interface not granted (desktop file / not KWin)"), true);
        return;
    }
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    auto *stream = kwinScreencastProbe()->createOutputStream(
        screen, KWinScreencasting::Embedded);
    if (!stream) {
        showToast(tr("Dev: KWin record: stream request failed"), true);
        return;
    }
    connect(stream, &KWinScreencastStream::created, this, [this, stream](quint32 node) {
        showToast(tr("Dev: KWin record OK - PipeWire node %1, no portal dialog").arg(node));
        stream->deleteLater(); // closing the object ends the cast
    });
    connect(stream, &KWinScreencastStream::failed, this, [this, stream](const QString &e) {
        showToast(tr("Dev: KWin record failed: %1").arg(e), true);
        stream->deleteLater();
    });
}

void AppContext::devTestRecordBorder()
{
    if (!devBuild())
        return;
    if (!capRecordBorder()) {
        showToast(tr("Dev: record border: unsupported on this compositor"), true);
        return;
    }
    QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    // Centered region ≈ 40% of the primary screen, in physical pixels — the
    // same unit a real region recording hands to showRecordBorder().
    const qreal dpr = screen->devicePixelRatio() > 0 ? screen->devicePixelRatio() : 1.0;
    const int pw = qRound(screen->geometry().width() * dpr);
    const int ph = qRound(screen->geometry().height() * dpr);
    showRecordBorder(QRect(pw * 3 / 10, ph * 3 / 10, pw * 2 / 5, ph * 2 / 5), screen);
    const bool up = m_recordBorderWindow || m_recordBorderHelper;
    showToast(up ? tr("Dev: record border shown for 4 s")
                 : tr("Dev: record border FAILED to show"), !up);
    QTimer::singleShot(4000, this, [this] {
        if (!recording()) // a real region recording may own the frame by now
            hideRecordBorder();
    });
}

void AppContext::devTestPreviewFromHistory()
{
    if (!devBuild())
        return;
    // Same path the History pin button drives: file on disk -> preview.
    const QString p = saveImageAuto(devTestImage(), QStringLiteral("devtest-preview.png"));
    if (p.isEmpty()) {
        showToast(tr("Dev: couldn't save the test image"), true);
        return;
    }
    m_history->addEntry(p, devTestImage(), QStringLiteral("image"));
    previewFromHistory(p);
}

void AppContext::previewHopCheck(std::function<void(const QString &)> done)
{
    if (!m_layerShellAvailable)
        return done(QStringLiteral("SKIP (no layer-shell, the compositor moves the window)"));
    if (QGuiApplication::screens().size() < 2)
        return done(QStringLiteral("SKIP (one screen)"));
    if (!openPreview(devTestImage()))
        return done(QStringLiteral("FAIL (preview did not open)"));
    // The PNG encode runs on a worker and the surface maps after it; wait.
    QTimer::singleShot(1500, this, [this, done] {
        auto *win = m_lastPreview ? qobject_cast<QQuickWindow *>(m_lastPreview->parent()) : nullptr;
        if (!win || !win->screen())
            return done(QStringLiteral("FAIL (no preview window)"));
        QScreen *from = win->screen();
        QScreen *to = nullptr;
        for (QScreen *s : QGuiApplication::screens())
            if (s != from) { to = s; break; }
        if (!m_lastPreview->hopTo(to->geometry().center()))
            return done(QStringLiteral("FAIL (hopTo refused %1 -> %2)").arg(from->name(), to->name()));
        if (!win->isVisible())
            return done(QStringLiteral("FAIL (hop closed the preview)"));
        done(win->screen() == to
             ? QStringLiteral("PASS (%1 -> %2)").arg(from->name(), to->name())
             : QStringLiteral("FAIL (still on %1)").arg(win->screen()->name()));
    });
}

void AppContext::devTestPreviewScreenHop()
{
    if (!devBuild())
        return;
    previewHopCheck([this](const QString &result) {
        showToast(tr("Dev: preview screen hop: %1").arg(result),
                  result.startsWith(QLatin1String("FAIL")));
    });
}

QString AppContext::settingsRoundTripCheck()
{
    // Export -> parse -> verify every writable Settings property serialized ->
    // import the file back. Importing the just-exported effective config is a
    // no-op for values while exercising the whole read path.
    // QTemporaryFile: unique name + 0600 - a full export embeds destination
    // secrets (API keys), which must not sit world-readable in shared /tmp.
    QTemporaryFile tmp(QDir::tempPath() + QStringLiteral("/unisic-smoketest-XXXXXX.json"));
    if (!tmp.open())
        return QStringLiteral("FAIL (cannot create a temp file)");
    const QString path = tmp.fileName();
    tmp.close(); // exportSettings rewrites it in place; 0600 perms survive
    const QString keyBefore = m_settings->translationApiKey();
    const QString transcriptionKeyBefore = m_settings->transcriptionApiKey();
    const QString exportErr = exportSettings(QUrl::fromLocalFile(path));
    if (!exportErr.isEmpty())
        return QStringLiteral("FAIL (export: %1)").arg(exportErr);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("FAIL (cannot re-read %1)").arg(path);
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    // T4.2: the default export says so and leaves the translation key out;
    // every other writable property still round-trips.
    if (root.value(QStringLiteral("secrets")).toBool(true))
        return QStringLiteral("FAIL (default export claims to include secrets)");
    const QJsonObject s = root.value(QStringLiteral("settings")).toObject();
    if (s.contains(QStringLiteral("translationApiKey")))
        return QStringLiteral("FAIL (the translation key left the machine by default)");
    if (s.contains(QStringLiteral("transcriptionApiKey")))
        return QStringLiteral("FAIL (the transcription key left the machine by default)");
    QStringList missing;
    const QMetaObject *mo = m_settings->metaObject();
    for (int i = mo->propertyOffset(); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        if (p.isWritable() && QString::fromLatin1(p.name()) != QLatin1String("translationApiKey")
            && QString::fromLatin1(p.name()) != QLatin1String("transcriptionApiKey")
            && !s.contains(QString::fromLatin1(p.name())))
            missing << QString::fromLatin1(p.name());
    }
    if (!missing.isEmpty())
        return QStringLiteral("FAIL (not serialized: %1)").arg(missing.join(QLatin1String(", ")));

    const QString importErr = importSettings(QUrl::fromLocalFile(path));
    if (!importErr.isEmpty())
        return QStringLiteral("FAIL (import: %1)").arg(importErr);
    // A secrets-free file must not wipe the key already configured.
    if (m_settings->translationApiKey() != keyBefore)
        return QStringLiteral("FAIL (a secrets-free import wiped the translation key)");
    if (m_settings->transcriptionApiKey() != transcriptionKeyBefore)
        return QStringLiteral("FAIL (a secrets-free import wiped the transcription key)");

    // The explicit include option is the other half: the key and the secrets
    // marker are both there.
    QTemporaryFile full(QDir::tempPath() + QStringLiteral("/unisic-smoketest-full-XXXXXX.json"));
    if (!full.open())
        return QStringLiteral("FAIL (cannot create a second temp file)");
    const QString fullPath = full.fileName();
    full.close();
    const QString fullErr = exportSettings(QUrl::fromLocalFile(fullPath), true);
    if (!fullErr.isEmpty())
        return QStringLiteral("FAIL (include-secrets export: %1)").arg(fullErr);
    QFile fullFile(fullPath);
    if (!fullFile.open(QIODevice::ReadOnly))
        return QStringLiteral("FAIL (cannot re-read %1)").arg(fullPath);
    const QJsonObject fullRoot = QJsonDocument::fromJson(fullFile.readAll()).object();
    fullFile.close();
    if (!fullRoot.value(QStringLiteral("secrets")).toBool())
        return QStringLiteral("FAIL (include-secrets export does not say so)");
    if (!fullRoot.value(QStringLiteral("settings")).toObject().contains(
            QStringLiteral("translationApiKey")))
        return QStringLiteral("FAIL (include-secrets export dropped the translation key)");
    if (!fullRoot.value(QStringLiteral("settings")).toObject().contains(
            QStringLiteral("transcriptionApiKey")))
        return QStringLiteral("FAIL (include-secrets export dropped the transcription key)");

    return QStringLiteral("PASS (%1 settings + %2 destinations, secrets opt-in)")
        .arg(s.size())
        .arg(root.value(QStringLiteral("destinations")).toArray().size());
}

QString AppContext::toolShortcutsCheck() const
{
    if (!m_engine)
        return QStringLiteral("FAIL (no QML engine)");

    // Load the real singleton instead of duplicating the table in C++. The
    // expected ids below are a test oracle; both window key handlers resolve
    // through ToolCatalog.toolForShortcut(), so a missing/duplicate mapping is
    // caught before either UI is opened.
    QQmlComponent probeComponent(m_engine);
    probeComponent.setData(QByteArray(R"qml(
import QtQuick
import Unisic
QtObject {
    readonly property var expected: [
        { key: Qt.Key_V, id: "edit" },
        { key: Qt.Key_P, id: "pen" },
        { key: Qt.Key_L, id: "line" },
        { key: Qt.Key_A, id: "arrow" },
        { key: Qt.Key_M, id: "measure" },
        { key: Qt.Key_R, id: "rect" },
        { key: Qt.Key_O, id: "ellipse" },
        { key: Qt.Key_D, id: "callout" },
        { key: Qt.Key_T, id: "text" },
        { key: Qt.Key_H, id: "highlight" },
        { key: Qt.Key_B, id: "blur" },
        { key: Qt.Key_X, id: "pixelate" },
        { key: Qt.Key_E, id: "smarterase" },
        { key: Qt.Key_N, id: "step" },
        { key: Qt.Key_C, id: "crop" },
        { key: Qt.Key_K, id: "cutout" },
        { key: Qt.Key_G, id: "sticker" }
    ]
    readonly property bool valid: check()
    function check() {
        for (let i = 0; i < expected.length; ++i) {
            const editorTool = ToolCatalog.toolForShortcut(expected[i].key, "editor")
            if (!editorTool || editorTool.id !== expected[i].id)
                return false
            const overlayTool = ToolCatalog.toolForShortcut(expected[i].key, "overlay")
            if (expected[i].id === "crop" || expected[i].id === "cutout" || expected[i].id === "sticker") {
                if (overlayTool)
                    return false
            } else if (!overlayTool || overlayTool.id !== expected[i].id) {
                return false
            }
        }
        return true
    }
}
)qml"),
                          // A qrc base url keeps the compile synchronous: a custom
                          // scheme makes the implicit-import qmldir lookup go through
                          // the network loader, so the component never leaves Loading
                          // and create() returns null with an empty errorString.
                          QUrl(QStringLiteral("qrc:/ToolShortcutProbe.qml")));
    if (probeComponent.status() != QQmlComponent::Ready)
        return QStringLiteral("FAIL (probe %1: %2)")
            .arg(probeComponent.status() == QQmlComponent::Loading ? QStringLiteral("still loading")
                                                                   : QStringLiteral("not ready"),
                 probeComponent.errorString().simplified());
    std::unique_ptr<QObject> probe(probeComponent.create());
    if (!probe)
        return QStringLiteral("FAIL (probe create: %1)").arg(probeComponent.errorString().simplified());
    return probe->property("valid").toBool()
        ? QStringLiteral("PASS (17 editor, 14 overlay mappings)")
        : QStringLiteral("FAIL (catalog mapping mismatch)");
}

QString AppContext::captureStatsCheck()
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return QStringLiteral("SKIP (no scratch directory)");
    const QString scratch = dir.filePath(QStringLiteral("unisic.stats"));
    const QDate day(2026, 3, 1);
    if (!CaptureStats::record(scratch, day) || !CaptureStats::record(scratch, day)
        || !CaptureStats::record(scratch, day.addYears(-1)))
        return QStringLiteral("FAIL (scratch file not written)");
    const CaptureStats::Counts c = CaptureStats::read(scratch, day);
    if (c.today != 2 || c.month != 2 || c.year != 2 || c.total != 3)
        return QStringLiteral("FAIL (counted %1/%2/%3/%4, want 2/2/2/3)")
            .arg(c.today).arg(c.month).arg(c.year).arg(c.total);
    const CaptureStats::Counts real = CaptureStats::read(CaptureStats::filePath(), QDate::currentDate());
    if (!real.readable)
        return QStringLiteral("FAIL (%1 does not parse)").arg(CaptureStats::filePath());
    return QStringLiteral("PASS (%1 screenshots counted so far)").arg(real.total);
}

QString AppContext::historyFilterCheck()
{
    HistoryFilterModel f;
    f.setSourceModel(m_history);

    // Three scratch entries, one per filter dimension. Pathless (never saved),
    // so nothing reaches the trash when they are removed again below.
    const quint64 idImage = m_history->addEntry({}, devTestImage(), QStringLiteral("image"));
    const quint64 idRec = m_history->addEntry({}, devTestImage(), QStringLiteral("gif"));
    // A saved instant replay: same media kind as a recording, own category.
    const quint64 idReplay = m_history->addEntry({}, devTestImage(), QStringLiteral("video"), {}, {},
                                                 QStringLiteral("replay"));
    const quint64 idUploaded = m_history->addEntry({}, devTestImage(), QStringLiteral("image"),
                                                   QStringLiteral("https://example.invalid/smoke-xyzzy.png"));
    auto visible = [&f] {
        QSet<quint64> s;
        const QVariantList ids = f.entryIds();
        for (const QVariant &v : ids)
            s.insert(v.toULongLong());
        return s;
    };
    const QSet<quint64> seeded{idImage, idRec, idUploaded, idReplay};
    QStringList fails;
    auto expect = [&](const QString &what, const QSet<quint64> &want) {
        // Only the seeded ids are asserted: the user's real history is in the
        // same model and legitimately matches the same filters.
        if ((visible() & seeded) != want)
            fails << what;
    };

    f.setKindFilter(QStringLiteral("gif"));
    expect(QStringLiteral("kind=gif"), {idRec});
    f.setKindFilter(QStringLiteral("replay"));
    expect(QStringLiteral("kind=replay"), {idReplay});
    f.setKindFilter(QStringLiteral("image"));
    expect(QStringLiteral("kind=image"), {idImage, idUploaded});
    f.setKindFilter({});

    f.setUploadedOnly(true);
    expect(QStringLiteral("uploadedOnly"), {idUploaded});
    f.setUploadedOnly(false);

    m_history->setFavoriteByIds({QVariant(idImage)}, true);
    f.setFavoritesOnly(true);
    expect(QStringLiteral("favoritesOnly"), {idImage});
    f.setFavoritesOnly(false);
    m_history->setFavoriteByIds({QVariant(idImage)}, false);

    f.setSearchText(QStringLiteral("xyzzy"));   // matches the upload URL only
    expect(QStringLiteral("search"), {idUploaded});
    f.setSearchText({});
    expect(QStringLiteral("no filter"), seeded);

    // Batch delete, the History page's selection action.
    m_history->removeByIds({QVariant(idImage), QVariant(idRec), QVariant(idUploaded),
                            QVariant(idReplay)});
    if (!(visible() & seeded).isEmpty())
        fails << QStringLiteral("removeByIds");
    if (!m_history->entryById(idImage).isEmpty())
        fails << QStringLiteral("entryById after delete");

    return fails.isEmpty() ? QStringLiteral("PASS (kind, replay, uploaded, starred, search, batch delete)")
                           : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral(", ")));
}

QString AppContext::imgurSetupCheck()
{
    // 1) No stored destination may still carry the placeholder Client-ID that
    // shipped up to 0.7 — ensureBuiltins() repairs those on load.
    const QJsonArray dests = m_uploads->destinationsJson();
    for (const QJsonValue &v : dests) {
        const QString auth = v.toObject().value(QStringLiteral("headers")).toObject()
                              .value(QStringLiteral("Authorization")).toString();
        if (auth.contains(QStringLiteral("REPLACE_WITH_YOUR_IMGUR_CLIENT_ID")))
            return QStringLiteral("FAIL (placeholder Client-ID survives in '%1')")
                .arg(v.toObject().value(QStringLiteral("name")).toString());
    }

    // 2) The guard: an Imgur destination with no Client-ID must fail before any
    // request goes out, naming the fix. Scratch destination, removed below —
    // the user's own Imgur destination may legitimately have an ID by now.
    const QString scratch = QStringLiteral("unisic-smoke-imgur");
    m_uploads->saveDestination(QVariantMap{
        {QStringLiteral("name"), scratch},
        {QStringLiteral("type"), QStringLiteral("http")},
        {QStringLiteral("requestUrl"), QStringLiteral("https://api.imgur.com/3/image")},
        {QStringLiteral("fileFormName"), QStringLiteral("image")},
        {QStringLiteral("urlPath"), QStringLiteral("$json:data.link$")},
    });
    QString error;
    bool called = false;
    m_uploads->uploadDataTo({scratch}, QByteArray("not a real upload"),
                            QStringLiteral("smoke.png"), QStringLiteral("image/png"),
                            [&](const QString &, const QString &, const QString &err) {
        called = true;
        error = err;
    });
    m_uploads->removeDestination(scratch);
    if (!called)
        return QStringLiteral("FAIL (no Client-ID: upload was attempted, not refused)");
    if (!error.contains(QStringLiteral("Client-ID")))
        return QStringLiteral("FAIL (unhelpful error: %1)").arg(error.left(80));
    return QStringLiteral("PASS (placeholder purged, missing Client-ID refused early)");
}

QString AppContext::vgyMeCheck() const
{
    QStringList fails;
    if (!UploadManager::isVgyMe(QJsonObject{{QStringLiteral("requestUrl"), QStringLiteral("https://vgy.me/upload")}}))
        fails << QStringLiteral("isVgyMe missed https://vgy.me/upload");
    if (!UploadManager::isVgyMe(QJsonObject{{QStringLiteral("requestUrl"), QStringLiteral("https://i.vgy.me/upload")}}))
        fails << QStringLiteral("isVgyMe missed https://i.vgy.me/upload");
    if (UploadManager::isVgyMe(QJsonObject{{QStringLiteral("requestUrl"), QStringLiteral("https://catbox.moe/api")}}))
        fails << QStringLiteral("isVgyMe false positive on catbox.moe");

    const QJsonObject withKey{
        {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("userkey"), QStringLiteral("mySecretKey123")}}}};
    if (UploadManager::vgyMeUserKey(withKey) != QLatin1String("mySecretKey123"))
        fails << QStringLiteral("vgyMeUserKey failed to extract userkey");
    const QJsonObject withMixedKey{
        {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("UserKey"), QStringLiteral("mixedKey456")}}}};
    if (UploadManager::vgyMeUserKey(withMixedKey) != QLatin1String("mixedKey456"))
        fails << QStringLiteral("vgyMeUserKey failed to extract UserKey (case-insensitive)");

    const QJsonObject vgyDest{
        {QStringLiteral("urlPath"), QStringLiteral("$json:image$")},
        {QStringLiteral("deletionUrlPath"), QStringLiteral("$json:delete$")},
    };
    const QByteArray response(R"({"error":false,"url":"https://vgy.me/u/test123","image":"https://i.vgy.me/test123.png","delete":"https://vgy.me/delete/del456"})");
    const QString imgUrl = UploadManager::extractUrl(vgyDest, QStringLiteral("urlPath"), response);
    if (imgUrl != QLatin1String("https://i.vgy.me/test123.png"))
        fails << QStringLiteral("urlPath extract failed: ") + imgUrl;
    const QString delUrl = UploadManager::extractUrl(vgyDest, QStringLiteral("deletionUrlPath"), response);
    if (delUrl != QLatin1String("https://vgy.me/delete/del456"))
        fails << QStringLiteral("deletionUrlPath extract failed: ") + delUrl;

    bool hasVgy = false;
    for (const QJsonValue &v : m_uploads->destinationsJson()) {
        if (v.toObject().value(QStringLiteral("name")).toString() == QLatin1String("vgy.me")) {
            hasVgy = true;
            break;
        }
    }
    if (!hasVgy)
        fails << QStringLiteral("vgy.me builtin destination missing");

    // The guard: a vgy.me destination with no user key must fail before any
    // request goes out, naming the fix.
    const QString scratch = QStringLiteral("unisic-smoke-vgy");
    m_uploads->saveDestination(QVariantMap{
        {QStringLiteral("name"), scratch},
        {QStringLiteral("type"), QStringLiteral("http")},
        {QStringLiteral("requestUrl"), QStringLiteral("https://vgy.me/upload")},
        {QStringLiteral("fileFormName"), QStringLiteral("file")},
        {QStringLiteral("urlPath"), QStringLiteral("$json:image$")},
    });
    QString guardError;
    bool guardCalled = false;
    m_uploads->uploadDataTo({scratch}, QByteArray("not a real upload"),
                            QStringLiteral("smoke.png"), QStringLiteral("image/png"),
                            [&](const QString &, const QString &, const QString &err) {
        guardCalled = true;
        guardError = err;
    });
    m_uploads->removeDestination(scratch);
    if (!guardCalled)
        fails << QStringLiteral("no user key: upload was attempted, not refused");
    // Every translation of both refusals names vgy.me (checked in all seven
    // i18n/*.ts), so this holds in any UI language. A per-language word list
    // missed one (Russian) and failed the check on a correct message.
    else if (!guardError.contains(QStringLiteral("vgy.me")))
        fails << QStringLiteral("unhelpful error on missing user key: ") + guardError.left(80);

    bool testCalled = false;
    QString testErr;
    m_uploads->testDestination(QVariantMap{
        {QStringLiteral("name"), scratch},
        {QStringLiteral("requestUrl"), QStringLiteral("https://vgy.me/upload")},
    }, [&](bool ok, const QString &, const QString &err) {
        testCalled = true;
        if (ok)
            fails << QStringLiteral("testDestination succeeded without user key");
        testErr = err;
    });
    if (!testCalled)
        fails << QStringLiteral("testDestination was not called synchronously for missing user key");
    else if (!testErr.contains(QStringLiteral("vgy.me")))
        fails << QStringLiteral("unhelpful test error on missing user key: ") + testErr.left(80);

    return fails.isEmpty()
        ? QStringLiteral("PASS (host match, user key extraction, response parsing, missing key guard, builtin present)")
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}

#if 0 // GitHub Pages: parked, see docs/dev/architecture.md
QString AppContext::gitHubPagesCheck()
{
    QStringList fails;
    UploadManager::GitHubSetup in;
    in.repo = QStringLiteral("https://github.com/Octo-Cat/cdn.git");
    in.branch = QStringLiteral("gh-pages");
    in.folder = QStringLiteral("/img/");
    in.token = QStringLiteral("github_pat_smoke");
    in.publicUrl = QStringLiteral("https://cdn.example.com/");
    const QJsonObject dest = UploadManager::gitHubDestination(in);
    if (!UploadManager::isGitHub(dest))
        fails << QStringLiteral("composed destination not recognised as GitHub");
    if (dest.value(QStringLiteral("requestUrl")).toString()
        != QLatin1String("https://api.github.com/repos/Octo-Cat/cdn/contents/img/%file%"))
        fails << QStringLiteral("requestUrl: ") + dest.value(QStringLiteral("requestUrl")).toString();
    if (!UploadManager::gitHubReady(dest))
        fails << QStringLiteral("complete setup reads as not ready");
    const UploadManager::GitHubSetup out = UploadManager::gitHubSetup(dest);
    if (out.repo != QLatin1String("Octo-Cat/cdn") || out.branch != QLatin1String("gh-pages")
        || out.folder != QLatin1String("img") || out.token != in.token
        || out.publicUrl != QLatin1String("https://cdn.example.com"))
        fails << QStringLiteral("round trip lost a field: %1 %2 %3 %4")
                     .arg(out.repo, out.branch, out.folder, out.publicUrl);
    // The body is JSON the API parses: the tokens sit inside string values.
    const QJsonObject data = QJsonDocument::fromJson(
        dest.value(QStringLiteral("data")).toString().toUtf8()).object();
    if (data.value(QStringLiteral("content")).toString() != QLatin1String("$base64$")
        || data.value(QStringLiteral("branch")).toString() != QLatin1String("gh-pages"))
        fails << QStringLiteral("JSON body: ") + dest.value(QStringLiteral("data")).toString();
    const QByteArray response(R"({"content":{"name":"shot.png","path":"img/shot.png","html_url":"https://github.com/Octo-Cat/cdn/blob/gh-pages/img/shot.png"},"commit":{"sha":"abc"}})");
    const QString url = UploadManager::extractUrl(dest, QStringLiteral("urlPath"), response);
    if (url != QLatin1String("https://cdn.example.com/shot.png"))
        fails << QStringLiteral("link: ") + url;
    if (UploadManager::extractUrl(dest, QStringLiteral("deletionUrlPath"), response)
        != QLatin1String("https://github.com/Octo-Cat/cdn/blob/gh-pages/img/shot.png"))
        fails << QStringLiteral("deletion link is not the file's GitHub page");
    // Default addresses: a project site under /name, the user site at the root.
    if (UploadManager::gitHubPagesUrl(QStringLiteral("Octo-Cat/cdn"), QStringLiteral("img"))
        != QLatin1String("https://octo-cat.github.io/cdn/img"))
        fails << QStringLiteral("project site address");
    if (UploadManager::gitHubPagesUrl(QStringLiteral("octocat/octocat.github.io"), {})
        != QLatin1String("https://octocat.github.io"))
        fails << QStringLiteral("user site address");
    UploadManager::GitHubSetup bare;
    bare.repo = QStringLiteral("octocat/cdn");
    bare.token = QStringLiteral("x");
    const UploadManager::GitHubSetup back = UploadManager::gitHubSetup(UploadManager::gitHubDestination(bare));
    if (back.branch != QLatin1String("main") || !back.publicUrl.isEmpty())
        fails << QStringLiteral("defaults: branch %1, public URL %2").arg(back.branch, back.publicUrl);

    bool hasBuiltin = false;
    for (const QJsonValue &v : m_uploads->destinationsJson()) {
        if (v.toObject().value(QStringLiteral("name")).toString() == QLatin1String("GitHub Pages")) {
            hasBuiltin = true;
            break;
        }
    }
    if (!hasBuiltin)
        fails << QStringLiteral("GitHub Pages builtin destination missing");

    // The guard: the preset as shipped must fail before any request goes out,
    // naming the fix, and must stay out of the chain.
    const QString scratch = QStringLiteral("unisic-smoke-github");
    QJsonObject preset = UploadManager::gitHubDestination({});
    preset.insert(QStringLiteral("name"), scratch);
    m_uploads->saveDestination(preset.toVariantMap());
    if (m_uploads->uploadChainFor(QStringLiteral("catbox.moe")).contains(scratch))
        fails << QStringLiteral("unconfigured GitHub Pages offered as a fallback");
    QString guardError;
    bool guardCalled = false;
    m_uploads->uploadDataTo({scratch}, QByteArray("not a real upload"),
                            QStringLiteral("smoke.png"), QStringLiteral("image/png"),
                            [&](const QString &, const QString &, const QString &err) {
        guardCalled = true;
        guardError = err;
    });
    m_uploads->removeDestination(scratch);
    const auto namesToken = [](const QString &s) {
        return s.contains(QStringLiteral("token"), Qt::CaseInsensitive)
               || s.contains(QStringLiteral("токен"), Qt::CaseInsensitive);
    };
    if (!guardCalled)
        fails << QStringLiteral("no token: upload was attempted, not refused");
    else if (!namesToken(guardError))
        fails << QStringLiteral("unhelpful error on missing token: ") + guardError.left(80);

    bool testCalled = false;
    QString testErr;
    m_uploads->testDestination(preset.toVariantMap(), [&](bool ok, const QString &, const QString &err) {
        testCalled = true;
        if (ok)
            fails << QStringLiteral("testDestination succeeded without a token");
        testErr = err;
    });
    if (!testCalled)
        fails << QStringLiteral("testDestination was not called synchronously for a missing token");
    else if (!namesToken(testErr))
        fails << QStringLiteral("unhelpful test error on missing token: ") + testErr.left(80);

    return fails.isEmpty()
        ? QStringLiteral("PASS (compose + read back, link from the response, default addresses, missing token guard, builtin present)")
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}
#endif

QString AppContext::uploadChainCheck()
{
    QStringList fails;
    const QStringList order{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")};
    if (UploadManager::uploadChain(QStringLiteral("b"), order, order, true)
        != QStringList{QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("c")})
        fails << QStringLiteral("per-hotkey server first, then the list");
    if (UploadManager::uploadChain(QStringLiteral("gone"), order, {QStringLiteral("c")}, true)
        != QStringList{QStringLiteral("a"), QStringLiteral("c")})
        fails << QStringLiteral("unknown hotkey server or a server that needs setup");
    if (UploadManager::uploadChain({}, order, order, false) != QStringList{QStringLiteral("a")})
        fails << QStringLiteral("chain switched off");
    if (!UploadManager::uploadChain({}, {}, {}, true).isEmpty())
        fails << QStringLiteral("no servers");

    // A real chain over two scratch servers that refuse before any request
    // (Imgur with no Client-ID, vgy.me with no key): nothing leaves the
    // machine, and the user's own list and active server are not touched.
    const QString first = QStringLiteral("unisic-smoke-chain-imgur");
    const QString second = QStringLiteral("unisic-smoke-chain-vgy");
    m_uploads->saveDestination(QVariantMap{
        {QStringLiteral("name"), first},
        {QStringLiteral("requestUrl"), QStringLiteral("https://api.imgur.com/3/image")},
    });
    m_uploads->saveDestination(QVariantMap{
        {QStringLiteral("name"), second},
        {QStringLiteral("requestUrl"), QStringLiteral("https://vgy.me/upload")},
    });

    const bool busyBefore = m_uploads->busy(); // a real upload may be in flight
    bool called = false;
    QString chainErr;
    m_uploads->uploadDataTo({first, second}, QByteArray("not a real upload"),
                            QStringLiteral("smoke.png"), QStringLiteral("image/png"),
                            [&](const QString &, const QString &, const QString &err) {
        called = true;
        chainErr = err;
    });
    const bool busyAfter = m_uploads->busy();
    bool pickCalled = false;
    QString pickErr;
    m_uploads->uploadDataTo({first}, QByteArray("not a real upload"), QStringLiteral("smoke.png"),
                            QStringLiteral("image/png"),
                            [&](const QString &, const QString &, const QString &err) {
        pickCalled = true;
        pickErr = err;
    });

    m_uploads->removeDestination(first);
    m_uploads->removeDestination(second);

    const int at1 = chainErr.indexOf(first + QLatin1Char(':'));
    const int at2 = chainErr.indexOf(second + QLatin1Char(':'));
    if (!called)
        fails << QStringLiteral("chain never answered");
    else if (at1 < 0 || at2 < at1)
        fails << QStringLiteral("chain did not try both servers in order: ") + chainErr.left(80);
    if (busyAfter && !busyBefore)
        fails << QStringLiteral("busy stuck after the chain");
    if (!pickCalled || pickErr.isEmpty() || pickErr.contains(second))
        fails << QStringLiteral("hand-picked server fell through to the chain");

    return fails.isEmpty() ? QStringLiteral("PASS (order, chain off, fall-through, hand-pick stays put)")
                           : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral(", ")));
}

QString AppContext::curlDestinationCheck() const
{
    QStringList fails;
    auto target = [&](const QString &url, const QString &name, const QString &want) {
        const QString got = UploadManager::curlTargetUrl(url, name);
        if (got != want)
            fails << QStringLiteral("target '%1' + '%2' -> %3 (want %4)").arg(url, name, got, want);
    };
    // No token: the name is appended, with or without the trailing slash, which
    // is every FTP/SFTP destination written before the token existed.
    target(QStringLiteral("sftp://host/dir"), QStringLiteral("a b.png"),
           QStringLiteral("sftp://host/dir/a%20b.png"));
    target(QStringLiteral("sftp://host/dir/"), QStringLiteral("a b.png"),
           QStringLiteral("sftp://host/dir/a%20b.png"));
    // Token: the name lands where it was put, and the query survives it.
    target(QStringLiteral("https://host/up/%file%?to=inbox"), QStringLiteral("a b.png"),
           QStringLiteral("https://host/up/a%20b.png?to=inbox"));
    // A name can never climb out of the target directory, in either form.
    target(QStringLiteral("https://host/up/%file%"), QStringLiteral("../../etc/x.png"),
           QStringLiteral("https://host/up/.._.._etc_x.png"));
    target(QStringLiteral("sftp://host/dir/"), QStringLiteral("../../etc/x.png"),
           QStringLiteral("sftp://host/dir/.._.._etc_x.png"));

    // curl's stdout, resolved the same way an http response is.
    const QJsonObject dest{{QStringLiteral("urlPath"),
                            QStringLiteral("https://host/$json:data.id$")}};
    const QString url = UploadManager::extractUrl(dest, QStringLiteral("urlPath"),
                                                  QByteArray(R"({"data":{"id":"abc123"}})"));
    if (url != QStringLiteral("https://host/abc123"))
        fails << QStringLiteral("response '%1' (want https://host/abc123)").arg(url);

    return fails.isEmpty()
        ? QStringLiteral("PASS (%file% token, append fallback, name cannot escape, response parsed)")
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}

void AppContext::devTestCurlDestination()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: curl destination: %1").arg(curlDestinationCheck()));
}

QString AppContext::templateVarsCheck() const
{
    QStringList fails;
    // A chip is a promise: click it and the server gets your file name, not the
    // six characters "%file%". So every token the editor offers is put through
    // the code that has to consume it, and the answer has to differ from the
    // token. Advertising one the sender leaves alone would be worse than no
    // chip, because it looks like it worked right up until the upload lands.
    auto check = [&](const QString &field, const QString &type,
                     const std::function<QString(const QString &)> &substitute) {
        const QVariantMap help = m_uploads->templateHelp(field, type);
        const QVariantList vars = help.value(QStringLiteral("vars")).toList();
        const QString pattern = help.value(QStringLiteral("pattern")).toString();
        if (vars.isEmpty())
            return; // legitimately token-free (the http request URL)
        const QRegularExpression re(pattern);
        if (!re.isValid()) {
            fails << QStringLiteral("%1/%2: pattern does not compile").arg(field, type);
            return;
        }
        for (const QVariant &v : vars) {
            const QString token = v.toMap().value(QStringLiteral("token")).toString();
            // The pills are painted from `pattern`, so a token the chip inserts
            // and the pattern does not match would go in and then refuse to be
            // drawn as a variable. Filled in first: a chip with caretBack > 0
            // types a token the user still has to finish ($json:$ needs its
            // path), and an unfinished one is MEANT to stay unpilled, since it
            // is not yet something extractUrl resolves.
            const int caretBack = v.toMap().value(QStringLiteral("caretBack")).toInt();
            QString filled = token;
            if (caretBack > 0)
                filled.insert(filled.size() - caretBack, QLatin1Char('x'));
            const QRegularExpressionMatch m = re.match(filled);
            if (!m.hasMatch() || m.captured(0) != filled)
                fails << QStringLiteral("%1/%2: pattern misses %3").arg(field, type, filled);
            const QString got = substitute(filled);
            if (got.contains(filled))
                fails << QStringLiteral("%1/%2: %3 not substituted").arg(field, type, filled);
        }
    };

    check(QStringLiteral("requestUrl"), QStringLiteral("curl"), [](const QString &token) {
        return UploadManager::curlTargetUrl(QStringLiteral("https://host/up/") + token,
                                            QStringLiteral("shot.png"));
    });
    check(QStringLiteral("requestUrl"), QStringLiteral("http"), [](const QString &token) {
        return UploadManager::requestUrlWithFileName(QStringLiteral("https://host/up/") + token,
                                                     QStringLiteral("shot.png"));
    });
    // And the http URL must still be sent as typed when the token is NOT there:
    // appending the name (curl's rule for FTP folders) would post every capture
    // to a path the API does not have.
    if (UploadManager::requestUrlWithFileName(QStringLiteral("https://api.host/v1/upload"),
                                              QStringLiteral("shot.png"))
        != QLatin1String("https://api.host/v1/upload"))
        fails << QStringLiteral("requestUrl/http: a URL without the token was rewritten");
    // The answer is shaped so that the filled-in "x" resolves as a JSON key and
    // as a pattern alike; extractToken() hands back an unrecognised token
    // unchanged, which is exactly the drift this is looking for.
    check(QStringLiteral("urlPath"), QStringLiteral("http"), [](const QString &token) {
        const QJsonObject dest{{QStringLiteral("urlPath"), token}};
        return UploadManager::extractUrl(dest, QStringLiteral("urlPath"),
                                         QByteArray(R"({"x":"https://host/shot.png"})"));
    });
    // The JSON body's three tokens are substituted inside sendHttp(), which needs
    // a network stack, so they are checked against the one destination the whole
    // path is driven from instead: what matters is that the editor and the sender
    // agree on the spelling.
    const QVariantList bodyVars = m_uploads->templateHelp(QStringLiteral("data"),
                                                          QStringLiteral("http"))
                                      .value(QStringLiteral("vars")).toList();
    QStringList bodyTokens;
    for (const QVariant &v : bodyVars)
        bodyTokens << v.toMap().value(QStringLiteral("token")).toString();
    bodyTokens.sort();
    const QStringList wantBody{QStringLiteral("$base64$"), QStringLiteral("$filename$"),
                               QStringLiteral("$mime$")};
    if (bodyTokens != wantBody)
        fails << QStringLiteral("data: offers %1 (sendHttp substitutes %2)")
                     .arg(bodyTokens.join(QLatin1Char(',')), wantBody.join(QLatin1Char(',')));

    // Same promise on the other field that takes variables: the filename
    // template. An unexpanded token here does not fail an upload, it names the
    // file "Unisic_%date%" and every capture after it collides on that name.
    const QVariantMap fileHelp = FilenameTemplate::help();
    const QRegularExpression fileRe(fileHelp.value(QStringLiteral("pattern")).toString());
    if (!fileRe.isValid())
        fails << QStringLiteral("filename: pattern does not compile");
    const QDateTime when = QDateTime::fromSecsSinceEpoch(1754236417);
    const QVariantList fileVars = fileHelp.value(QStringLiteral("vars")).toList();
    if (fileVars.isEmpty())
        fails << QStringLiteral("filename: offers no variables at all");
    for (const QVariant &v : fileVars) {
        const QString token = v.toMap().value(QStringLiteral("token")).toString();
        const QRegularExpressionMatch m = fileRe.match(token);
        if (!m.hasMatch() || m.captured(0) != token)
            fails << QStringLiteral("filename: pattern misses %1").arg(token);
        // Wrapped in a name expand() cannot strip, so an empty expansion still
        // leaves something to compare - and %i% legitimately expands to "0".
        if (FilenameTemplate::expand(QStringLiteral("shot_") + token, 7, when).contains(token))
            fails << QStringLiteral("filename: %1 not substituted").arg(token);
    }

    return fails.isEmpty()
        ? QStringLiteral("PASS (every offered variable is one the sender resolves)")
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}

void AppContext::devTestTemplateVars()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: template variables: %1").arg(templateVarsCheck()));
}

QString AppContext::staticGifCheck() const
{
    QStringList fails;
    // The name has to be able to say gif at all, or the format setting can
    // never reach saveImageTo's encoder pick.
    if (FilenameTemplate::extensionFor(QStringLiteral("gif")) != QLatin1String("gif"))
        fails << QStringLiteral("extensionFor(gif) is not gif");

    if (!ffmpegAvailable())
        return QStringLiteral("SKIP (no ffmpeg: GIF saves fall back to PNG with a toast)");

    // A real encode of a tiny image, checked down to the bytes: GIF89a in the
    // header is what a file manager, a browser and every upload target read to
    // decide what this file is.
    QImage src(64, 48, QImage::Format_ARGB32_Premultiplied);
    src.fill(Qt::transparent);
    QPainter p(&src);
    p.fillRect(0, 0, 32, 48, QColor(0xC8, 0xAC, 0xD6));
    p.fillRect(32, 0, 32, 48, QColor(0x17, 0x15, 0x3B));
    p.end();
    const QByteArray gif = FfmpegUtil::encodeStillGif(src, 90);
    if (gif.isEmpty())
        return QStringLiteral("FAIL (ffmpeg is present but the encode produced nothing)");
    if (!gif.startsWith("GIF89a") && !gif.startsWith("GIF87a"))
        fails << QStringLiteral("no GIF header (first bytes: %1)")
                     .arg(QString::fromLatin1(gif.left(6).toHex()));
    // And it has to come back as ONE frame the image editor can open, not as
    // something the trim window would claim.
    QBuffer buf;
    buf.setData(gif);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf, "gif");
    if (reader.imageCount() != 1)
        fails << QStringLiteral("frame count is %1, not 1").arg(reader.imageCount());
    if (reader.size() != src.size())
        fails << QStringLiteral("size came back %1x%2")
                     .arg(reader.size().width()).arg(reader.size().height());

    return fails.isEmpty()
        ? QStringLiteral("PASS (%1 bytes, GIF89a, one frame, %2x%3)")
              .arg(gif.size()).arg(src.width()).arg(src.height())
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}

void AppContext::devTestStaticGif()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: still GIF: %1").arg(staticGifCheck()));
}

QString AppContext::imageConvertCheck() const
{
    QStringList fails;

    // Every conversion in the app - incoming files, the over-size rule, the
    // history entries, the upload format - ends in this one call, so the check
    // is on the bytes it produces, not on the callers. Magic numbers, because
    // that is what the receiving end reads: a name is not evidence.
    QImage opaque(32, 24, QImage::Format_ARGB32_Premultiplied);
    opaque.fill(QColor(0x43, 0x3D, 0x8B));
    struct { const char *fmt; const char *magic; int at; } kinds[] = {
        { "png",  "\x89PNG", 0 },
        { "jpg",  "\xFF\xD8\xFF", 0 },
        { "webp", "WEBP", 8 }, // RIFF<4-byte size>WEBP
    };
    for (const auto &k : kinds) {
        const ImageEncode::Result r =
            ImageEncode::encode(opaque, QString::fromLatin1(k.fmt), 80);
        if (!r.ok()) {
            fails << QStringLiteral("%1 produced nothing").arg(QLatin1String(k.fmt));
            continue;
        }
        if (r.format != QLatin1String(k.fmt))
            fails << QStringLiteral("%1 came back as %2").arg(QLatin1String(k.fmt), r.format);
        if (!r.bytes.mid(k.at).startsWith(QByteArray(k.magic)))
            fails << QStringLiteral("%1 header is %2").arg(QLatin1String(k.fmt),
                        QString::fromLatin1(r.bytes.left(12).toHex()));
    }

    // The one substitution a user can actually be surprised by: JPEG has no
    // alpha channel, so a transparent capture must come back a PNG and SAY why,
    // rather than a .jpg with a black background where the transparency was.
    QImage alpha(16, 16, QImage::Format_ARGB32_Premultiplied);
    alpha.fill(Qt::transparent);
    const ImageEncode::Result a = ImageEncode::encode(alpha, QStringLiteral("jpg"), 80);
    if (a.format != QLatin1String("png") || a.fallbackReason != QLatin1String("alpha"))
        fails << QStringLiteral("transparent JPEG gave %1/%2, not png/alpha")
                     .arg(a.format, a.fallbackReason);
    if (ImageEncode::hasTransparency(opaque))
        fails << QStringLiteral("an opaque image reads as transparent");

    // Renaming is the other half of the same rule: whatever the encoder decided
    // has to reach the file name, or the extension lies about the bytes.
    if (FilenameTemplate::withExtension(QStringLiteral("shot.png"), QStringLiteral("webp"))
        != QLatin1String("shot.webp"))
        fails << QStringLiteral("withExtension did not replace the extension");
    if (FilenameTemplate::withExtension(QStringLiteral("shot"), QStringLiteral("gif"))
        != QLatin1String("shot.gif"))
        fails << QStringLiteral("withExtension did not add a missing extension");
    if (FilenameTemplate::withExtension(QStringLiteral("2026-01-30_12.30.11"),
                                        QStringLiteral("png"))
        != QLatin1String("2026-01-30_12.30.png"))
        fails << QStringLiteral("withExtension took the wrong dot");
    // An upload names its file after the encode, from the mime that came back.
    if (FilenameTemplate::extensionForMime(QStringLiteral("image/jpeg")) != QLatin1String("jpg")
        || FilenameTemplate::extensionForMime(QStringLiteral("image/webp")) != QLatin1String("webp")
        || FilenameTemplate::extensionForMime(QString()) != QLatin1String("png"))
        fails << QStringLiteral("extensionForMime does not map the encoder's answer");

    // Settings side: what the upload path will actually do right now.
    const QString up = uploadImageFormat();
    const QString upSays = up.isEmpty() ? QStringLiteral("as saved") : up;
    const QString large = m_settings->autoConvertLarge()
        ? QStringLiteral("over %1 MB to %2").arg(m_settings->autoConvertOverMb())
              .arg(FilenameTemplate::extensionFor(m_settings->autoConvertFormat()))
        : QStringLiteral("off");

    return fails.isEmpty()
        ? QStringLiteral("PASS (upload %1, incoming %2, size rule %3)")
              .arg(upSays,
                   m_settings->convertIncoming() ? QStringLiteral("converted")
                                                 : QStringLiteral("kept"),
                   large)
        : QStringLiteral("FAIL (%1)").arg(fails.join(QStringLiteral("; ")));
}

void AppContext::devTestImageConvert()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: image conversion: %1").arg(imageConvertCheck()));
}

void AppContext::devTestHistoryFilter()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: history search + filters: %1").arg(historyFilterCheck()));
}

void AppContext::devTestCaptureStats()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: screenshot statistics: %1").arg(captureStatsCheck()));
}

void AppContext::devTestImgurSetup()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: Imgur Client-ID guard: %1").arg(imgurSetupCheck()));
}

void AppContext::devTestVgyMe()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: vgy.me support: %1").arg(vgyMeCheck()));
}

#if 0 // GitHub Pages: parked, see docs/dev/architecture.md
void AppContext::devTestGitHubPages()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: GitHub Pages support: %1").arg(gitHubPagesCheck()));
}
#endif

void AppContext::devTestUploadChain()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: Failure Chain: %1").arg(uploadChainCheck()));
}

void AppContext::devTestSettingsRoundTrip()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: settings round-trip: %1").arg(settingsRoundTripCheck()));
}

QString AppContext::installChannelCheck() const
{
    const QString kind = m_updater->installKind();
    const bool external = m_updater->updatesManagedExternally();
    const bool selfUpdate = m_updater->canSelfUpdate();
    const bool viaScript = m_updater->canInstallViaScript();

    // Exactly one of the three has to be true for a shipped install, and an
    // externally managed channel must offer NEITHER button: "Install now" runs
    // install.sh, which on an AUR box would pacman -U the GitHub package over
    // the helper's and register the OBS repo on top.
    QString verdict = QStringLiteral("PASS");
    if (external && (selfUpdate || viaScript))
        verdict = QStringLiteral("FAIL (externally managed but still offers an install button)");
    else if (QLatin1String(UNISIC_BUILD) == QLatin1String("dev"))
        verdict = QStringLiteral("SKIP (dev build: every update path is off by design)");
    else if (!external && !selfUpdate && !viaScript)
        verdict = QStringLiteral("FAIL (no update path at all)");

    return QStringLiteral("%1 - channel '%2'%3, self-update %4, install-via-script %5")
        .arg(verdict,
             kind,
             external ? QStringLiteral(" (owns updates)") : QString(),
             selfUpdate ? QStringLiteral("yes") : QStringLiteral("no"),
             viaScript ? QStringLiteral("yes") : QStringLiteral("no"));
}

void AppContext::devTestInstallChannel()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: install channel: %1").arg(installChannelCheck()));
}

void AppContext::devTestUpload()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: uploading a test image to '%1'…").arg(m_settings->activeDestination()));
    uploadImage(devTestImage(), [this](const QString &url, const QString &err) {
        if (err.isEmpty())
            showToast(tr("Dev: upload OK: %1").arg(url));
        else
            showToast(tr("Dev: upload failed: %1").arg(err), true);
    });
}

void AppContext::destinationTestCheck(std::function<void(const QString &)> done)
{
    // The server editor's "Test upload" button: it hands UploadManager the
    // UNSAVED form state, which then pushes a generated PNG through the very
    // same http/curl path a real capture takes. Two promises can rot silently
    // here, so both are asserted: (a) an unusable form is refused before any
    // request goes out, and (b) a test never persists anything.
    //
    // Phase one is that guard. Its verdict arrives on the check's own callback
    // channel (the overload, never the shared testFinished signal - see
    // UploadManager.h) and the transport phase is chained off it, never read
    // off the stack right after the call. testDestination() does answer
    // synchronously for an empty form today, but a check that quietly depends
    // on that starts lying the day the guard grows any asynchronous branch (a
    // reachability probe, a name lookup), and it would lie by reporting PASS.
    const int destsBefore = m_uploads->destinationsJson().size();

    auto guarded = std::make_shared<bool>(false);
    QPointer<AppContext> self(this);
    m_uploads->testDestination(QVariantMap{}, // no requestUrl: nothing may leave the app
                               [self, guarded, destsBefore, done]
                               (bool ok, const QString &, const QString &err) {
        if (!self || *guarded)
            return;
        *guarded = true;
        self->destinationTestTransport((!ok && !err.isEmpty())
                                           ? QStringLiteral("PASS")
                                           : QStringLiteral("FAIL (an empty form was not refused)"),
                                       destsBefore, done);
    });
    // No answer at all is a failure of the guard, not of the transport: report
    // it and still run the transport half, which is the more interesting one.
    QTimer::singleShot(5000, this, [this, guarded, destsBefore, done] {
        if (*guarded)
            return;
        *guarded = true;
        destinationTestTransport(QStringLiteral("FAIL (no answer)"), destsBefore, done);
    });
}

void AppContext::devTestDestinationTest()
{
    if (!devBuild())
        return;
    destinationTestCheck([this](const QString &result) {
        // contains(), not the startsWith() the other dev buttons use: this
        // check reports three verdicts in one line ("guard …, transport …,
        // no side effects …"), so a failure can sit anywhere in it.
        showToast(tr("Dev: server test upload: %1").arg(result),
                  result.contains(QLatin1String("FAIL")));
    });
}

void AppContext::s3SigningCheck(std::function<void(const QString &)> done)
{
    // The signing itself is curl's; what can rot is our half (the config lines
    // fed to it) and the curl on this machine knowing --aws-sigv4 at all.
    auto *server = new QTcpServer(this);
    if (!server->listen(QHostAddress::LocalHost)) {
        delete server;
        done(QStringLiteral("FAIL (no local port)"));
        return;
    }
    auto request = std::make_shared<QByteArray>();
    connect(server, &QTcpServer::newConnection, server, [server, request] {
        QTcpSocket *sock = server->nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead, sock, [sock, request] {
            *request += sock->readAll().left(64 * 1024 - request->size());
            const qsizetype end = request->indexOf("\r\n\r\n");
            if (end < 0)
                return;
            static const QRegularExpression lengthRe(QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
            const qsizetype body = lengthRe.match(QString::fromLatin1(request->left(end)))
                                           .captured(1).toLongLong();
            if (request->size() < end + 4 + body && request->size() < 64 * 1024)
                return;
            sock->write("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock->disconnectFromHost();
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
    });

    const QString base = QStringLiteral("http://127.0.0.1:%1/bucket/").arg(server->serverPort());
    const QVariantMap dest{
        {QStringLiteral("type"), QStringLiteral("curl")},
        {QStringLiteral("requestUrl"), base + QStringLiteral("%file%")},
        {QStringLiteral("user"), QStringLiteral("AKUNISICSMOKE:smoke-secret")},
        {QStringLiteral("s3Region"), QStringLiteral("eu-central-1")},
    };
    auto finished = std::make_shared<bool>(false);
    const auto finish = [server, finished, done](const QString &verdict) {
        if (*finished)
            return;
        *finished = true;
        server->deleteLater();
        done(verdict);
    };
    m_uploads->testDestination(dest, [request, base, finish](bool ok, const QString &url, const QString &err) {
        if (!ok) {
            finish(QStringLiteral("FAIL (%1)").arg(err));
            return;
        }
        const QString head = QString::fromLatin1(request->left(request->indexOf("\r\n\r\n"))).toLower();
        QStringList missing;
        if (!head.contains(QLatin1String("authorization: aws4-hmac-sha256 credential=akunisicsmoke/"))
            || !head.contains(QLatin1String("/eu-central-1/s3/aws4_request")))
            missing << QStringLiteral("SigV4 Authorization");
        if (!head.contains(QLatin1String("\r\nx-amz-content-sha256:")))
            missing << QStringLiteral("x-amz-content-sha256");
        if (!head.contains(QLatin1String("\r\ncontent-type: image/png")))
            missing << QStringLiteral("Content-Type");
        if (request->contains("smoke-secret"))
            missing << QStringLiteral("secret sent in clear");
        if (url != base + QStringLiteral("unisic-test.png"))
            missing << QStringLiteral("link '%1'").arg(url);
        finish(missing.isEmpty()
                   ? QStringLiteral("PASS (signed for eu-central-1, link is the object address)")
                   : QStringLiteral("FAIL (%1)").arg(missing.join(QStringLiteral(", "))));
    });
    QTimer::singleShot(20000, server, [finish] { finish(QStringLiteral("FAIL (no answer in 20 s)")); });
}

void AppContext::devTestS3Signing()
{
    if (!devBuild())
        return;
    s3SigningCheck([this](const QString &result) {
        showToast(tr("Dev: S3 signing: %1").arg(result), !result.startsWith(QLatin1String("PASS")));
    });
}

QString AppContext::importDropCheck()
{
    // Everything the main window's DropArea can hand over, routed through the
    // one router (openPath) the file dialog and Ctrl+V also use. The drag
    // itself cannot be synthesized headlessly, so what is asserted is the part
    // that decides where a payload lands - and that nothing lands silently.
    QTemporaryDir dir;
    if (!dir.isValid())
        return QStringLiteral("FAIL (no scratch dir)");
    const QString png = dir.filePath(QStringLiteral("unisic-drop.png"));
    const QString png2 = dir.filePath(QStringLiteral("unisic-drop-2.png"));
    if (!devTestImage().save(png, "PNG") || !devTestImage().save(png2, "PNG"))
        return QStringLiteral("FAIL (couldn't write the fixture)");
    const QString txt = dir.filePath(QStringLiteral("unisic-drop.txt"));
    {
        QFile f(txt);
        if (!f.open(QIODevice::WriteOnly))
            return QStringLiteral("FAIL (couldn't write the fixture)");
        f.write("not an image\n");
    }
    // Every window this opens is real (it is the assertion), so collect and
    // close them again instead of leaving a stack of editors on the desktop.
    CheckWindowCollector collect(this);

    int before = m_editorWindows;
    openDroppedUrls({QUrl::fromLocalFile(png)});
    const bool imageOk = m_editorWindows > before;

    before = m_editorWindows;
    openDroppedUrls({QUrl(QStringLiteral("https://example.invalid/remote.png"))});
    const bool remoteRefused = m_editorWindows == before;

    before = m_editorWindows;
    openDroppedUrls({QUrl::fromLocalFile(txt)});
    const bool unsupportedRefused = m_editorWindows == before;

    before = m_editorWindows;
    openPath(dir.filePath(QStringLiteral("gone.png")));
    const bool missingRefused = m_editorWindows == before;

    // A whole FOLDER is a legal drop payload (drag one out of a file manager)
    // and gets its own answer, both through the drop router and through the
    // shared openPath() a paste lands in.
    before = m_editorWindows;
    openDroppedUrls({QUrl::fromLocalFile(dir.path())});
    openPath(dir.path());
    const bool folderRefused = m_editorWindows == before;

    // Multi-file drop: the first payload Unisic can open wins, the rest is
    // reported rather than dumped onto the desktop as extra windows. Both
    // shapes of "the rest" run, because they get different notes: one entry
    // that could never have opened (the text file), and one that could (the
    // second image).
    before = m_editorWindows;
    openDroppedUrls({QUrl::fromLocalFile(txt), QUrl::fromLocalFile(png)});
    openDroppedUrls({QUrl::fromLocalFile(png), QUrl::fromLocalFile(png2)});
    const bool multiOk = m_editorWindows == before + 2;

    // A drag out of a browser carries PIXELS, not a path.
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    devTestImage().save(&buf, "PNG");
    buf.close();
    before = m_editorWindows;
    const bool dataOk = openImageData(bytes) && m_editorWindows > before;
    const bool junkRefused = !openImageData(QByteArrayLiteral("definitely not a PNG"));

    if (!imageOk)
        return QStringLiteral("FAIL (a dropped image did not open the editor)");
    if (!remoteRefused)
        return QStringLiteral("FAIL (a remote url was not refused)");
    if (!unsupportedRefused)
        return QStringLiteral("FAIL (an unsupported file was not refused)");
    if (!missingRefused)
        return QStringLiteral("FAIL (a missing file was not refused)");
    if (!folderRefused)
        return QStringLiteral("FAIL (a dropped folder was not refused)");
    if (!multiOk)
        return QStringLiteral("FAIL (a multi-file drop opened the wrong number of windows)");
    if (!dataOk)
        return QStringLiteral("FAIL (dropped image data did not open the editor)");
    if (!junkRefused)
        return QStringLiteral("FAIL (junk bytes were accepted as an image)");
    return QStringLiteral("PASS (file, pixels, multi-drop; "
                          "remote/unsupported/missing/folder refused)");
}

void AppContext::devTestImportDrop()
{
    if (!devBuild())
        return;
    const QString result = importDropCheck();
    showToast(tr("Dev: drop import: %1").arg(result), result.startsWith(QLatin1String("FAIL")));
}

QString AppContext::clipboardImportCheck()
{
    // Ctrl+V in the main window. Both branches matter: pixels open a NEW
    // editor document (no overwrite path), a copied FILE goes through the same
    // router a drop uses.
    //
    // The payloads are handed straight to the paste ROUTER; the system
    // clipboard is never read and never written. Not touching it at all beats
    // the snapshot/restore the smoke run has to do for the steps that really
    // must copy (snapshotClipboardForSmoke): that one is best-effort by nature
    // - formats are served on demand by the source application, and on Plasma
    // putting the selection back adds another Klipper history entry. The only
    // line this check skips is clipboard()->mimeData() itself; everything that
    // DECIDES where a payload lands is below.
    QTemporaryDir dir;
    if (!dir.isValid())
        return QStringLiteral("FAIL (no scratch dir)");
    CheckWindowCollector collect(this);

    QMimeData pixels;
    pixels.setImageData(devTestImage());
    int before = m_editorWindows;
    pasteMimeData(&pixels);
    const bool imageOk = m_editorWindows > before;

    const QString png = dir.filePath(QStringLiteral("unisic-paste.png"));
    if (!devTestImage().save(png, "PNG"))
        return QStringLiteral("FAIL (couldn't write the fixture)");
    QMimeData copiedFile;
    copiedFile.setUrls({QUrl::fromLocalFile(png)});
    before = m_editorWindows;
    pasteMimeData(&copiedFile);
    const bool fileOk = m_editorWindows > before;

    // Copying SEVERAL files takes the same rule a multi-file drop does: the
    // first entry Unisic can open wins, not simply the first entry.
    const QString txt = dir.filePath(QStringLiteral("unisic-paste.txt"));
    {
        QFile f(txt);
        if (!f.open(QIODevice::WriteOnly))
            return QStringLiteral("FAIL (couldn't write the fixture)");
        f.write("not an image\n");
    }
    QMimeData copiedPair;
    copiedPair.setUrls({QUrl::fromLocalFile(txt), QUrl::fromLocalFile(png)});
    before = m_editorWindows;
    pasteMimeData(&copiedPair);
    const bool pairOk = m_editorWindows > before;

    // Plain text is not a capture: it must be refused out loud, not opened.
    QMimeData plainText;
    plainText.setText(QStringLiteral("Unisic paste import check"));
    before = m_editorWindows;
    pasteMimeData(&plainText);
    const bool textRefused = m_editorWindows == before;

    // An empty clipboard hands over no QMimeData at all: its own branch.
    before = m_editorWindows;
    pasteMimeData(nullptr);
    const bool emptyRefused = m_editorWindows == before;

    if (!imageOk)
        return QStringLiteral("FAIL (a clipboard image did not open the editor)");
    if (!fileOk)
        return QStringLiteral("FAIL (a copied file did not open the editor)");
    if (!pairOk)
        return QStringLiteral("FAIL (a multi-file paste skipped the openable file)");
    if (!textRefused)
        return QStringLiteral("FAIL (plain text was opened as a capture)");
    if (!emptyRefused)
        return QStringLiteral("FAIL (an empty clipboard opened something)");
    return QStringLiteral("PASS (image, copied file, multi-file copy; "
                          "plain text and an empty clipboard refused)");
}

void AppContext::devTestClipboardImport()
{
    if (!devBuild())
        return;
    const QString result = clipboardImportCheck();
    showToast(tr("Dev: paste import: %1").arg(result), result.startsWith(QLatin1String("FAIL")));
}

QString AppContext::recordPageModeCheck()
{
    // The Record page hosts Video and GIF behind one mode segment, and the page
    // Loader is destroyed on every navigation - so the chosen mode only
    // survives because it is a persisted setting, not page state.
    const int original = m_settings->recordPageMode();
    m_settings->setRecordPageMode(1);
    const bool gif = m_settings->recordPageMode() == 1;
    m_settings->setRecordPageMode(0);
    const bool video = m_settings->recordPageMode() == 0;
    m_settings->setRecordPageMode(original);
    const bool restored = m_settings->recordPageMode() == original;
    if (!gif || !video || !restored)
        return QStringLiteral("FAIL (the mode does not persist)");
    return QStringLiteral("PASS (mode round-trips; currently %1)")
        .arg(original == 1 ? QStringLiteral("GIF") : QStringLiteral("video"));
}

QString AppContext::trayMenuCheck()
{
    // Hide two entries plus Open and Quit: the two must leave the menu, the
    // locked pair must stay, and no separator may lead, trail or double up.
    // Signals blocked: the live tray must not be torn down and rebuilt twice for a probe.
    QMenu *menu = nullptr;
    {
        const QSignalBlocker quiet(m_settings);
        const QString original = m_settings->hiddenTrayItems();
        m_settings->setHiddenTrayItems(QStringLiteral("region,ocr,open,quit"));
        menu = buildTrayMenu();
        m_settings->setHiddenTrayItems(original);
    }

    // The monitor submenu fills as the menu opens: one entry per screen,
    // shown only when there is more than one.
    emit menu->aboutToShow();
    int monitorEntries = -1;
    bool monitorShown = false;
    for (QAction *a : menu->actions())
        if (a->text() == tr("Capture monitor") && a->menu()) {
            monitorEntries = int(a->menu()->actions().size());
            monitorShown = a->isVisible();
        }
    const qsizetype screenCount = QGuiApplication::screens().size();
    const bool monitorsOk = monitorEntries == screenCount && monitorShown == (screenCount > 1);

    QStringList texts;
    bool badSeparator = false;
    const QList<QAction *> actions = menu->actions();
    for (int i = 0; i < actions.size(); ++i) {
        if (actions[i]->isSeparator()) {
            if (i == 0 || i == actions.size() - 1 || actions[i - 1]->isSeparator())
                badSeparator = true;
        } else {
            texts.append(actions[i]->text());
        }
    }
    delete menu;

    // Every entry's glyph must exist in the bundle, or the menu and the
    // Settings list silently draw a blank where the icon belongs.
    QStringList noGlyph;
    for (const QVariant &v : trayMenuEntries()) {
        const QString icon = v.toMap().value(QStringLiteral("icon")).toString();
        if (!QFile::exists(QStringLiteral(":/resources/icons/sym/%1.svg").arg(icon)))
            noGlyph.append(icon);
    }

    const bool hidden = !texts.contains(tr("Capture region")) && !texts.contains(tr("OCR region…"));
    const bool kept = texts.contains(tr("Capture full screen"))
                      && texts.contains(tr("Open Unisic")) && texts.contains(tr("Quit"));
    if (!hidden || !kept || badSeparator || !noGlyph.isEmpty() || !monitorsOk)
        return QStringLiteral("FAIL (hidden gone=%1, others + Open/Quit kept=%2, stray separator=%3, no glyph: %4, "
                              "monitor submenu %5 entries for %6 screens, shown=%7)")
            .arg(hidden).arg(kept).arg(badSeparator).arg(noGlyph.join(QLatin1Char(' ')))
            .arg(monitorEntries).arg(screenCount).arg(monitorShown);
    return QStringLiteral("PASS (%1 entries listed with glyphs; hide list honoured, Open/Quit locked; "
                          "monitor submenu lists %2 screens)")
        .arg(trayMenuEntries().size()).arg(screenCount);
}

void AppContext::devTestTrayMenu()
{
    if (!devBuild())
        return;
    const QString result = trayMenuCheck();
    showToast(tr("Dev: tray menu: %1").arg(result), result.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestRecordPageMode()
{
    if (!devBuild())
        return;
    const QString result = recordPageModeCheck();
    showToast(tr("Dev: record page mode: %1").arg(result), result.startsWith(QLatin1String("FAIL")));
}

QString AppContext::altHotkeysCheck()
{
    // Round-trip a MULTI-binding through the real daemon on a scratch action:
    // push "F9, Meta+F9", read the active keys back, expect BOTH to be live
    // and the portable form to collapse to the same string; then release.
    // Exercises keysFor (multi-chord parse), the daemon's alternate-key list
    // and portableFromKeys — the plumbing the alternative-hotkeys UI rides on.
    if (!m_hotkeys->available())
        return QStringLiteral("SKIP (no KGlobalAccel)");
    const QString id = QStringLiteral("alt-hotkey-test");
    const QString name = tr("Alternate hotkey test");
    const QString wanted = QStringLiteral("F9, Meta+F9");
    QString result;
    if (!m_hotkeys->setShortcut(id, name, wanted)) {
        result = QStringLiteral("FAIL (daemon refused the multi-binding - keys taken?)");
    } else {
        bool ok = false;
        const QString actual = m_hotkeys->activeKeysPortable(id, &ok);
        if (!ok)
            result = QStringLiteral("FAIL (readback query failed)");
        else if (!GlobalHotkeys::sameBinding(actual, wanted))
            result = QStringLiteral("FAIL (round-trip returned '%1')").arg(actual);
        else
            result = QStringLiteral("PASS (both alternates live)");
    }
    m_hotkeys->releaseShortcut(id, name);
    // Fully remove the scratch action — unbinding alone (NoAutoloading) leaves a
    // phantom "Alternate hotkey test" row in the Shortcuts KCM forever.
    m_hotkeys->unregisterAction(id);
    return result;
}

void AppContext::devTestAltHotkeys()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: alternate hotkeys - %1").arg(altHotkeysCheck()));
}

void AppContext::devTestHotkeyBinds()
{
    if (!devBuild())
        return;
    if (!m_hotkeys->available()) {
        showToast(tr("Dev: KGlobalAccel not available (backend: %1)")
                      .arg(m_hotkeyBackend.isEmpty() ? tr("none") : m_hotkeyBackend));
        return;
    }
    int bad = 0;
    QStringList conflicts;
    const QStringList lines = hotkeyBindStatus(&bad, true, &conflicts);
    qInfo().noquote() << "[dev] hotkey binds:\n" + lines.join(QLatin1Char('\n'));
    if (!conflicts.isEmpty())
        showToast(tr("Hotkey taken by another app: %1. Pick a different key in "
                     "Settings → Hotkeys, or free it in System Settings → Shortcuts.")
                      .arg(conflicts.join(QStringLiteral("; "))), true);
    else if (bad == 0)
        showToast(tr("Hotkeys: all %1 bound in the daemon").arg(lines.size()));
    else
        showToast(tr("Hotkeys: %1 of %2 were unbound and have been re-asserted (details in the log)")
                      .arg(bad).arg(lines.size()), true);
}

// The cue steps play through a command-line player on Linux and through the
// OS's own player where it has one (NativeSound, winmm on Windows).
static bool soundPlayerPresent()
{
    return !NativeSound::playerName().isEmpty()
           || !QStandardPaths::findExecutable(QStringLiteral("pw-play")).isEmpty()
           || !QStandardPaths::findExecutable(QStringLiteral("paplay")).isEmpty()
           || !QStandardPaths::findExecutable(QStringLiteral("aplay")).isEmpty();
}

// Reads a ZIP export back from its central directory: "" when it holds
// exactly `names` (compared as UTF-8 bytes), else what is wrong. `utf8Flag`
// says whether every non-ASCII name carries general-purpose bit 11, which is
// what Windows Explorer decodes names by. Info-ZIP marks them with a Unicode
// Path extra field instead, so the flag is reported, not required.
static QString zipEntriesCheck(const QString &path, const QStringList &names, bool *utf8Flag)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("cannot read %1").arg(path);
    const QByteArray z = f.readAll();
    const auto u16 = [&z](qsizetype at) { return qFromLittleEndian<quint16>(z.constData() + at); };
    const auto u32 = [&z](qsizetype at) { return qFromLittleEndian<quint32>(z.constData() + at); };
    // The end record is the last 22 bytes, followed by a comment of up to 64 KiB.
    qsizetype eocd = -1;
    for (qsizetype at = z.size() - 22; at >= 0 && at >= z.size() - 22 - 0xffff; --at) {
        if (u32(at) == 0x06054b50u) {
            eocd = at;
            break;
        }
    }
    if (eocd < 0)
        return QStringLiteral("no end-of-central-directory record");
    const quint16 count = u16(eocd + 10);
    qsizetype at = u32(eocd + 16);
    QList<QByteArray> found;
    *utf8Flag = true;
    for (quint16 i = 0; i < count; ++i) {
        if (at < 0 || at + 46 > eocd || u32(at) != 0x02014b50u)
            return QStringLiteral("central directory entry %1 is damaged").arg(i);
        const quint16 flags = u16(at + 8);
        const quint16 nameLen = u16(at + 28);
        const qsizetype next = at + 46 + nameLen + u16(at + 30) + u16(at + 32);
        if (next > eocd)
            return QStringLiteral("central directory entry %1 is damaged").arg(i);
        const QByteArray name = z.mid(at + 46, nameLen);
        if (std::any_of(name.cbegin(), name.cend(), [](char c) { return uchar(c) >= 0x80; })
            && !(flags & 0x0800))
            *utf8Flag = false;
        found << name;
        at = next;
    }
    QList<QByteArray> want;
    for (const QString &n : names)
        want << n.toUtf8();
    std::sort(found.begin(), found.end());
    std::sort(want.begin(), want.end());
    if (found != want)
        return QStringLiteral("holds [%1], expected [%2]")
            .arg(QString::fromUtf8(found.join(", ")), QString::fromUtf8(want.join(", ")));
    return {};
}

// Dev/smoke: exercise the direct grabber (XShm on X11, DXGI/GDI on Windows) -
// construct it on the primary monitor, grab one frame and verify the
// tight-packed size. No ffmpeg, so it isolates the frame source. English
// status (like the other *Check()).
static QString x11RecordCheck()
{
    if (!X11ShmGrabber::isAvailable())
        return QStringLiteral("SKIP (not an X11 or Windows session)");
    QScreen *scr = QGuiApplication::primaryScreen();
    if (!scr)
        return QStringLiteral("FAIL (no screen)");
    const QRect rootRect = X11ShmGrabber::screenRect(scr);
    X11ShmGrabber grab;
    if (!grab.start(rootRect, 10, false))
        return QStringLiteral("FAIL (grabber start)");
    QByteArray frame;
    const qsizetype expected = qsizetype(rootRect.width()) * rootRect.height() * 4;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 1000 && !grab.latestFrame(frame))
        QThread::msleep(20);
    const QString fmt = grab.pixelFormat();
    grab.stop();
    if (frame.isEmpty())
        return QStringLiteral("FAIL (no frame in 1s)");
    if (frame.size() != expected)
        return QStringLiteral("FAIL (size %1 != %2)").arg(frame.size()).arg(expected);
    return QStringLiteral("PASS (%1x%2 %3)").arg(rootRect.width()).arg(rootRect.height()).arg(fmt);
}

// Both halves of the source picker, without starting a recording: the monitor
// list must have exactly one primary and exactly one "current", and every window
// entry must carry an id and a title (or the picker would show blank rows). The
// window half is SKIP on a desktop that cannot enumerate.
static QString recordTargetsCheck(const AppContext *app)
{
    if (!app)
        return QStringLiteral("FAIL (no app context)");
    const QVariantList screens = app->recordScreens();
    if (screens.isEmpty())
        return QStringLiteral("FAIL (no screens listed)");
    int primary = 0;
    int current = 0;
    QString firstName;
    for (const QVariant &value : screens) {
        const QVariantMap s = value.toMap();
        if (s.value(QStringLiteral("name")).toString().isEmpty())
            return QStringLiteral("FAIL (a screen has no name)");
        if (s.value(QStringLiteral("width")).toInt() <= 0
            || s.value(QStringLiteral("height")).toInt() <= 0)
            return QStringLiteral("FAIL (a screen has no size)");
        if (s.value(QStringLiteral("primary")).toBool()) {
            ++primary;
            firstName = s.value(QStringLiteral("name")).toString();
        }
        if (s.value(QStringLiteral("current")).toBool())
            ++current;
    }
    if (primary != 1)
        return QStringLiteral("FAIL (%1 primary screens)").arg(primary);
    if (current != 1)
        return QStringLiteral("FAIL (%1 current screens)").arg(current);

    const QVariantList windows = app->recordWindows();
    for (const QVariant &value : windows) {
        const QVariantMap w = value.toMap();
        if (w.value(QStringLiteral("id")).toString().isEmpty())
            return QStringLiteral("FAIL (a window has no id)");
        if (w.value(QStringLiteral("label")).toString().isEmpty())
            return QStringLiteral("FAIL (a window has no title)");
    }
    const QString active = app->recordWindowId();
    if (!active.isEmpty()) {
        bool found = false;
        for (const QVariant &value : windows)
            found = found || value.toMap().value(QStringLiteral("id")).toString() == active;
        if (!found)
            return QStringLiteral("FAIL (chosen window %1 is not in the list)").arg(active);
    }
    return QStringLiteral("PASS (%1 screen(s), primary %2; %3 window(s)%4)")
        .arg(screens.size())
        .arg(firstName)
        .arg(windows.size())
        .arg(active.isEmpty() ? QString() : QStringLiteral(", chosen %1").arg(active));
}

// Dev/smoke: grab ONE window through XComposite and check the frame is the
// window's frame size (title bar included). No ffmpeg, so it isolates the new
// frame source the same way x11RecordCheck() isolates the monitor one.
static QString x11WindowRecordCheck()
{
    if (!X11WindowGrabber::isAvailable())
        return QStringLiteral("SKIP (not an X11 session)");
    const QVector<X11WindowInfo> windows = X11WindowList::windows();
    if (windows.isEmpty())
        return QStringLiteral("SKIP (no recordable window on this desktop)");
    const X11WindowInfo pick = windows.first();
    QSize size;
    X11WindowGrabber grab;
    // Direct connection (no context object): formatReady arrives from the
    // capture thread, and by the time stop() has joined it, the write is done.
    QObject::connect(&grab, &IScreenGrabber::formatReady,
                     [&size](const QSize &s) { size = s; });
    if (!grab.start(pick.window, 10, false))
        return QStringLiteral("FAIL (grabber start)");
    QByteArray frame;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 1500 && !grab.latestFrame(frame))
        QThread::msleep(20);
    grab.stop();
    if (frame.isEmpty())
        return QStringLiteral("FAIL (no frame in 1.5s)");
    if (size != pick.frameGeometry.size())
        return QStringLiteral("FAIL (frame %1x%2, window frame %3x%4)")
            .arg(size.width()).arg(size.height())
            .arg(pick.frameGeometry.width()).arg(pick.frameGeometry.height());
    if (frame.size() != qsizetype(size.width()) * size.height() * 4)
        return QStringLiteral("FAIL (buffer %1 bytes for %2x%3)")
            .arg(frame.size()).arg(size.width()).arg(size.height());
    return QStringLiteral("PASS (%1, %2x%3 %4)")
        .arg(pick.title.isEmpty() ? QStringLiteral("untitled") : pick.title,
             QString::number(size.width()), QString::number(size.height()), grab.pixelFormat());
}

// Dev/smoke: prove XGrabKey works end-to-end without disturbing the live binds -
// grab an unlikely scratch combo through a throwaway backend (its destructor
// ungrabs). Reports the active hotkey backend too.
static QString x11HotkeysCheck(const QString &backend)
{
    if (!X11Hotkeys::isAvailable())
        return QStringLiteral("SKIP (not an X11 session)");
    X11Hotkeys probe;
    const QVector<X11Hotkeys::Shortcut> one{
        {QStringLiteral("dev-x11-probe"), QStringLiteral("Ctrl+Alt+Shift+F12")}};
    probe.bind(one); // conflict on the scratch combo is not our failure
    return backend == QLatin1String(UNISIC_HOTKEY_NATIVE_BACKEND)
               ? QStringLiteral("PASS (active backend)")
               : QStringLiteral("PASS (available; active backend: %1)")
                     .arg(backend.isEmpty() ? QStringLiteral("none") : backend);
}

// Dev/smoke: grab ONE window through Windows Graphics Capture and check both
// halves of the promise: the frame is the window's DWM frame size, and it is
// taller than the client area because the title bar is included. A temporary
// Notepad gives the check a real external window with a system title bar,
// without depending on whatever other applications are open.
static WindowsWindowInfo launchNotepadWindow()
{
    QString notepad = qEnvironmentVariable("SystemRoot");
    if (notepad.isEmpty())
        notepad = QStringLiteral("C:\\Windows");
    notepad += QStringLiteral("\\System32\\notepad.exe");
    if (!QFileInfo::exists(notepad))
        notepad = QStringLiteral("notepad.exe");
    QProcess::startDetached(notepad, {});
    for (int i = 0; i < 80; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(100);
        const QVector<WindowsWindowInfo> windows = WindowsWindowList::windows();
        for (const WindowsWindowInfo &info : windows) {
            if (info.application.compare(QLatin1String("notepad.exe"), Qt::CaseInsensitive) == 0
                && !info.title.isEmpty())
                return info;
        }
    }
    return {};
}

static QString windowsWindowRecordCheck()
{
    if (!WindowsWindowGrabber::isAvailable())
        return QStringLiteral("SKIP (not a Windows session, or no Windows Graphics Capture)");
    const WindowsWindowInfo info = launchNotepadWindow();
    if (info.window == 0)
        return QStringLiteral("FAIL (could not open Notepad)");

    WindowsWindowGrabber grabber;
    if (!grabber.start(info.window, 10, false)) {
        WindowsWindowList::closeWindow(info.window);
        return QStringLiteral("FAIL (grabber start)");
    }
    QByteArray frame;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 1500 && !grabber.latestFrame(frame))
        QThread::msleep(20);
    grabber.stop();
    const QSize frameGeometry = info.frameGeometry.size();
    const QSize clientSize = info.clientSize;
    WindowsWindowList::closeWindow(info.window);

    if (frame.isEmpty())
        return QStringLiteral("FAIL (no frame in 1.5s)");
    if (frameGeometry.width() < 2 || frameGeometry.height() < 2)
        return QStringLiteral("FAIL (empty frame geometry)");
    if (frame.size() != qsizetype(frameGeometry.width()) * frameGeometry.height() * 4)
        return QStringLiteral("FAIL (buffer %1 bytes for %2x%3)")
            .arg(frame.size()).arg(frameGeometry.width()).arg(frameGeometry.height());
    if (frameGeometry.height() <= clientSize.height())
        return QStringLiteral("FAIL (frame %1 px high, client %2 px: title bar missing)")
            .arg(frameGeometry.height()).arg(clientSize.height());
    return QStringLiteral("PASS (%1x%2, client %3x%4, title bar included)")
        .arg(frameGeometry.width()).arg(frameGeometry.height())
        .arg(clientSize.width()).arg(clientSize.height());
}

void AppContext::devTestX11Record()
{
    if (!devBuild())
        return;
    const QString r = x11RecordCheck();
    showToast(tr("Dev: X11 record grab: %1").arg(r), r.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestRecordTargets()
{
    if (!devBuild())
        return;
    const QString r = recordTargetsCheck(this);
    showToast(tr("Dev: record targets: %1").arg(r), r.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestX11WindowGrab()
{
    if (!devBuild())
        return;
    if (WindowsWindowGrabber::isAvailable()) {
        const QString r = windowsWindowRecordCheck();
        showToast(tr("Dev: Windows window grab: %1").arg(r), r.startsWith(QLatin1String("FAIL")));
        return;
    }
    const QString r = x11WindowRecordCheck();
    showToast(tr("Dev: X11 window grab: %1").arg(r), r.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestX11Hotkeys()
{
    if (!devBuild())
        return;
    const QString r = x11HotkeysCheck(m_hotkeyBackend);
    showToast(tr("Dev: native hotkeys: %1").arg(r), r.startsWith(QLatin1String("FAIL")));
}

// The whisper.cpp sample the prep round measured: 11 s of real speech, small
// enough that a base decode is about half a second. A dev build runs from the
// source tree, so the fixture is reachable without shipping it.
static QString asrSmokeFixture()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{
        appDir + QStringLiteral("/../external/whisper.cpp/samples/jfk.wav"),
        appDir + QStringLiteral("/../../external/whisper.cpp/samples/jfk.wav"),
        QStringLiteral("/src/external/whisper.cpp/samples/jfk.wav"),
    };
    for (const QString &path : candidates) {
        const QFileInfo fi(path);
        if (fi.exists() && fi.size() > 1000)
            return fi.absoluteFilePath();
    }
    return {};
}

// A synthetic recording for the transcription edge cases and the subtitle
// burn: a dark 160x120 clip plus one sine track per requested title. mpeg4 and
// aac are compiled into every ffmpeg, so the fixture never depends on the
// machine's H.264 encoders (one distro build has none), and whisper/ffmpeg see
// a normal MP4.
static QString makeAsrSmokeClip(const QString &dir, const QString &name,
                                const QStringList &trackTitles, int seconds,
                                const QString &size = QStringLiteral("320x240"))
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        return {};
    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("color=c=0x202020:s=%1:d=%2:r=10")
                         .arg(size).arg(seconds)};
    for (int i = 0; i < trackTitles.size(); ++i) {
        args << QStringLiteral("-f") << QStringLiteral("lavfi") << QStringLiteral("-i")
             << QStringLiteral("sine=frequency=%1:duration=%2:sample_rate=48000")
                    .arg(440 + 220 * i).arg(seconds);
    }
    args << QStringLiteral("-map") << QStringLiteral("0:v:0");
    for (int i = 0; i < trackTitles.size(); ++i)
        args << QStringLiteral("-map") << QStringLiteral("%1:a:0").arg(i + 1);
    args << QStringLiteral("-c:v") << QStringLiteral("mpeg4")
         << QStringLiteral("-q:v") << QStringLiteral("8")
         << QStringLiteral("-c:a") << QStringLiteral("aac")
         << QStringLiteral("-shortest");
    // Both tags, exactly like GifRecorder::finalAudioArgs: an MP4 keeps only
    // handler_name, Matroska keeps only title.
    for (int i = 0; i < trackTitles.size(); ++i)
        args << QStringLiteral("-metadata:s:a:%1").arg(i)
             << QStringLiteral("title=%1").arg(trackTitles.at(i))
             << QStringLiteral("-metadata:s:a:%1").arg(i)
             << QStringLiteral("handler_name=%1").arg(trackTitles.at(i));
    const QString path = dir + QLatin1Char('/') + name;
    args << path;
    QProcess process;
    process.start(ffmpeg, args);
    if (!process.waitForFinished(120000) || process.exitCode() != 0) {
        process.kill();
        return {};
    }
    return QFileInfo(path).size() > 0 ? path : QString();
}

// Poll the transcription controller until a predicate accepts its state (or
// the timeout passes); the callback gets the final state either way.
static void awaitTranscription(AppContext *app,
                               const std::function<bool(const QString &)> &settled,
                               int timeoutMs,
                               const std::function<void(const QString &)> &done)
{
    auto *timer = new QTimer(app);
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    timer->setInterval(100);
    QObject::connect(timer, &QTimer::timeout, app,
                     [timer, elapsed, app, settled, timeoutMs, done] {
        const QString state = app->transcription()->state();
        if (settled(state) || elapsed->elapsed() >= timeoutMs) {
            timer->stop();
            timer->deleteLater();
            done(state);
        }
    });
    timer->start();
}

// The pure half of the transcription feature: History's routing rule, the
// artifact names, the JSON round trip, the silence guard and the pinned model
// sizes. No model file, no runtime and no audio needed.
static QString transcriptionRulesCheck()
{
    QStringList issues;
    if (!TranscriptionController::canTranscribeKind(QStringLiteral("video")))
        issues << QStringLiteral("video refused");
    if (TranscriptionController::canTranscribeKind(QStringLiteral("gif")))
        issues << QStringLiteral("gif offered");
    if (TranscriptionController::canTranscribeKind(QStringLiteral("image")))
        issues << QStringLiteral("image offered");
    if (TranscriptionController::transcriptPath(QStringLiteral("/tmp/a b.mp4"))
        != QStringLiteral("/tmp/a b.transcript.json"))
        issues << QStringLiteral("transcript path");
    if (Transcript::artifactPath(QStringLiteral("/tmp/talk.webm"), QStringLiteral("srt"))
        != QStringLiteral("/tmp/talk.srt"))
        issues << QStringLiteral("srt path");

    Transcript::Document document;
    document.recordingPath = QStringLiteral("/tmp/talk.mp4");
    document.engine = QStringLiteral("whisper.cpp");
    document.model = QStringLiteral("base");
    document.language = QStringLiteral("en");
    document.created = QDateTime::currentDateTimeUtc();
    document.tracks = {{1, QStringLiteral("Microphone"), QStringLiteral("en")}};
    document.segments = {{0, 1000, QStringLiteral("hello"), QString()}};
    Transcript::Document parsed;
    QString parseError;
    if (!Transcript::fromJson(Transcript::toJson(document).toUtf8(), &parsed, &parseError)
        || parsed.segments.size() != 1 || parsed.segments[0].text != QStringLiteral("hello")
        || parsed.tracks.size() != 1)
        issues << QStringLiteral("json round trip");

    std::vector<float> silence(1000, 0.0f);
    if (!AudioLevel::isSilent(silence.data(), silence.size()))
        issues << QStringLiteral("silence not detected");

    const QVector<AudioTrack> all{{0, QStringLiteral("Mix"), QStringLiteral("aac"), 48000, 2, 1000},
                                  {1, QStringLiteral("Microphone"), QStringLiteral("aac"), 48000, 1, 1000}};
    const QVector<AudioTrack> stems = AudioTracks::transcribable(all);
    if (stems.size() != 1 || stems[0].title != QStringLiteral("Microphone"))
        issues << QStringLiteral("mix-vs-stems rule");

    if (WhisperModels::tierBytes(QStringLiteral("base")) != 147951465)
        issues << QStringLiteral("base pin");
    if (WhisperModels::tierBytes(QStringLiteral("small")) != 487601967)
        issues << QStringLiteral("small pin");
    return issues.isEmpty()
               ? QStringLiteral("PASS (routing, paths, JSON, silence, track rule, model pins)")
               : QStringLiteral("FAIL (%1)").arg(issues.join(QStringLiteral(", ")));
}

// The remote lane end to end, against a local HTTP server: ffmpeg detects and
// encodes a chunk, QNetworkAccessManager posts multipart, and the parser maps
// the verbose answer back to segments. No external service and no key.
static void remoteTranscriptionCheck(AppContext *app,
                                     const std::function<void(const QString &)> &done)
{
    const QString fixture = asrSmokeFixture();
    if (fixture.isEmpty()) {
        done(QStringLiteral("SKIP (whisper.cpp sample not found)"));
        return;
    }
    auto dir = std::make_shared<QTemporaryDir>();
    const QString wav = dir->filePath(QStringLiteral("remote-smoke.wav"));
    if (!dir->isValid() || !QFile::copy(fixture, wav)) {
        done(QStringLiteral("FAIL (could not stage the sample)"));
        return;
    }

    struct MockState {
        bool requestSeen = false;
        bool ok = false;
        QString detail;
    };
    auto state = std::make_shared<MockState>();
    auto *server = new QTcpServer(app);
    if (!server->listen(QHostAddress::LocalHost, 0)) {
        done(QStringLiteral("FAIL (could not start the mock server)"));
        return;
    }
    const quint16 port = server->serverPort();

    QObject::connect(server, &QTcpServer::newConnection, app, [server, state] {
        QTcpSocket *socket = server->nextPendingConnection();
        auto *buffer = new QByteArray;
        QObject::connect(socket, &QObject::destroyed, socket, [buffer] { delete buffer; });
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, buffer, state] {
            buffer->append(socket->readAll());
            const int headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0)
                return;
            const QByteArray head = buffer->left(headerEnd);
            int contentLength = 0;
            const QRegularExpression lengthRe(QStringLiteral("Content-Length:\\s*(\\d+)"),
                                              QRegularExpression::CaseInsensitiveOption);
            const auto match = lengthRe.match(QString::fromLatin1(head));
            if (match.hasMatch())
                contentLength = match.captured(1).toInt();
            if (buffer->size() < headerEnd + 4 + contentLength)
                return;
            const QByteArray body = buffer->mid(headerEnd + 4, contentLength);
            state->requestSeen = true;
            const bool path = head.startsWith("POST /v1/audio/transcriptions ");
            const bool auth = head.toLower().contains("authorization: bearer test-key");
            const bool file = body.contains("name=\"file\"");
            const bool model = body.contains("name=\"model\"") && body.contains("sensevoice");
            const bool verbose = body.contains("response_format") && body.contains("verbose_json");
            state->ok = path && auth && file && model && verbose;
            state->detail = QStringLiteral("path=%1 auth=%2 file=%3 model=%4 verbose=%5")
                                .arg(path ? "y" : "n", auth ? "y" : "n", file ? "y" : "n",
                                     model ? "y" : "n", verbose ? "y" : "n");
            const QByteArray reply =
                QByteArrayLiteral("{\"language\":\"en\",\"segments\":["
                                  "{\"start\":0.0,\"end\":1.0,\"text\":\"remote smoke\"}]}");
            QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                                   + QByteArray::number(reply.size())
                                   + "\r\nConnection: close\r\n\r\n" + reply;
            socket->write(response);
            socket->disconnectFromHost();
        });
    });

    auto *remote = new RemoteTranscriber(app);
    auto finished = std::make_shared<bool>(false);
    QObject::connect(remote, &RemoteTranscriber::finished, app,
                     [remote, server, state, finished, done, dir](
                         const QVector<Transcript::Segment> &segments,
                         const QVector<Transcript::TrackInfo> &tracks, const QString &language,
                         const QString &error, bool cancelled) {
                         if (*finished)
                             return;
                         *finished = true;
                         server->close();
                         QString result;
                         if (cancelled) {
                             result = QStringLiteral("FAIL (cancelled)");
                         } else if (!error.isEmpty()) {
                             result = QStringLiteral("FAIL (%1)").arg(error);
                         } else if (!state->requestSeen) {
                             result = QStringLiteral("FAIL (the mock server saw no request)");
                         } else if (!state->ok) {
                             result = QStringLiteral("FAIL (%1)").arg(state->detail);
                         } else if (segments.size() != 1
                                    || segments[0].text != QStringLiteral("remote smoke")
                                    || tracks.size() != 1 || language != QStringLiteral("en")) {
                             result = QStringLiteral("FAIL (parsed %1 segments, language '%2')")
                                          .arg(segments.size())
                                          .arg(language);
                         } else {
                             result = QStringLiteral("PASS (multipart, auth, verbose_json, 1 segment)");
                         }
                         remote->deleteLater();
                         server->deleteLater();
                         done(result);
                     });
    QTimer::singleShot(60000, app, [remote, server, finished, done, dir] {
        if (*finished)
            return;
        *finished = true;
        remote->cancel();
        server->close();
        remote->deleteLater();
        server->deleteLater();
        done(QStringLiteral("FAIL (timed out)"));
    });

    RemoteTranscriber::Request request;
    request.filePath = wav;
    request.tracks = {{0, QStringLiteral("Audio 1"), QStringLiteral("pcm_s16le"), 16000, 1,
                       11000}};
    request.baseUrl = QStringLiteral("http://127.0.0.1:%1/v1").arg(port);
    request.model = QStringLiteral("sensevoice");
    request.apiKey = QStringLiteral("test-key");
    request.language = QStringLiteral("auto");
    request.verboseJson = true;
    remote->start(request);
}

// The remote gate before any byte leaves the machine: a missing key is named
// and no request is made; a non-local host needs one consent answer, and
// cancelling it leaves the recording untouched. Settings are restored.
static void transcriptionRemoteGateCheck(AppContext *app,
                                         const std::function<void(const QString &)> &done)
{
    const QString fixture = asrSmokeFixture();
    if (fixture.isEmpty()) {
        done(QStringLiteral("SKIP (whisper.cpp sample not found)"));
        return;
    }
    auto dir = std::make_shared<QTemporaryDir>();
    const QString wav = dir->filePath(QStringLiteral("remote-gate.wav"));
    if (!dir->isValid() || !QFile::copy(fixture, wav)) {
        done(QStringLiteral("FAIL (could not stage the sample)"));
        return;
    }

    Settings *settings = app->settings();
    TranscriptionController *tx = app->transcription();
    const QString oldEngine = settings->transcriptionEngine();
    const QString oldProvider = settings->transcriptionProvider();
    const QString oldEndpoint = settings->transcriptionEndpoint();
    const QString oldModel = settings->transcriptionModel();
    const QString oldKey = settings->transcriptionApiKey();
    const QString oldHost = settings->transcriptionPrivacyHost();
    const auto restore = [settings, oldEngine, oldProvider, oldEndpoint, oldModel, oldKey, oldHost] {
        settings->setTranscriptionEngine(oldEngine);
        settings->setTranscriptionProvider(oldProvider);
        settings->setTranscriptionEndpoint(oldEndpoint);
        settings->setTranscriptionModel(oldModel);
        settings->setTranscriptionApiKey(oldKey);
        settings->setTranscriptionPrivacyHost(oldHost);
    };

    settings->setTranscriptionEngine(QStringLiteral("remote"));
    settings->setTranscriptionProvider(QStringLiteral("openai"));
    settings->setTranscriptionEndpoint(QStringLiteral("https://api.openai.com/v1"));
    settings->setTranscriptionModel(QStringLiteral("whisper-1"));
    settings->setTranscriptionApiKey(QString());
    settings->setTranscriptionPrivacyHost(QString());

    auto *timer = new QTimer(app);
    timer->setInterval(100);
    auto phase = std::make_shared<QString>(QStringLiteral("config"));
    auto ticks = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, app, [=, dir] {
        ++*ticks;
        const QString state = tx->state();
        if (*phase == QLatin1String("config")) {
            if (state == QLatin1String("remoteconfig")) {
                // The hint is TRANSLATED, so do not match an English phrase in
                // it (the first real F8 run on a Chinese desktop failed here
                // while the behavior was correct). The contract is: a remote
                // job with no key reports a configuration problem and never
                // reaches the network - which is what this state is.
                if (tx->remoteConfigurationHint().isEmpty()) {
                    timer->stop();
                    restore();
                    tx->closeViewer();
                    done(QStringLiteral("FAIL (configuration problem not reported)"));
                    return;
                }
                settings->setTranscriptionApiKey(QStringLiteral("test-key"));
                *phase = QStringLiteral("consent");
                tx->start(wav);
                return;
            }
        } else if (*phase == QLatin1String("consent")) {
            if (state == QLatin1String("consent")) {
                const QString host = tx->consentHost();
                tx->cancelUpload();
                timer->stop();
                tx->closeViewer();
                restore();
                done(host == QLatin1String("api.openai.com")
                         ? QStringLiteral("PASS (configuration reported, consent asked for api.openai.com, cancelled)")
                         : QStringLiteral("FAIL (consent host '%1')").arg(host));
                return;
            }
        }
        if (state == QLatin1String("failed") || state == QLatin1String("noaudio")) {
            timer->stop();
            tx->closeViewer();
            restore();
            done(QStringLiteral("FAIL (state '%1': %2)").arg(state, tx->error()));
            return;
        }
        if (*ticks > 200) {
            timer->stop();
            tx->cancel();
            tx->closeViewer();
            restore();
            done(QStringLiteral("FAIL (timed out in state '%1')").arg(state));
        }
    });
    tx->start(wav);
    timer->start();
}

// B4: a background job runs to completion without opening the viewer. Forced
// to the local engine so the check never uploads anything.
static void backgroundTranscriptionCheck(AppContext *app,
                                         const std::function<void(const QString &)> &done)
{
    Settings *settings = app->settings();
    TranscriptionController *tx = app->transcription();
    const QString oldEngine = settings->transcriptionEngine();
    const auto restore = [settings, oldEngine] {
        settings->setTranscriptionEngine(oldEngine);
    };
    if (!app->whisperModels() || !app->whisperModels()->ready()) {
        done(QStringLiteral("SKIP (no local Whisper model)"));
        return;
    }
    const QString fixture = asrSmokeFixture();
    if (fixture.isEmpty()) {
        done(QStringLiteral("SKIP (whisper.cpp sample not found)"));
        return;
    }
    auto dir = std::make_shared<QTemporaryDir>();
    const QString wav = dir->filePath(QStringLiteral("background.wav"));
    if (!dir->isValid() || !QFile::copy(fixture, wav)) {
        done(QStringLiteral("FAIL (could not stage the sample)"));
        return;
    }
    settings->setTranscriptionEngine(QStringLiteral("local"));
    auto *timer = new QTimer(app);
    timer->setInterval(100);
    auto ticks = std::make_shared<int>(0);
    auto startedClosed = std::make_shared<bool>(false);
    QObject::connect(timer, &QTimer::timeout, app, [=, dir] {
        ++*ticks;
        const QString state = tx->state();
        if (!*startedClosed) {
            *startedClosed = true;
            if (tx->viewerOpen()) {
                timer->stop();
                tx->closeViewer();
                restore();
                done(QStringLiteral("FAIL (the viewer opened for a background job)"));
                return;
            }
        }
        if (state == QLatin1String("done")) {
            timer->stop();
            const QString srt = TranscriptionController::exportPath(wav, QStringLiteral("srt"));
            const QString json = TranscriptionController::transcriptPath(wav);
            const bool files = QFileInfo(srt).size() > 0 && QFileInfo(json).size() > 0;
            const bool closed = !tx->viewerOpen();
            tx->closeViewer();
            restore();
            done(files && closed
                     ? QStringLiteral("PASS (finished in the background, artifacts written)")
                     : QStringLiteral("FAIL (files=%1, viewerOpen=%2)")
                           .arg(files ? QStringLiteral("y") : QStringLiteral("n"),
                                closed ? QStringLiteral("n") : QStringLiteral("y")));
            return;
        }
        if (state == QLatin1String("failed") || state == QLatin1String("nomodel")
            || state == QLatin1String("remoteconfig") || state == QLatin1String("noaudio")) {
            timer->stop();
            tx->closeViewer();
            restore();
            done(QStringLiteral("FAIL (state '%1': %2)").arg(state, tx->error()));
            return;
        }
        if (*ticks > 300) {
            timer->stop();
            tx->cancel();
            tx->closeViewer();
            restore();
            done(QStringLiteral("FAIL (timed out in state '%1')").arg(state));
        }
    });
    tx->startBackground(wav);
    timer->start();
}

void AppContext::devTestTranscribeLast()
{
    if (!devBuild())
        return;
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video"))
            continue;
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (path.isEmpty())
            continue;
        m_transcription->startBackground(path);
        showToast(tr("Dev: transcribing %1 in the background").arg(QFileInfo(path).fileName()));
        return;
    }
    showToast(tr("Dev: no saved recording in History"));
}

void AppContext::devTestTranscriptionRemote()
{
    if (!devBuild())
        return;
    remoteTranscriptionCheck(this, [this](const QString &result) {
        showToast(tr("Dev: remote transcription: %1").arg(result),
                  result.startsWith(QLatin1String("FAIL")));
    });
}

void AppContext::devTestTranscription()
{
    if (!devBuild())
        return;
    const QString rules = transcriptionRulesCheck();
    const QString fixture = asrSmokeFixture();
    if (fixture.isEmpty()) {
        m_transcription->openViewer();
        showToast(tr("Dev: transcription: %1 (no sample fixture in this build)")
                      .arg(rules),
                  rules.startsWith(QLatin1String("FAIL")));
        return;
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                        + QStringLiteral("/unisic-asr-dev");
    QDir().mkpath(dir);
    const QString copy = dir + QStringLiteral("/jfk.wav");
    QFile::remove(copy);
    if (QFile::copy(fixture, copy))
        m_transcription->start(copy);
    else
        m_transcription->openViewer();
    showToast(tr("Dev: transcription: %1").arg(rules),
              rules.startsWith(QLatin1String("FAIL")));
}

void AppContext::devTestTranscriptionEdges()
{
    if (!devBuild())
        return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                        + QStringLiteral("/unisic-asr-edge");
    QDir().mkpath(dir);
    const QString clip = makeAsrSmokeClip(dir, QStringLiteral("noaudio.mp4"), {}, 2);
    if (clip.isEmpty()) {
        showToast(tr("Dev: could not build the no-audio fixture"), true);
        return;
    }
    m_transcription->start(clip);
    showToast(tr("Dev: transcribing a recording with no audio track"));
}

namespace {

// A local OpenAI-compatible endpoint for the BL1 F8 check and the developer
// button. It answers one numbered SSE line per requested line, so the real
// TranscriptTranslator path runs with no key and no network.
class BilingualMockServer : public QTcpServer
{
public:
    // mergeFirst: answer the FIRST request with about half as many numbered
    // lines, like a small local model that reflows subtitle fragments into
    // paragraphs (measured with translategemma:12b on Ollama). The translator
    // must re-ask with a smaller batch instead of failing the whole job.
    explicit BilingualMockServer(bool mergeFirst = false, QObject *parent = nullptr)
        : QTcpServer(parent), m_mergeFirst(mergeFirst)
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                auto handled = std::make_shared<bool>(false);
                connect(socket, &QTcpSocket::readyRead, socket,
                        [this, socket, request, handled] {
                            *request += socket->readAll();
                            const qsizetype headEnd = request->indexOf("\r\n\r\n");
                            if (headEnd < 0)
                                return;
                            static const QRegularExpression lengthRe(
                                QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
                            const qsizetype bodyLength =
                                lengthRe
                                    .match(QString::fromLatin1(request->left(headEnd)))
                                    .captured(1)
                                    .toLongLong();
                            if (request->size() < headEnd + 4 + bodyLength)
                                return;
                            if (*handled)
                                return;
                            *handled = true;
                            respond(socket, request->mid(headEnd + 4, bodyLength));
                        });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    bool start() { return listen(QHostAddress::LocalHost); }
    QString base() const
    {
        return QStringLiteral("http://127.0.0.1:%1/v1").arg(serverPort());
    }
    // How many numbered lines each request carried, in order. The first entry is
    // what the sentence grouping produced for the fixture.
    QVector<int> requestLines() const { return m_requestLines; }

private:
    void respond(QTcpSocket *socket, const QByteArray &body)
    {
        const QJsonObject payload = QJsonDocument::fromJson(body).object();
        const QJsonArray messages = payload.value(QStringLiteral("messages")).toArray();
        const QString prompt =
            messages.isEmpty()
                ? QString()
                : messages.last().toObject().value(QStringLiteral("content")).toString();
        const int items = qMax(1, prompt.count(QRegularExpression(
                                            QStringLiteral("(?m)^\\d+\\. "))));
        const bool merged = m_mergeFirst && m_requests++ == 0 && items > 1;
        const int sendItems = merged ? (items + 1) / 2 : items;
        m_requestLines.append(items);
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                      "Cache-Control: no-cache\r\nConnection: close\r\n\r\n");
        for (int i = 1; i <= sendItems; ++i) {
            const QJsonObject delta{
                {QStringLiteral("content"),
                 QStringLiteral("%1. Mock translation %2\n").arg(i).arg(i)}};
            const QJsonObject choice{{QStringLiteral("delta"), delta}};
            const QJsonObject frame{{QStringLiteral("choices"), QJsonArray{choice}}};
            socket->write("data: " + QJsonDocument(frame).toJson(QJsonDocument::Compact)
                          + "\n\n");
        }
        socket->write("data: [DONE]\n\n");
        socket->disconnectFromHost();
    }

    bool m_mergeFirst = false;
    int m_requests = 0;
    QVector<int> m_requestLines;
};

// The BL1 end-to-end check: a synthetic transcript, the real translator and
// the real writers against the mock endpoint. All four translation settings
// are restored on every path. Reports one PASS/FAIL line. `mergeFirst` makes
// the mock answer its first request with half as many numbered lines, so the
// run also proves the translator re-asks with a smaller batch instead of
// failing the job.
void bilingualSubtitlesCheck(AppContext *app, const QString &existingRecording,
                             std::function<void(const QString &)> done,
                             bool mergeFirst = false)
{
    Settings *settings = app->settings();
    TranscriptTranslator *translator = app->transcriptTranslator();
    if (!settings || !translator) {
        done(QStringLiteral("FAIL (no translator)"));
        return;
    }
    auto server = std::make_shared<BilingualMockServer>(mergeFirst);
    if (!server->start()) {
        done(QStringLiteral("FAIL (the mock endpoint did not start)"));
        return;
    }

    const QString oldEndpoint = settings->translationEndpoint();
    const QString oldModel = settings->translationModel();
    const QString oldKey = settings->translationApiKey();
    const QString oldHost = settings->translationPrivacyHost();
    auto restored = std::make_shared<bool>(false);
    const auto restore = [settings, oldEndpoint, oldModel, oldKey, oldHost, restored] {
        if (*restored)
            return;
        *restored = true;
        settings->setTranslationEndpoint(oldEndpoint);
        settings->setTranslationModel(oldModel);
        settings->setTranslationApiKey(oldKey);
        settings->setTranslationPrivacyHost(oldHost);
    };
    settings->setTranslationEndpoint(server->base());
    settings->setTranslationModel(QStringLiteral("mock"));
    settings->setTranslationApiKey(QString());
    settings->setTranslationPrivacyHost(QString());

    auto dir = std::make_shared<QTemporaryDir>();
    QString recording = existingRecording;
    if (recording.isEmpty()) {
        if (!dir->isValid()) {
            restore();
            done(QStringLiteral("FAIL (could not create a temporary folder)"));
            return;
        }
        recording = dir->filePath(QStringLiteral("bilingual.mp4"));
        QFile clip(recording);
        if (!clip.open(QIODevice::WriteOnly)) {
            restore();
            done(QStringLiteral("FAIL (could not stage the recording)"));
            return;
        }
        clip.close();

        Transcript::Document document;
        document.recordingPath = recording;
        document.engine = QStringLiteral("test");
        document.model = QStringLiteral("base");
        document.language = QStringLiteral("en");
        document.created = QDateTime::currentDateTimeUtc();
        // Mid-sentence cues on purpose: ASR cuts them this way, and the
        // translator has to group them into sentences (two here) instead of
        // asking the model for one line per cue.
        document.segments = {
            {1000, 3000, QStringLiteral("The model learns a"), QString()},
            {4000, 6000, QStringLiteral("representation. We call this training."),
             QString()},
            {6500, 7900, QStringLiteral("That is all for today."), QString()}};
        QFile json(Transcript::artifactPath(recording, QStringLiteral("transcript.json")));
        if (!json.open(QIODevice::WriteOnly)
            || json.write(Transcript::toJson(document).toUtf8()) < 0) {
            restore();
            done(QStringLiteral("FAIL (could not write the transcript)"));
            return;
        }
        json.close();
    }

    auto *timer = new QTimer(app);
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    timer->setInterval(100);
    QObject::connect(timer, &QTimer::timeout, app,
                     [=] {
                         // Keep the temporary folder and the listening mock
                         // alive for the whole poll, even though only their
                         // lifetime matters here.
                         Q_UNUSED(dir);
                         Q_UNUSED(server);
                         const QString state = translator->state();
                         if (state == QLatin1String("working")
                             || state == QLatin1String("idle")) {
                             if (elapsed->elapsed() < 12000)
                                 return;
                             timer->stop();
                             timer->deleteLater();
                             translator->cancel();
                             translator->clearResult();
                             restore();
                             done(QStringLiteral("FAIL (timed out waiting for the translation)"));
                             return;
                         }
                         timer->stop();
                         timer->deleteLater();
                         QString verdict;
                         if (state != QLatin1String("done")) {
                             verdict = QStringLiteral("FAIL (state %1: %2)")
                                           .arg(state, translator->error());
                         } else {
                             const QString sidecar = translator->sidecarPath();
                             const QString srt = translator->bilingualSrtPath();
                             const QString vtt = translator->bilingualVttPath();
                             const QString translatedSrt = translator->translatedSrtPath();
                             const QString translatedVtt = translator->translatedVttPath();
                             bool ok = QFileInfo::exists(sidecar)
                                       && QFileInfo::exists(srt)
                                       && QFileInfo::exists(vtt)
                                       && QFileInfo::exists(translatedSrt)
                                       && QFileInfo::exists(translatedVtt)
                                       && translator->warning().isEmpty();
                             QString detail = QStringLiteral("missing one of the files");
                             QString srtText;
                             QFile srtFile(srt);
                             if (ok && srtFile.open(QIODevice::ReadOnly))
                                 srtText = QString::fromUtf8(srtFile.readAll());
                             if (ok && !srtText.contains(
                                            QStringLiteral("Mock translation 1"))) {
                                 ok = false;
                                 detail = QStringLiteral("the SRT lacks a translated line");
                             }
                             // BL4: the translation-only file is one line per
                             // cue, the target language alone. Its suffix is
                             // ".translated.", not the other recording's name.
                             QString translatedText;
                             QFile translatedFile(translatedSrt);
                             if (ok && translatedFile.open(QIODevice::ReadOnly))
                                 translatedText = QString::fromUtf8(translatedFile.readAll());
                             if (ok
                                 && (!translatedSrt.contains(QStringLiteral(".translated.srt"))
                                     || !translatedText.contains(
                                         QStringLiteral("Mock translation 1"))
                                     || translatedText.contains(
                                         QStringLiteral("The model learns")))) {
                                 ok = false;
                                 detail = QStringLiteral("the translated-only SRT is wrong");
                             }
                             Bilingual::Document parsed;
                             QString parseError;
                             QFile sidecarFile(sidecar);
                             if (ok && sidecarFile.open(QIODevice::ReadOnly)) {
                                 ok = Bilingual::fromJson(sidecarFile.readAll(), &parsed,
                                                          &parseError)
                                      && !parsed.segments.isEmpty();
                                 for (const Bilingual::Segment &segment : parsed.segments)
                                     ok = ok && segment.translated;
                                 if (!ok)
                                     detail = QStringLiteral("the sidecar did not round-trip: %1")
                                                  .arg(parseError);
                             }
                             verdict = ok
                                           ? QStringLiteral("PASS (%1 segments as %2 sentences, sidecar + bilingual/translated SRT/VTT%3)")
                                                 .arg(parsed.segments.size())
                                                 .arg(server->requestLines().value(0, 0))
                                                 .arg(mergeFirst
                                                          ? QStringLiteral(", recovered from a merged first answer")
                                                          : QString())
                                           : QStringLiteral("FAIL (%1)").arg(detail);
                         }
                         translator->clearResult();
                         restore();
                         done(verdict);
                     });
    if (!translator->translate(recording, QStringLiteral("Polish"))) {
        timer->deleteLater();
        restore();
        done(QStringLiteral("FAIL (could not start: %1)").arg(translator->error()));
        return;
    }
    timer->start();
}

// The BL2 end-to-end check: a synthetic transcript with two tracks and a
// sidecar that covers one track with one good and one failed line, loaded
// through the real viewer model. No network, no model, no window left behind.
QString bilingualViewerCheck(AppContext *app)
{
    TranscriptionController *controller = app->transcription();
    Settings *settings = app->settings();
    if (!controller || !settings)
        return QStringLiteral("FAIL (no transcript controller)");

    QTemporaryDir dir;
    if (!dir.isValid())
        return QStringLiteral("FAIL (could not create a temporary folder)");
    const QString recording = dir.filePath(QStringLiteral("viewer.mp4"));
    QFile clip(recording);
    if (!clip.open(QIODevice::WriteOnly)) {
        return QStringLiteral("FAIL (could not stage the recording)");
    }
    clip.close();

    Transcript::Document transcript;
    transcript.recordingPath = recording;
    transcript.engine = QStringLiteral("test");
    transcript.model = QStringLiteral("base");
    transcript.language = QStringLiteral("en");
    transcript.created = QDateTime::currentDateTimeUtc();
    transcript.tracks = {{0, QStringLiteral("Microphone"), QStringLiteral("en")},
                         {1, QStringLiteral("Desktop"), QStringLiteral("en")}};
    transcript.segments = {
        {1000, 3000, QStringLiteral("Hello"), QStringLiteral("Microphone")},
        {3000, 5000, QStringLiteral("Failed line"), QStringLiteral("Microphone")},
        {5000, 7000, QStringLiteral("Second track"), QStringLiteral("Desktop")}};
    QFile source(Transcript::artifactPath(recording, QStringLiteral("transcript.json")));
    if (!source.open(QIODevice::WriteOnly)
        || source.write(Transcript::toJson(transcript).toUtf8()) < 0) {
        return QStringLiteral("FAIL (could not write the transcript)");
    }
    source.close();

    Bilingual::Document sidecar;
    sidecar.recording = recording;
    sidecar.sourceTranscript = Transcript::artifactPath(recording, QStringLiteral("transcript.json"));
    sidecar.sourceLanguage = QStringLiteral("en");
    sidecar.target = QStringLiteral("Polish");
    sidecar.targetTag = QStringLiteral("pl");
    sidecar.model = QStringLiteral("mock");
    sidecar.created = QDateTime::currentDateTimeUtc();
    sidecar.track = QStringLiteral("Microphone");
    sidecar.segments = {
        {1000, 3000, QStringLiteral("Hello"), QStringLiteral("Cześć"), QStringLiteral("Microphone"), true},
        {3000, 5000, QStringLiteral("Failed line"), QString(), QStringLiteral("Microphone"), false}};
    QFile translated(Bilingual::sidecarPath(recording, QStringLiteral("Polish")));
    if (!translated.open(QIODevice::WriteOnly)
        || translated.write(Bilingual::toJson(sidecar).toUtf8()) < 0) {
        return QStringLiteral("FAIL (could not write the sidecar)");
    }
    translated.close();

    // BL4's export entries open the portable files the translation already
    // wrote; stage both so the resolver has something real to find.
    const QString bilingualSrt = Bilingual::bilingualPath(recording, QStringLiteral("Polish"),
                                                          QStringLiteral("srt"));
    const QString bilingualVtt = Bilingual::bilingualPath(recording, QStringLiteral("Polish"),
                                                          QStringLiteral("vtt"));
    const QString translatedSrt = Bilingual::translatedPath(recording, QStringLiteral("Polish"),
                                                            QStringLiteral("srt"));
    const QString translatedVtt = Bilingual::translatedPath(recording, QStringLiteral("Polish"),
                                                            QStringLiteral("vtt"));
    for (const auto &pair :
         {qMakePair(bilingualSrt, Bilingual::toBilingualSrt(sidecar.segments)),
          qMakePair(bilingualVtt, Bilingual::toBilingualVtt(sidecar.segments)),
          qMakePair(translatedSrt, Bilingual::toTranslatedSrt(sidecar.segments)),
          qMakePair(translatedVtt, Bilingual::toTranslatedVtt(sidecar.segments))}) {
        QFile file(pair.first);
        if (!file.open(QIODevice::WriteOnly)
            || file.write(pair.second.toUtf8()) < 0) {
            return QStringLiteral("FAIL (could not write a translation file)");
        }
    }

    const bool oldFirst = settings->subtitleTranslationFirst();
    auto restore = [settings, oldFirst, controller] {
        settings->setSubtitleTranslationFirst(oldFirst);
        controller->clearTranscript();
    };
    auto fail = [restore](const QString &reason) {
        restore();
        return QStringLiteral("FAIL (%1)").arg(reason);
    };

    controller->openTranscript(recording);
    controller->closeViewer();
    if (controller->state() != QLatin1String("done"))
        return fail(QStringLiteral("state %1: %2").arg(controller->state(), controller->error()));

    const QVariantList choices = controller->translationChoices();
    if (choices.size() != 1)
        return fail(QStringLiteral("expected one translation, got %1").arg(choices.size()));
    const QVariantMap choice = choices.first().toMap();
    if (choice.value(QStringLiteral("target")).toString() != QStringLiteral("Polish")
        || choice.value(QStringLiteral("track")).toString() != QStringLiteral("Microphone")
        || choice.value(QStringLiteral("segmentCount")).toInt() != 2
        || choice.value(QStringLiteral("translatedCount")).toInt() != 1) {
        return fail(QStringLiteral("the discovered translation is wrong"));
    }

    controller->selectTranslation(choice.value(QStringLiteral("path")).toString());
    if (controller->showMode() != QLatin1String("both"))
        return fail(QStringLiteral("selecting a language did not switch to both"));
    QVariantList rows = controller->segments();
    if (rows.size() != 3)
        return fail(QStringLiteral("expected three rows, got %1").arg(rows.size()));
    auto lines = [&rows](int row) {
        return rows.at(row).toMap().value(QStringLiteral("lines")).toList();
    };
    if (lines(0).size() != 2 || lines(1).size() != 1 || lines(2).size() != 1)
        return fail(QStringLiteral("the bilingual row shapes are wrong"));
    if (lines(0).at(0).toMap().value(QStringLiteral("translation")).toBool()
        || !lines(0).at(1).toMap().value(QStringLiteral("translation")).toBool()) {
        return fail(QStringLiteral("the source-first order is wrong"));
    }
    if (controller->translatedRows() != 1 || controller->untranslatedRows() != 2)
        return fail(QStringLiteral("the translated/untranslated counts are %1/%2")
                        .arg(controller->translatedRows())
                        .arg(controller->untranslatedRows()));
    if (controller->translationNotice().isEmpty())
        return fail(QStringLiteral("no notice for the missing lines"));

    settings->setSubtitleTranslationFirst(true);
    rows = controller->segments();
    if (lines(0).size() != 2
        || !lines(0).at(0).toMap().value(QStringLiteral("translation")).toBool()) {
        return fail(QStringLiteral("the translation-first order did not apply"));
    }
    settings->setSubtitleTranslationFirst(oldFirst);

    controller->setShowMode(QStringLiteral("translation"));
    rows = controller->segments();
    if (lines(0).size() != 1
        || lines(0).at(0).toMap().value(QStringLiteral("text")).toString()
               != QStringLiteral("Cześć")) {
        return fail(QStringLiteral("the translation-only row is wrong"));
    }
    if (lines(1).size() != 1
        || lines(1).at(0).toMap().value(QStringLiteral("text")).toString()
               != QStringLiteral("Failed line")) {
        return fail(QStringLiteral("a failed cue did not fall back to the source"));
    }
    if (lines(2).size() != 1
        || lines(2).at(0).toMap().value(QStringLiteral("text")).toString()
               != QStringLiteral("Second track")) {
        return fail(QStringLiteral("an uncovered track did not stay in the source"));
    }

    controller->selectTranslation(QString());
    rows = controller->segments();
    if (controller->showMode() != QLatin1String("source")
        || lines(0).size() != 1) {
        return fail(QStringLiteral("original only did not restore the source view"));
    }

    // The preferred sidecar outlives Source mode (which clears the selection on
    // purpose) and is what a mode picks when no language was chosen. This is
    // the rule the burn dialog reads, so an existing translation can be offered
    // there without the user switching the viewer to Both first.
    if (controller->defaultTranslationPath() != choice.value(QStringLiteral("path")).toString())
        return fail(QStringLiteral("the preferred sidecar is not the discovered one"));
    controller->setShowMode(QStringLiteral("both"));
    if (controller->selectedTranslationPath()
            != choice.value(QStringLiteral("path")).toString()
        || controller->showMode() != QLatin1String("both")) {
        return fail(QStringLiteral("both did not load the preferred sidecar"));
    }

    // The export menu's "Open the bilingual ..." entries resolve the portable
    // files from the preferred sidecar's own name, and report nothing when the
    // file is gone instead of opening an empty path.
    if (controller->bilingualSubtitlePath(QStringLiteral("srt")) != bilingualSrt)
        return fail(QStringLiteral("the bilingual SRT was not resolved"));
    if (controller->bilingualSubtitlePath(QStringLiteral("vtt")) != bilingualVtt)
        return fail(QStringLiteral("the bilingual VTT was not resolved"));
    if (controller->translatedSubtitlePath(QStringLiteral("srt")) != translatedSrt)
        return fail(QStringLiteral("the translated-only SRT was not resolved"));
    if (controller->translatedSubtitlePath(QStringLiteral("vtt")) != translatedVtt)
        return fail(QStringLiteral("the translated-only VTT was not resolved"));
    if (!controller->bilingualSubtitlePath(QStringLiteral("txt")).isEmpty()
        || !controller->translatedSubtitlePath(QStringLiteral("txt")).isEmpty())
        return fail(QStringLiteral("an unknown format resolved to a file"));
    QFile::remove(bilingualVtt);
    QFile::remove(translatedVtt);
    if (!controller->bilingualSubtitlePath(QStringLiteral("vtt")).isEmpty()
        || !controller->translatedSubtitlePath(QStringLiteral("vtt")).isEmpty())
        return fail(QStringLiteral("a deleted translation file was still opened"));

    restore();
    return QStringLiteral("PASS (discovery, both/translation order, failed fallback, counts, "
                          "preferred sidecar, translated and bilingual files)");
}

// BL3 fixtures: a real clip plus the internal transcript and, for the
// bilingual case, a sidecar whose cues line up with it. No decode and no
// network, so the ASS writer, the burner and the frame check all run locally.
bool makeBilingualBurnFixture(const QString &dirPath, QString *clip, QString *sidecar)
{
    // 960x540, not the 320x240 default: the translation style's accent has to
    // survive H.264 4:2:0 chroma subsampling, and at 320x240 a 15-unit ASS line
    // is only about 12 px tall, which the subsampler turns grey.
    const QString recording = makeAsrSmokeClip(dirPath, QStringLiteral("bilingual-burn.mp4"),
                                               {QStringLiteral("Microphone")}, 3,
                                               QStringLiteral("960x540"));
    if (recording.isEmpty())
        return false;
    Transcript::Document transcript;
    transcript.recordingPath = recording;
    transcript.engine = QStringLiteral("test");
    transcript.model = QStringLiteral("base");
    transcript.language = QStringLiteral("en");
    transcript.created = QDateTime::currentDateTimeUtc();
    transcript.tracks = {{0, QStringLiteral("Microphone"), QStringLiteral("en")}};
    transcript.segments = {
        {500, 1800, QStringLiteral("Hello"), QStringLiteral("Microphone")},
        {2000, 3000, QStringLiteral("World"), QStringLiteral("Microphone")}};
    QFile source(Transcript::artifactPath(recording, QStringLiteral("transcript.json")));
    if (!source.open(QIODevice::WriteOnly)
        || source.write(Transcript::toJson(transcript).toUtf8()) < 0) {
        return false;
    }
    source.close();

    Bilingual::Document translation;
    translation.recording = recording;
    translation.sourceTranscript =
        Transcript::artifactPath(recording, QStringLiteral("transcript.json"));
    translation.sourceLanguage = QStringLiteral("en");
    translation.target = QStringLiteral("Polish");
    translation.targetTag = QStringLiteral("pl");
    translation.model = QStringLiteral("mock");
    translation.created = QDateTime::currentDateTimeUtc();
    translation.track = QStringLiteral("Microphone");
    translation.segments = {
        {500, 1800, QStringLiteral("Hello"), QStringLiteral("Czesc"),
         QStringLiteral("Microphone"), true},
        {2000, 3000, QStringLiteral("World"), QStringLiteral("Swiecie"),
         QStringLiteral("Microphone"), true}};
    const QString sidecarPath = Bilingual::sidecarPath(recording, QStringLiteral("Polish"));
    QFile translated(sidecarPath);
    if (!translated.open(QIODevice::WriteOnly)
        || translated.write(Bilingual::toJson(translation).toUtf8()) < 0) {
        return false;
    }
    translated.close();
    *clip = recording;
    *sidecar = sidecarPath;
    return true;
}

bool makeTrackPairBurnFixture(const QString &dirPath, QString *clip)
{
    const QString recording = makeAsrSmokeClip(
        dirPath, QStringLiteral("pair-burn.mp4"),
        {QStringLiteral("Microphone"), QStringLiteral("Desktop")}, 3,
        QStringLiteral("960x540"));
    if (recording.isEmpty())
        return false;
    Transcript::Document transcript;
    transcript.recordingPath = recording;
    transcript.engine = QStringLiteral("test");
    transcript.model = QStringLiteral("base");
    transcript.language = QStringLiteral("en");
    transcript.created = QDateTime::currentDateTimeUtc();
    transcript.tracks = {{0, QStringLiteral("Microphone"), QStringLiteral("en")},
                         {1, QStringLiteral("Desktop"), QStringLiteral("en")}};
    transcript.segments = {
        {500, 1800, QStringLiteral("Hello"), QStringLiteral("Microphone")},
        {2000, 3000, QStringLiteral("World"), QStringLiteral("Microphone")},
        {700, 1900, QStringLiteral("Czesc"), QStringLiteral("Desktop")},
        {2100, 3100, QStringLiteral("Swiecie"), QStringLiteral("Desktop")}};
    QFile source(Transcript::artifactPath(recording, QStringLiteral("transcript.json")));
    if (!source.open(QIODevice::WriteOnly)
        || source.write(Transcript::toJson(transcript).toUtf8()) < 0) {
        return false;
    }
    source.close();
    *clip = recording;
    return true;
}

QImage burnFrameAt(const QString &clip, double seconds, const QString &framePath)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        return {};
    if (QProcess::execute(ffmpeg,
                          {QStringLiteral("-y"), QStringLiteral("-loglevel"),
                           QStringLiteral("error"), QStringLiteral("-ss"),
                           QString::number(seconds, 'f', 3), QStringLiteral("-i"),
                           clip, QStringLiteral("-frames:v"), QStringLiteral("1"),
                           QStringLiteral("-update"), QStringLiteral("1"), framePath})
        != 0) {
        return {};
    }
    return QImage(framePath);
}

// The burn style is configurable, so the checks read the two colours the same
// way the burner does instead of pinning white and the default accent.
QColor subtitleColor(const QString &value, const QColor &fallback)
{
    const QColor colour(value.trimmed());
    return colour.isValid() ? colour : fallback;
}

QColor subtitleSourceColor(const Settings *settings)
{
    return subtitleColor(settings ? settings->subtitleSourceColor() : QString(),
                         QColor(QStringLiteral("#FFFFFF")));
}

QColor subtitleTranslationColor(const Settings *settings)
{
    return subtitleColor(settings ? settings->subtitleTranslationColor() : QString(),
                         QColor(QStringLiteral("#C8ACD6")));
}

int countSubtitlePixels(const QImage &frame, const QColor &colour)
{
    if (frame.isNull() || !colour.isValid())
        return 0;
    // libass antialiases and ffmpeg writes yuv420p, so the exact value moves;
    // 44 per channel still separates one style from the other and from most
    // video content.
    constexpr int tolerance = 44;
    int count = 0;
    for (int y = 0; y < frame.height(); ++y) {
        for (int x = 0; x < frame.width(); ++x) {
            const QRgb pixel = frame.pixel(x, y);
            if (qAbs(qRed(pixel) - colour.red()) <= tolerance
                && qAbs(qGreen(pixel) - colour.green()) <= tolerance
                && qAbs(qBlue(pixel) - colour.blue()) <= tolerance)
                ++count;
        }
    }
    return count;
}

} // namespace

void AppContext::devOpenSrtFile()
{
    if (!devBuild())
        return;
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty())
            continue;
        const QString srt = m_subtitleBurner->subtitlePath(path);
        if (!QFileInfo::exists(srt))
            continue;
        QDesktopServices::openUrl(QUrl::fromLocalFile(srt));
        showToast(tr("Dev: opening %1").arg(QFileInfo(srt).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with an SRT in History"));
}

void AppContext::devTestBilingualSubtitles()
{
    if (!devBuild())
        return;
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty() || !m_transcription->hasTranscript(path))
            continue;
        bilingualSubtitlesCheck(this, path, [this](const QString &result) {
            showToast(tr("Dev: bilingual subtitles: %1").arg(result),
                      result.startsWith(QLatin1String("FAIL")));
        });
        return;
    }
    showToast(tr("Dev: no recording with a transcript in History"), true);
}

void AppContext::devOpenBilingualSrt()
{
    if (!devBuild())
        return;
    // The viewer's own resolver first: that is the path the transcript window's
    // export menu uses, and it follows the preferred sidecar (the Settings
    // target, else the first one) instead of whichever bilingual file the
    // history happens to list first.
    if (m_transcription && !m_transcription->filePath().isEmpty()) {
        for (const QString &format : {QStringLiteral("srt"), QStringLiteral("vtt")}) {
            const QString open = m_transcription->bilingualSubtitlePath(format);
            if (open.isEmpty())
                continue;
            QDesktopServices::openUrl(QUrl::fromLocalFile(open));
            showToast(tr("Dev: opening %1").arg(QFileInfo(open).fileName()));
            return;
        }
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty())
            continue;
        const QStringList files = Bilingual::bilingualPaths(path);
        if (files.isEmpty())
            continue;
        QString open = files.first();
        for (const QString &file : files) {
            if (file.endsWith(QLatin1String(".srt"))) {
                open = file;
                break;
            }
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(open));
        showToast(tr("Dev: opening %1").arg(QFileInfo(open).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with bilingual subtitles in History"));
}

void AppContext::devTestBilingualViewer()
{
    if (!devBuild())
        return;
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty() || !m_transcription->hasTranscript(path))
            continue;
        const QVector<Bilingual::TranslationInfo> translations =
            Bilingual::translationsFor(path);
        if (translations.isEmpty())
            continue;
        m_transcription->openTranscript(path);
        m_transcription->selectTranslation(translations.first().path);
        showToast(tr("Dev: bilingual viewer: %1").arg(translations.first().target), false);
        return;
    }
    showToast(tr("Dev: no recording with bilingual subtitles in History"), true);
}

void AppContext::devTestBurnSubtitles()
{
    if (!devBuild())
        return;
    if (!m_subtitleBurner->supported()) {
        showToast(tr("Dev: subtitle burn: %1").arg(m_subtitleBurner->unavailableReason()), true);
        return;
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video") || path.isEmpty())
            continue;
        if (!m_transcription->hasTranscript(path))
            continue;
        m_transcription->openTranscript(path);
        m_subtitleBurner->burn(path);
        showToast(tr("Dev: burning subtitles into %1").arg(QFileInfo(path).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with a transcript in History"));
}

void AppContext::devTestBurnBilingual()
{
    if (!devBuild())
        return;
    if (!m_subtitleBurner->supported()) {
        showToast(tr("Dev: subtitle burn: %1").arg(m_subtitleBurner->unavailableReason()), true);
        return;
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty() || !m_transcription->hasTranscript(path))
            continue;
        const QVector<Bilingual::TranslationInfo> translations =
            Bilingual::translationsFor(path);
        if (translations.isEmpty())
            continue;
        m_transcription->openTranscript(path);
        m_transcription->selectTranslation(translations.first().path);
        m_subtitleBurner->burn(path, QString(), QStringLiteral("bilingual"),
                               translations.first().path);
        showToast(tr("Dev: burning bilingual subtitles into %1")
                      .arg(QFileInfo(path).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with bilingual subtitles in History"), true);
}

void AppContext::devTestBurnTranslationOnly()
{
    if (!devBuild())
        return;
    if (!m_subtitleBurner->supported()) {
        showToast(tr("Dev: subtitle burn: %1").arg(m_subtitleBurner->unavailableReason()), true);
        return;
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty() || !m_transcription->hasTranscript(path))
            continue;
        const QVector<Bilingual::TranslationInfo> translations =
            Bilingual::translationsFor(path);
        if (translations.isEmpty())
            continue;
        m_transcription->openTranscript(path);
        m_subtitleBurner->burn(path, QString(), QStringLiteral("translation"),
                               translations.first().path);
        showToast(tr("Dev: burning the translation only into %1")
                      .arg(QFileInfo(path).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with bilingual subtitles in History"), true);
}

void AppContext::devOpenTranslatedSrt()
{
    if (!devBuild())
        return;
    // Same two routes as devOpenBilingualSrt(): the viewer's resolver first,
    // then a scan of History for a translated-only file.
    if (m_transcription && !m_transcription->filePath().isEmpty()) {
        for (const QString &format : {QStringLiteral("srt"), QStringLiteral("vtt")}) {
            const QString open = m_transcription->translatedSubtitlePath(format);
            if (open.isEmpty())
                continue;
            QDesktopServices::openUrl(QUrl::fromLocalFile(open));
            showToast(tr("Dev: opening %1").arg(QFileInfo(open).fileName()));
            return;
        }
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty())
            continue;
        const QVector<Bilingual::TranslationInfo> translations =
            Bilingual::translationsFor(path);
        for (const Bilingual::TranslationInfo &info : translations) {
            for (const QString &format : {QStringLiteral("srt"), QStringLiteral("vtt")}) {
                const QString open = Bilingual::translatedPath(path, info.target, format);
                if (open.isEmpty() || !QFileInfo::exists(open))
                    continue;
                QDesktopServices::openUrl(QUrl::fromLocalFile(open));
                showToast(tr("Dev: opening %1").arg(QFileInfo(open).fileName()));
                return;
            }
        }
    }
    showToast(tr("Dev: no recording with a translated subtitle file in History"));
}

void AppContext::devTestBurnTrackPair()
{
    if (!devBuild())
        return;
    if (!m_subtitleBurner->supported()) {
        showToast(tr("Dev: subtitle burn: %1").arg(m_subtitleBurner->unavailableReason()), true);
        return;
    }
    for (int row = 0; row < m_history->rowCount(); ++row) {
        const QVariantMap entry = m_history->entryById(
            m_history->index(row).data(HistoryStore::EntryIdRole).toULongLong());
        const QString path = entry.value(QStringLiteral("filePath")).toString();
        if (entry.value(QStringLiteral("kind")).toString() != QLatin1String("video")
            || path.isEmpty() || !m_transcription->hasTranscript(path))
            continue;
        m_transcription->openTranscript(path);
        QStringList tracks;
        for (const QVariant &value : m_transcription->tracks()) {
            const QVariantMap track = value.toMap();
            if (track.value(QStringLiteral("segmentCount")).toInt() > 0)
                tracks.append(track.value(QStringLiteral("id")).toString());
        }
        if (tracks.size() < 2)
            continue;
        m_subtitleBurner->burn(path, QString(), QStringLiteral("pair"), QString(),
                               tracks.at(0), tracks.at(1));
        showToast(tr("Dev: burning two-track subtitles into %1")
                      .arg(QFileInfo(path).fileName()));
        return;
    }
    showToast(tr("Dev: no recording with two tracks with subtitles in History"), true);
}

void AppContext::runSmokeTest()
{
    // Dev-only, defense in depth: the F8 dispatch and the QML pane already
    // check, but the invokable itself must not be reachable in a release.
    if (!devBuild() || m_smokeRunning)
        return;
    m_smokeRunning = true;
    m_smokeLog.clear();
    m_smokeIdx = 0;
    m_smokeSteps.clear();
    m_smokeWindows.clear();
    smokeLog(QStringLiteral("=== Unisic smoke test ==="));
    // Several steps copy on purpose, so take the selection away first and hand
    // it back in the cleanup step. Said out loud right here, and hedged on
    // whether the snapshot actually succeeded, because the one part of the cost
    // that CANNOT be undone is the clipboard history.
    snapshotClipboardForSmoke();
    smokeLog(QStringLiteral("note: this run copies to the clipboard several times. What is on it "
                            "now %1. Either way, every entry the run copies stays in the "
                            "clipboard history (Klipper on Plasma).")
                 .arg(m_smokeClipboard
                          ? QStringLiteral("was saved and the last step puts it back")
                          : QStringLiteral("could not be saved and is lost")));
    emit smokeTestChanged();

    // 1) capability / availability snapshot (synchronous)
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("build: ") + (devBuild() ? QStringLiteral("dev") : QStringLiteral("release")));
        smokeLog(QStringLiteral("identity: app=%1 desktop=%2 hotkeys=%3 config=%4")
                     .arg(QCoreApplication::applicationName(),
                          QGuiApplication::desktopFileName(),
                          GlobalHotkeys::componentPrefix().chopped(1),
                          m_settings->configPath()));
        smokeLog(QStringLiteral("capture backend: ") + (m_capture ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        smokeLog(QStringLiteral("screenshot cursor: ")
                 + (capScreenshotCursor() ? QStringLiteral("PASS")
                                          : QStringLiteral("SKIP (portal screenshot has no cursor mode)")));
        smokeLog(QStringLiteral("recording: ")
                 + (recordingAvailable()
                        ? QStringLiteral("PASS (%1)").arg(m_screenCastPortalPresent
                              ? QStringLiteral("ScreenCast portal")
                              : QStringLiteral("direct grab (XShm/DXGI) - no portal needed"))
                    : QStringLiteral("SKIP (no ScreenCast portal backend on this desktop)")));
        smokeLog(QStringLiteral("window record source: ")
                 + (X11WindowGrabber::isAvailable()
                        ? QStringLiteral("PASS (X11 window list + XComposite frame)")
                        : WindowsWindowGrabber::isAvailable()
                          ? QStringLiteral("PASS (Windows window list + Windows Graphics Capture)")
                          : capRecordWindowSource()
                            ? QStringLiteral("PASS (portal or KWin window picker)")
                            : QStringLiteral("SKIP (this desktop offers no window source)")));
        smokeLog(QStringLiteral("X11 record grab: ") + x11RecordCheck());
        smokeLog(QStringLiteral("X11 window record grab: ") + x11WindowRecordCheck());
        smokeLog(QStringLiteral("Windows window record grab: ") + windowsWindowRecordCheck());
        smokeLog(QStringLiteral("record targets: ") + recordTargetsCheck(this));
        smokeLog(QStringLiteral("record ffmpeg input queue: ")
                 + (FfmpegUtil::supportsInputThreadQueueSize()
                        ? QStringLiteral("PASS (accepted before -i)")
                        : QStringLiteral("PASS (omitted: this ffmpeg treats it as output-only)")));
        smokeLog(QStringLiteral("KWin native record: ")
                 + (capKWinRecord() ? QStringLiteral("PASS (zkde_screencast bound - no portal dialog)")
                                    : QStringLiteral("SKIP (not KWin, or desktop file lacks the grant)")));
        const QString cardWhy = customNotificationReason();
        smokeLog(QStringLiteral("notifications: native=%1 custom=%2%3 -> %4")
                 .arg(capNativeNotification() ? "y" : "n", capCustomNotification() ? "y" : "n",
                      cardWhy.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(cardWhy),
                      (capNativeNotification() || capCustomNotification()) ? "PASS" : "FAIL"));
        // Settings hover preview: the same show/withdraw pair the pointer drives.
        // Only the creation is asserted — withdrawal tears the card down through
        // deleteLater / the helper's exit, so nothing observable has happened yet
        // by the next line. The dev button ("Card preview (3 s)") is where the
        // withdrawal gets checked, by eye.
        if (!m_settings->showNotifications() || !m_settings->showCapturePopup()) {
            smokeLog(QStringLiteral("card preview: SKIP (stylized card disabled)"));
            smokeLog(QStringLiteral("notification action order: SKIP (stylized card disabled)"));
        } else {
            const QString testOrder =
                QStringLiteral("folder,upload,copy,edit,link,qr,ocr,trim,delete");
            const QVariantMap orderOverrides{
                {QStringLiteral("notificationActionOrder"), testOrder},
                {QStringLiteral("hiddenNotifActions"), QString()},
            };
            previewCapturePopup(orderOverrides);
            const bool shown = !m_previewNotif.isNull();
            const bool orderForwarded =
                NotifCard::effectiveSettings(m_settings, orderOverrides)
                    .value(QStringLiteral("notificationActionOrder")).toString() == testOrder;
            hideCapturePopupPreview();
            // "Open a file": the dialog cannot run headless, so assert the routing
        // table it feeds — the part that decides which window a file lands in.
        {
            const bool ok = editableKindFor(QStringLiteral("/tmp/a.PNG")) == QLatin1String("image")
                            && editableKindFor(QStringLiteral("/tmp/b.mp4")) == QLatin1String("video")
                            && editableKindFor(QStringLiteral("/tmp/c.gif")) == QLatin1String("video")
                            && editableKindFor(QStringLiteral("/tmp/d.txt")).isEmpty();
            smokeLog(QStringLiteral("open own file: ")
                     + (ok ? QStringLiteral("PASS (image -> editor, recording -> trim, other -> refused)")
                           : QStringLiteral("FAIL (wrong routing)")));
        }
        smokeLog(QStringLiteral("card preview: ")
                     + (shown ? QStringLiteral("PASS") : QStringLiteral("FAIL (no card created)")));
        smokeLog(QStringLiteral("notification action order: ")
                     + (shown && orderForwarded
                            ? QStringLiteral("PASS (override reached card host)")
                            : QStringLiteral("FAIL")));
        }
        smokeLog(QStringLiteral("show in folder: ") + showInFolderCheck());
        smokeLog(QStringLiteral("tray: ") + (trayAvailable() ? QStringLiteral("PASS") : QStringLiteral("SKIP (no tray host)")));
        smokeLog(QStringLiteral("hotkeys: %1 (%2)").arg(hotkeysAvailable() ? "PASS" : "SKIP", hotkeyBackend()));
        if (m_hotkeys->available()) {
            // Live daemon check: every action's active binding (heals unbound
            // ones — same repair defineHotkeys runs at startup).
            int bad = 0;
            QStringList conflicts;
            const QStringList lines = hotkeyBindStatus(&bad, true, &conflicts);
            for (const QString &l : lines)
                smokeLog(QStringLiteral("  bind ") + l);
            smokeLog(QStringLiteral("  hotkey binds: ")
                     + (!conflicts.isEmpty()
                            ? QStringLiteral("CONFLICT %1 (key owned by another component)")
                                  .arg(conflicts.size())
                            : bad == 0 ? QStringLiteral("PASS")
                                       : QStringLiteral("HEALED %1 (re-run to confirm)").arg(bad)));
        }
        smokeLog(QStringLiteral("native hotkeys (%1): ").arg(QStringLiteral(UNISIC_HOTKEY_NATIVE_BACKEND))
                 + x11HotkeysCheck(hotkeyBackend()));
        smokeLog(QStringLiteral("desktop shortcuts: ") + desktopShortcutsCheck());
        // tesseract and zxing-cpp are hard build requirements, so the only
        // question left is the one no build flag answers: is any traineddata
        // actually installed on THIS machine?
        smokeLog(QStringLiteral("OCR language data: ")
                 + (ocrHasLanguages()
                        ? QStringLiteral("PASS (%1)").arg(OcrEngine::detectedLanguages())
                        : QStringLiteral("SKIP (no Tesseract language pack installed)")));
        smokeLog(QStringLiteral("tool letter shortcuts: ") + toolShortcutsCheck());
        smokeLog(QStringLiteral("history drag payload: ")
                 + (fileDragUri(QStringLiteral("/tmp/a b.png"))
                            == QStringLiteral("file:///tmp/a%20b.png")
                        ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        smokeLog(QStringLiteral("history search + filters: ") + historyFilterCheck());
        smokeLog(QStringLiteral("screenshot statistics: ") + captureStatsCheck());
        smokeLog(QStringLiteral("Imgur Client-ID guard: ") + imgurSetupCheck());
        smokeLog(QStringLiteral("vgy.me support: ") + vgyMeCheck());
        // GitHub Pages (parked, docs/dev/architecture.md):
        // smokeLog(QStringLiteral("GitHub Pages support: ") + gitHubPagesCheck());
        smokeLog(QStringLiteral("Failure Chain: ") + uploadChainCheck());
        smokeLog(QStringLiteral("curl destination: ") + curlDestinationCheck());
        smokeLog(QStringLiteral("template variables: ") + templateVarsCheck());
        smokeLog(QStringLiteral("still GIF: ") + staticGifCheck());
        smokeLog(QStringLiteral("image conversion: ") + imageConvertCheck());
        smokeLog(QStringLiteral("scrolling screenshot stitch: ") + scrollStitchCheck());
        smokeLog(QStringLiteral("scrolling capture hand-off: ") + scrollHandoffCheck());
        {
            // Notification thumbnail drag: an unsaved image must materialize a
            // real temp file for the drop target (the new dragUri() branch).
            CaptureNotification nd(this, devTestImage(), QString(), QStringLiteral("image"));
            const QUrl du(nd.dragUri());
            smokeLog(QStringLiteral("notification drag payload: ")
                     + (du.isLocalFile() && QFile::exists(du.toLocalFile())
                            ? QStringLiteral("PASS (temp payload for unsaved capture)")
                            : QStringLiteral("FAIL")));
        }
        smokeNext();
    });

    // Diagnostics dump + runtime-dependency report (the "Copy diagnostics" and
    // first-run "system check" paths). Package recipes require every listed
    // tool; a local dev box can still be incomplete, so report rather than abort.
    m_smokeSteps.append([this] {
        const QString diag = systemDiagnostics();
        smokeLog(QStringLiteral("diagnostics: %1")
                     .arg(diag.size() > 40 ? QStringLiteral("PASS (%1 chars)").arg(diag.size())
                                           : QStringLiteral("FAIL (empty)")));
        const QVariantList rep = dependencyReport();
        QStringList missing;
        for (const QVariant &v : rep) {
            const QVariantMap m = v.toMap();
            if (!m.value(QStringLiteral("ok")).toBool())
                missing << m.value(QStringLiteral("label")).toString();
        }
        smokeLog(QStringLiteral("dependency report: %1")
                     .arg(rep.isEmpty()
                              ? QStringLiteral("FAIL (no entries)")
                              : missing.isEmpty()
                                    ? QStringLiteral("PASS (%1 checks, all required deps present)").arg(rep.size())
                                    : QStringLiteral("PASS (%1 checks; %2 required dep(s) missing: %3)")
                                          .arg(rep.size())
                                          .arg(missing.size())
                                          .arg(missing.join(QStringLiteral(", ")))));

        // Diagnostic log: four assertions, because each one fails on its own.
        // (1) the handler is installed and the ring receives, (2) redaction
        // actually removed a secret and the home path, (3) a log file exists
        // or the reason it does not is legitimate, (4) the crash report still
        // renders in the shape a user would paste.
        const double revBefore = logRevision();
        qWarning() << "smoke: log probe, token=smoketoken987 under" << QDir::homePath();
        // The log viewer's whole data path: the counter it polls moved, and
        // the text it shows carries the probe, redacted.
        const QString viewerText = recentLog();
        smokeLog(QStringLiteral("log viewer feed: %1")
                     .arg(!(logRevision() > revBefore)
                              ? QStringLiteral("FAIL (revision did not move)")
                          : !viewerText.contains(QStringLiteral("smoke: log probe"))
                              ? QStringLiteral("FAIL (probe line missing)")
                          : viewerText.contains(QStringLiteral("smoketoken987"))
                              ? QStringLiteral("FAIL (secret visible)")
                              : QStringLiteral("PASS")));
        const QString tail = DiagLog::recentLines(3);
        // The revision, not the line count: the ring holds 500 lines, so after
        // a long session (or a second F8) the count stays put while it records.
        const bool grew = logRevision() > revBefore;
        const bool clean = !tail.contains(QStringLiteral("smoketoken987"))
                           && !tail.contains(QDir::homePath());
        smokeLog(QStringLiteral("diagnostic log: %1")
                     .arg(!grew    ? QStringLiteral("FAIL (message handler is not recording)")
                          : !clean ? QStringLiteral("FAIL (a secret or the home path survived redaction)")
                                   : QStringLiteral("PASS (%1 lines buffered)")
                                         .arg(DiagLog::bufferedLineCount())));
        const QString lf = DiagLog::logFilePath();
        smokeLog(QStringLiteral("log file: %1")
                     .arg(lf.isEmpty()
                              ? QStringLiteral("SKIP (memory only - UNISIC_LOG=0 or the file could not be opened)")
                              : QStringLiteral("PASS (%1, %2 bytes)").arg(lf).arg(DiagLog::logFileSize())));
        {
            QTemporaryFile cf;
            bool ok = cf.open();
            if (ok) {
                CrashHandler::devWriteSyntheticReport(cf.handle(), SIGSEGV);
                cf.flush();
                cf.seek(0);
                const QString rep = QString::fromUtf8(cf.readAll());
                ok = rep.contains(QLatin1String("=== unisic crash report ==="))
                     && rep.contains(QLatin1String("SIGSEGV"))
                     && rep.contains(QLatin1String("backtrace"));
            }
            smokeLog(QStringLiteral("crash report: %1")
                         .arg(ok ? QStringLiteral("PASS (renders with signal and frames)")
                                 : QStringLiteral("FAIL (missing header, signal or backtrace)")));
        }

        // First-run welcome. The card itself is QML (the dev button shows it by
        // eye); what can silently break here is the one-shot LATCH — a settings
        // key that fails to persist would either re-show the card every launch
        // or hide it on a fresh install. Round-trip it through the real setter
        // and restore the user's value.
        {
            const bool original = m_settings->showWelcome();
            m_settings->setShowWelcome(false);
            const bool readFalse = !m_settings->showWelcome();
            m_settings->setShowWelcome(true);
            const bool readTrue = m_settings->showWelcome();
            m_settings->setShowWelcome(original);
            smokeLog(QStringLiteral("welcome screen: %1")
                         .arg(readFalse && readTrue
                                  ? QStringLiteral("PASS (one-shot latch round-trips; currently %1)")
                                        .arg(original ? QStringLiteral("pending") : QStringLiteral("seen"))
                                  : QStringLiteral("FAIL (showWelcome does not persist)")));
        }
        smokeNext();
    });

    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("hardware encoder: %1 (VAAPI=%2 NVENC=%3)")
                     .arg((m_vaapiAvailable || m_nvencAvailable) ? "PASS" : "SKIP")
                     .arg(m_vaapiAvailable ? "y" : "n", m_nvencAvailable ? "y" : "n"));
        smokeLog(QStringLiteral("encoder auto→%1 (nvenc works=%2, vaapi works=%3)")
                     .arg(m_recorder ? m_recorder->resolvedVideoEncoder() : QStringLiteral("?"),
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("nvenc")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("vaapi")) ? "y" : "n"));
        {
            static const QSet<QString> realtime{
                QStringLiteral("nvenc"), QStringLiteral("qsv"), QStringLiteral("amf"),
                QStringLiteral("mf"), QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
                QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf")};
            const QString encoder = m_recorder ? m_recorder->resolvedVideoEncoder()
                                               : QStringLiteral("?");
            smokeLog(QStringLiteral("fast save: %1 (setting=%2, encoder=%3)")
                         .arg(realtime.contains(encoder) ? QStringLiteral("eligible")
                                                         : QStringLiteral("lossless"),
                              m_settings->liveEncode() ? QStringLiteral("on") : QStringLiteral("off"),
                              encoder));
        }
        smokeLog(QStringLiteral("hardware encoders: qsv=%1 amf=%2 mf=%3 "
                                "hevc-nvenc=%4 hevc-qsv=%5 hevc-vaapi=%6")
                     .arg(FfmpegUtil::hardwareEncoderWorks(QStringLiteral("qsv")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("amf")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("mf")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("hevc-nvenc")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("hevc-qsv")) ? "y" : "n",
                          FfmpegUtil::hardwareEncoderWorks(QStringLiteral("hevc-vaapi")) ? "y" : "n"));
        {
            QString hevcEncoder;
            QString hevcDetail;
            const bool hevcOk = hevcEncodeCheck(
                m_recorder ? m_recorder->resolvedVideoEncoder()
                           : QStringLiteral("software"),
                &hevcEncoder, &hevcDetail);
            smokeLog(QStringLiteral("HEVC encode: %1 (encoder=%2, %3)")
                         .arg(hevcOk ? QStringLiteral("PASS")
                                     : (hevcDetail.startsWith(QLatin1String("SKIP"))
                                            ? QStringLiteral("SKIP")
                                            : QStringLiteral("FAIL")),
                              hevcEncoder, hevcDetail));
        }
        if (!perAppAudioAvailable())
            smokeLog(QStringLiteral("per-app audio: SKIP (%1)")
                         .arg(AudioCapture::backend() == QLatin1String("wasapi")
                                  ? QStringLiteral("needs Windows 10 2004+")
                                  : QStringLiteral("pw-dump/pw-record missing")));
        else
            smokeLog(QStringLiteral("per-app audio: PASS (%1 applications playing, %2 ticked)")
                         .arg(audioApplicationNodes().size())
                         .arg(m_settings->recordAppAudioApps().size()));
        if (!audioInputListAvailable())
            smokeLog(QStringLiteral("audio input devices: SKIP (pw-dump missing)"));
        else
            smokeLog(QStringLiteral("audio input devices: PASS (%1 sources)")
                         .arg(audioInputDevices().size()));
        const int segments = GifRecorder::replaySegmentCount(m_settings->instantReplaySeconds());
        smokeLog(QStringLiteral("instant replay ring: ")
                 + (segments >= 3 && segments <= 302
                        ? QStringLiteral("PASS (%1 bounded segments)").arg(segments)
                        : QStringLiteral("FAIL")));
        const bool trimTools = !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty()
                               && !QStandardPaths::findExecutable(QStringLiteral("ffprobe")).isEmpty();
        smokeLog(QStringLiteral("trim recording: %1, preview: %2").arg(
                 trimTools ? QStringLiteral("PASS (helpers found)")
                           : QStringLiteral("SKIP (ffmpeg/ffprobe missing)"),
                 capVideoPlayback() ? QStringLiteral("PASS (QtMultimedia)")
                                    : QStringLiteral("SKIP (no qt6-qtmultimedia)")));
        smokeNext();
    });

    // 1a2) trim cut: the saved file must hold the selection the window showed —
    // both ways of cutting — and the timeline must get its filmstrip/keyframes.
    m_smokeSteps.append([this] {
        trimCutCheck([this](const QString &result) {
            smokeLog(QStringLiteral("trim cut: ") + result);
            smokeNext();
        });
    });

    // 1a3) recording pause: excising a known pause span from a clip must drop its
    // duration by that span (the real filtergraph a paused recording runs).
    m_smokeSteps.append([this] {
        pauseExciseCheck([this](const QString &result) {
            smokeLog(QStringLiteral("recording pause excise: ") + result);
            smokeNext();
        });
    });

    // 1a4) recording quality + separate audio tracks: the percent the user sets
    // must reach ffmpeg as the same CRF an old config encoded at, and both named
    // audio tracks must survive the excise and the final MP4 conversion.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("video quality scale: ") + videoQualityCheck());
        audioTracksCheck([this](const QString &result) {
            smokeLog(QStringLiteral("separate audio tracks: ") + result);
            smokeNext();
        });
    });

    // 1a5) trimmer audio edit: a per-track mute/volume export must keep exactly
    // the surviving track next to the stream-copied video.
    m_smokeSteps.append([this] {
        trimAudioCheck([this](const QString &result) {
            smokeLog(QStringLiteral("trim audio edit: ") + result);
            smokeNext();
        });
    });

    // 1a6) live audio: what a recording with system audio and the microphone
    // on actually reads, one second of each.
    m_smokeSteps.append([this] {
        audioCaptureCheck([this](const QString &result) {
            smokeLog(QStringLiteral("audio capture: ") + result);
            smokeNext();
        });
    });

    // 1b) record border: flash the region frame on whichever host this
    // compositor uses (layer-shell / KWin fullscreen fallback / X11 /
    // XWayland helper) and take it down again.
    m_smokeSteps.append([this] {
        if (!capRecordBorder()) {
            smokeLog(QStringLiteral("record border: SKIP (no layer-shell/KWin/XWayland)"));
            smokeNext();
            return;
        }
        QScreen *screen = QGuiApplication::primaryScreen();
        if (!screen) {
            smokeLog(QStringLiteral("record border: FAIL (no screen)"));
            smokeNext();
            return;
        }
        const qreal dpr = screen->devicePixelRatio() > 0 ? screen->devicePixelRatio() : 1.0;
        const int pw = qRound(screen->geometry().width() * dpr);
        const int ph = qRound(screen->geometry().height() * dpr);
        showRecordBorder(QRect(pw * 3 / 10, ph * 3 / 10, pw * 2 / 5, ph * 2 / 5), screen);
        const bool up = m_recordBorderWindow || m_recordBorderHelper;
        const bool helper = m_recordBorderHelper != nullptr;
        QTimer::singleShot(1200, this, [this, up, helper] {
            if (!recording())
                hideRecordBorder();
            smokeLog(QStringLiteral("record border (%1): %2")
                         .arg(helper ? QStringLiteral("xwayland helper")
                              : m_layerShellAvailable ? QStringLiteral("layer-shell")
                                                      : QStringLiteral("fullscreen window"),
                              up ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
            smokeNext();
        });
    });

    // 1c) KDE notification inhibition is an async D-Bus capability. Exercise
    // the real acquire/release pair, then continue without keeping DND active.
    m_smokeSteps.append([this] {
        if (!capDoNotDisturb()) {
            smokeLog(QStringLiteral("do not disturb: SKIP (not KDE)"));
            smokeNext();
            return;
        }
        m_dnd->acquire();
        QTimer::singleShot(500, this, [this] {
            const bool active = m_dnd->active();
            m_dnd->release();
            smokeLog(QStringLiteral("do not disturb: ")
                     + (active ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
            smokeNext();
        });
    });

    // 2) real fullscreen capture -> save -> history
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("capture (fullscreen)…"));
        m_capture->captureWorkspace([this](const QImage &img, const QString &err) {
            if (!err.isEmpty())
                smokeLog(QStringLiteral("  capture: FAIL (%1)").arg(err));
            else if (img.isNull())
                smokeLog(QStringLiteral("  capture: FAIL (null image)"));
            else {
                smokeLog(QStringLiteral("  capture: PASS (%1x%2)").arg(img.width()).arg(img.height()));
                const QString p = saveImageAuto(img, QStringLiteral("smoketest.png"));
                if (!p.isEmpty())
                    m_history->addEntry(p, img, QStringLiteral("image"));
                smokeLog(QStringLiteral("  save + history: ") + (p.isEmpty() ? QStringLiteral("FAIL") : QStringLiteral("PASS")));
            }
            smokeNext();
        });
    });

    // 2b) single screen under the cursor (KWin CaptureActiveScreen / portal
    // crop fallback). Asserts it returns ONE screen, not the workspace.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("capture (screen under cursor)…"));
        QScreen *hint = QGuiApplication::screenAt(QCursor::pos());
        if (!hint)
            hint = QGuiApplication::primaryScreen();
        m_capture->captureActiveScreen(hint, [this](const QImage &img, const QString &err) {
            if (!err.isEmpty())
                smokeLog(QStringLiteral("  screen capture: FAIL (%1)").arg(err));
            else if (img.isNull())
                smokeLog(QStringLiteral("  screen capture: FAIL (null image)"));
            else {
                // One screen's capture must not be the whole workspace (only
                // meaningful on a multi-monitor layout). AREA, not width: two
                // 4K monitors stacked vertically share the same width, so a
                // width comparison called a correct single-screen capture
                // "workspace-sized" (first real F8 run on this desktop).
                QRect workspace;
                for (QScreen *s : QGuiApplication::screens())
                    workspace = workspace.united(s->geometry());
                const qreal dpr = qMax<qreal>(1.0, img.devicePixelRatio());
                const qreal shotArea = (img.width() / dpr) * (img.height() / dpr);
                const qreal workspaceArea = qreal(workspace.width()) * qreal(workspace.height());
                const bool single = QGuiApplication::screens().size() < 2
                                    || shotArea < workspaceArea;
                smokeLog(QStringLiteral("  screen capture: %1 (%2x%3, workspace %4x%5)")
                             .arg(single ? QStringLiteral("PASS")
                                         : QStringLiteral("FAIL (workspace-sized)"))
                             .arg(img.width()).arg(img.height())
                             .arg(workspace.width()).arg(workspace.height()));
            }
            smokeNext();
        });
    });

    // 2c) re-capture last region: parse the stored rect, capture its screen and
    // crop — the same math recaptureLastRegion() runs, without the after-capture
    // pipeline (no save/notification side effects in a smoke run).
    m_smokeSteps.append([this] {
        const QString stored = m_settings->lastCaptureRegion();
        const int bar = stored.indexOf(QLatin1Char('|'));
        const QStringList parts = stored.mid(bar + 1).split(QLatin1Char(','));
        if (bar <= 0 || parts.size() != 4) {
            smokeLog(QStringLiteral("re-capture region: SKIP (no region stored - take a region shot first)"));
            smokeNext();
            return;
        }
        QScreen *target = nullptr;
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == stored.left(bar)) { target = s; break; }
        if (!target) {
            smokeLog(QStringLiteral("re-capture region: SKIP (screen \"%1\" not connected)").arg(stored.left(bar)));
            smokeNext();
            return;
        }
        const QRect rect(parts[0].toInt(), parts[1].toInt(), parts[2].toInt(), parts[3].toInt());
        smokeLog(QStringLiteral("re-capture region…"));
        m_capture->captureScreen(target, [this, target, rect](const QImage &img, const QString &err) {
            if (!err.isEmpty() || img.isNull()) {
                smokeLog(QStringLiteral("  re-capture: FAIL (%1)").arg(err.isEmpty() ? QStringLiteral("null image") : err));
            } else {
                const double s = double(img.width()) / target->geometry().width();
                const QRect crop = QRectF(rect.x() * s, rect.y() * s, rect.width() * s, rect.height() * s)
                                       .toAlignedRect().intersected(img.rect());
                smokeLog(QStringLiteral("  re-capture: %1 (stored %2x%3 -> crop %4x%5)")
                             .arg(crop.width() > 1 && crop.height() > 1 ? QStringLiteral("PASS")
                                                                       : QStringLiteral("FAIL (rect off-screen)"))
                             .arg(rect.width()).arg(rect.height())
                             .arg(crop.width()).arg(crop.height()));
            }
            smokeNext();
        });
    });

    // 2d) keystroke badge (pure render check; libinput access is reported
    // separately as a capability, not failed here).
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("keystroke badge: ") + keystrokeBadgeCheck());
        smokeLog(QStringLiteral("keystroke capture access: ")
                 + (keystrokeCaptureBlockedReason().isEmpty()
                        ? QStringLiteral("PASS (input devices readable)")
                        : QStringLiteral("SKIP (%1)").arg(keystrokeCaptureBlockedReason())));
        // The Settings row offers its fix button off this string, and it must be
        // offered ONLY where joining the input group would help. A working setup
        // has nothing to fix; getting this wrong sends the user to run a pointless
        // sudo command, which is exactly the kind of advice a tool must not give.
        const bool fixOffered = !inputAccessFixCommand().isEmpty();
        const bool fixWanted = InputPermission::probe() == InputPermission::NoPermission;
        smokeLog(QStringLiteral("input access fix hint: ")
                 + (fixOffered == fixWanted
                        ? QStringLiteral("PASS (%1)").arg(fixOffered
                                                              ? inputAccessFixCommand()
                                                              : QStringLiteral("nothing to fix"))
                        : QStringLiteral("FAIL (offered=%1, wanted=%2)")
                              .arg(fixOffered).arg(fixWanted)));
        smokeNext();
    });

    // 2e) community themes: schema + live themes-folder round-trip.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("custom themes: ") + customThemeCheck());
        smokeNext();
    });

    // 2f) a settings text field can be left again. Before the editor opens:
    // the editor takes the focus, and KWin need not hand it back to the main
    // window, which left this check a SKIP on most runs.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("leave filename field: ") + leaveFieldCheck(mainWindow()));
        smokeNext();
    });

    // 3) post-capture editor open
    m_smokeSteps.append([this] {
        const int before = m_editorWindows;
        // Big enough to overflow the view at the zoom check's largest zoom,
        // which the pan half needs.
        openEditor(devTestImage());
        smokeLog(QStringLiteral("editor open: ") + (m_editorWindows > before
                 ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        const QPointer<QQuickWindow> win = m_editorWindows > before && !m_smokeWindows.isEmpty()
                                               ? m_smokeWindows.last().data() : nullptr;
        whenLaidOut(win, this, [this, win] {
            smokeLog(QStringLiteral("editor zoom control: ") + editorZoomCheck(win));
            smokeNext();
        });
    });

    // 3b) edit an existing capture from history (overwrite editor path)
    m_smokeSteps.append([this] {
        const QString p = saveImageAuto(devTestImage(), QStringLiteral("smoketest-edit.png"));
        if (p.isEmpty()) {
            smokeLog(QStringLiteral("edit from history: FAIL (couldn't save source)"));
            smokeNext();
            return;
        }
        m_history->addEntry(p, devTestImage(), QStringLiteral("image"));
        const int before = m_editorWindows;
        editFromHistory(p);
        smokeLog(QStringLiteral("edit from history: ") + (m_editorWindows > before
                 ? QStringLiteral("PASS (overwrite editor)") : QStringLiteral("FAIL")));
        smokeNext();
    });

    // 3b2) drag and drop import: the router behind the main window's DropArea.
    // The drag itself cannot be synthesized here, so what is asserted is where
    // each payload LANDS - and that nothing is refused silently.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("drop import: ") + importDropCheck());
        smokeNext();
    });

    // 3b3) Ctrl+V import in the main window (pixels -> a new editor document,
    // a copied file -> the same router, anything else -> refused out loud).
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("paste import: ") + clipboardImportCheck());
        smokeNext();
    });

    // 3c) copy last capture — seed a known image, invoke, clipboard must fill.
    m_smokeSteps.append([this] {
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        devTestImage().save(&buf, "PNG");
        m_lastCaptureData = png;
        copyLastCapture();
        smokeLog(QStringLiteral("copy last capture: ")
                 + (QGuiApplication::clipboard()->image().isNull()
                        ? QStringLiteral("FAIL (clipboard empty)")
                        : QStringLiteral("PASS")));
        smokeNext();
    });

    // 3c2) KDE clipboard-history hint — the offer must carry
    // x-kde-force-image-copy or Klipper never records the image (issue #51).
    m_smokeSteps.append([this] {
        copyImageToClipboard(devTestImage());
        smokeLog(QStringLiteral("clipboard history hint: ") + clipboardHistoryHintCheck());
        smokeNext();
    });

    // 3c3) a finished recording lands on the clipboard as its file.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("copy recording file: ") + copyFileCheck());
        smokeNext();
    });

    // 3d) floating preview window (pin/opacity/drag)
    m_smokeSteps.append([this] {
        const bool ok = openPreview(devTestImage());
        smokeLog(QStringLiteral("preview window: ") + (ok
                 ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        smokeNext();
    });

    // 3d2) preview dropped onto another monitor re-maps there (layer-shell)
    m_smokeSteps.append([this] {
        previewHopCheck([this](const QString &result) {
            smokeLog(QStringLiteral("preview screen hop: ") + result);
            smokeNext();
        });
    });

    // 3e) history favorite round-trip (star -> role reads back -> unstar)
    m_smokeSteps.append([this] {
        m_history->addEntry(QString(), devTestImage(), QStringLiteral("image"));
        m_history->setFavorite(0, true);
        const bool fav = m_history->data(m_history->index(0), HistoryStore::FavoriteRole).toBool();
        smokeLog(QStringLiteral("history favorite: ") + (fav ? QStringLiteral("PASS")
                                                             : QStringLiteral("FAIL")));
        m_history->setFavorite(0, false);
        smokeNext();
    });


    // 3e3) alternate hotkeys: multi-binding round-trip on a scratch action.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("alternate hotkeys: ") + altHotkeysCheck());
        smokeNext();
    });

    // 3e3b) text annotations: multi-line + styling must render into the composite.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("text render: ") + textRenderCheck());
        smokeNext();
    });

    // 3e3d) Ctrl+V text/image annotations — retained in the exported composite.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("clipboard paste: ") + clipboardPasteCheck());
        smokeNext();
    });

    // 3e3e) capture delay uses the real one-shot timer without opening a
    // portal dialog. The lower bound leaves scheduling jitter room while still
    // proving that a CLI-style override was not executed immediately.
    m_smokeSteps.append([this] {
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        setNextCaptureDelayMs(1100);
        withDelay([this, elapsed] {
            smokeLog(QStringLiteral("capture delay: ")
                     + (elapsed->elapsed() >= 1000 ? QStringLiteral("PASS")
                                                    : QStringLiteral("FAIL (fired early)")));
            smokeNext();
        });
    });

    // 3e3ef) The window we hide so it stays out of the shot has to come back.
    // Real hide/show against the compositor, not a flag check - the whole point
    // is the round trip, and a window left down is worse than one in the frame.
    m_smokeSteps.append([this] {
        hideOnCaptureCheck([this](const QString &r) {
            smokeLog(QStringLiteral("hide while capturing: ") + r);
            smokeNext();
        });
    });

    // 3e3ga) Text watermark is a one-shot image-pixel export pass; it must
    // retain dimensions so every independent after-capture consumer agrees.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("watermark: ") + watermarkCheck(m_settings));
        smokeLog(QStringLiteral("watermark preview: ") + watermarkPreviewCheck());
        smokeNext();
    });

    // 3e3gb) Callout stays an ordinary vector annotation: no extra canvas
    // buffer, its tail must survive the image-space composite, and it holds
    // its own text (typed in place, growing the bubble on every keystroke, not
    // a Text annotation laid on top).
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("callout: ") + calloutCheck());
        smokeNext();
    });

    // 3e3h) Shift snaps geometry to a grid and constrains line angles/ratios.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("shift snap: ") + shiftSnapCheck());
        smokeNext();
    });

    // 3e3h2) Shift/Ctrl + click with the pen joins the last stroke with a line.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("pen line click: ") + penLineCheck());
        smokeNext();
    });

    // 3e3i) QR generation reuses the zxing-cpp already linked in for decoding.
    // Keep the smoke path offline and bounded to a tiny matrix.
    m_smokeSteps.append([this] {
        const QImage qr = qrPreviewImage(QStringLiteral("https://example.invalid/unisic-smoke"));
        smokeLog(QStringLiteral("QR preview: ")
                 + (!qr.isNull() && qr.size() == QSize(360, 360)
                        ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        smokeNext();
    });

    // 3e3i2) Upload a file / the clipboard / QR of copied text: routing only,
    // nothing leaves the machine.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("share sources: ") + shareSourcesCheck(this));
        smokeNext();
    });

    // 3e3i3) Shorten the link (is.gd, TinyURL): answers parsed offline, no request.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("link shortener: ") + shortenReplyCheck());
        smokeLog(QStringLiteral("print layout: ") + printCheck());
        smokeLog(QStringLiteral("trash after upload: ") + trashAfterUploadCheck());
        smokeLog(QStringLiteral("watched folder: ") + watchFolderCheck());
        smokeNext();
    });

    // 3e3i4) Background removal, the one optional feature: SKIP when the
    // runtime or the model is missing, otherwise a real run on a synthetic
    // picture (seconds of CPU, about 2 GB at the peak).
    m_smokeSteps.append([this] {
        backgroundRemovalCheck([this](const QString &r) {
            smokeLog(QStringLiteral("background removal: ") + r);
            smokeNext();
        });
    });

    // 3e3j) A helper program that never exits must not hold the after-capture
    // pipeline open forever. Real child process, real ceiling, real kill.
    m_smokeSteps.append([this] {
        externalActionTimeoutCheck([this](const QString &r) {
            smokeLog(QStringLiteral("external action timeout: ") + r);
            smokeNext();
        });
    });

    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("external action: ") + externalActionCheck());
        const CaptureTask task = taskFromId(QStringLiteral("all"));
        smokeLog(QStringLiteral("task preset: ")
                 + (task.active && task.upload && task.copy && task.save && task.edit
                        ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        QTemporaryDir dir;
        const QString cliPath = dir.isValid()
                                    ? saveImageTo(devTestImage(), dir.path(),
                                                  QStringLiteral("cli-smoke.png"))
                                    : QString();
        smokeLog(QStringLiteral("CLI output format: ")
                 + (!cliPath.isEmpty() && QImageReader(cliPath).format().toLower() == "png"
                        ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        smokeLog(QStringLiteral("measure: ") + measureToolsCheck());
        smokeNext();
    });

    // 3e3c) editable shapes: select / restyle / move / undo round-trip.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("shape edit: ") + shapeEditCheck());
        smokeNext();
    });

    // 3e3d) magnifier: a synthetic drag places a 2x loupe centred on the source.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("magnifier: ") + magnifyCheck());
        smokeLog(QStringLiteral("spotlight: ") + spotlightCheck());
        smokeLog(QStringLiteral("image transform: ") + imageTransformCheck());
        smokeLog(QStringLiteral("cut out: ") + cutOutCheck());
        smokeLog(QStringLiteral("stickers: ") + stickerCheck());
        smokeNext();
    });

    // 3e3d2) eyedropper: a click adopts the pixel colour under the cursor.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("eyedropper: ") + eyedropperCheck());
        smokeNext();
    });

    // 3e3d3) ZIP export: archive two fixture PNGs and confirm the zip lands.
    // The second name is non-ASCII: the archive must carry it as UTF-8.
    m_smokeSteps.append([this] {
        if (!zipUnavailableReason().isEmpty()) {
            smokeLog(QStringLiteral("zip export: SKIP (zip not installed)"));
            smokeNext();
            return;
        }
        const QString dir = QDir::tempPath();
        QStringList files;
        for (int i = 1; i <= 2; ++i) {
            QImage im(48, 48, QImage::Format_ARGB32);
            im.fill(i == 1 ? Qt::green : Qt::magenta);
            const QString p = dir + QStringLiteral("/unisic-smoke-zip-%1.png")
                                        .arg(i == 1 ? QStringLiteral("1") : QStringLiteral("żółw"));
            im.save(p, "PNG");
            files << p;
        }
        const QString dest = dir + QStringLiteral("/unisic-smoke-zip.zip");
        exportFilesToZip(files, dest, [this, files, dest](bool ok, const QString &msg) {
            QString verdict = QStringLiteral("FAIL (%1)").arg(msg);
            if (ok) {
                QStringList names;
                for (const QString &f : files)
                    names << QFileInfo(f).fileName();
                bool utf8Flag = false;
                const QString wrong = zipEntriesCheck(dest, names, &utf8Flag);
                verdict = wrong.isEmpty()
                              ? QStringLiteral("PASS (%1 entries, UTF-8 name flag: %2)")
                                    .arg(names.size())
                                    .arg(utf8Flag ? QStringLiteral("yes") : QStringLiteral("no"))
                              : QStringLiteral("FAIL (%1)").arg(wrong);
            }
            smokeLog(QStringLiteral("zip export: ") + verdict);
            for (const QString &f : files)
                QFile::remove(f);
            QFile::remove(dest);
            smokeNext();
        });
    });

    // 3e3e) pixel loupe: hover placement, edge flip, scroll zoom + collapse.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("pixel loupe: ") + pixelLoupeCheck());
        smokeNext();
    });

    // 3e4) capture sound: a player must exist and the WAV must extract.
    m_smokeSteps.append([this] {
        if (!soundPlayerPresent()) {
            smokeLog(QStringLiteral("capture sound: SKIP (no pw-play/paplay/aplay)"));
        } else {
            const QString id = m_settings->captureSound();
            const QString source = (id == QLatin1String("off") || bundledSoundIds().contains(id))
                                       ? QStringLiteral("bundled")
                                       : QStringLiteral("custom");
            playCaptureSound();
            smokeLog(QStringLiteral("capture sound: PASS (played '%1', %2)").arg(id, source));
        }
        smokeNext();
    });

    // 3e5) recording sound: same player requirement, separate setting/cue.
    m_smokeSteps.append([this] {
        if (!soundPlayerPresent()) {
            smokeLog(QStringLiteral("recording sound: SKIP (no pw-play/paplay/aplay)"));
        } else {
            const QString id = m_settings->recordingSound();
            const QString source = (id == QLatin1String("off") || bundledSoundIds().contains(id))
                                       ? QStringLiteral("bundled")
                                       : QStringLiteral("custom");
            playRecordingSound();
            smokeLog(QStringLiteral("recording sound: PASS (played '%1', %2)").arg(id, source));
        }
        smokeNext();
    });

    // 3e5b) trash sound: fixed cue — the qrc WAV must extract and play.
    m_smokeSteps.append([this] {
        if (!soundPlayerPresent()) {
            smokeLog(QStringLiteral("trash sound: SKIP (no pw-play/paplay/aplay)"));
        } else {
            playTrashSound();
            smokeLog(QStringLiteral("trash sound: PASS (played fixed 'trash' cue)"));
        }
        smokeNext();
    });

    // 3e6) capture-on-release: synthetic drag confirms once; toggle off = never.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("capture on release: ") + captureOnReleaseCheck());
        smokeNext();
    });

    // 3e7) overlay mode identity: every capture purpose has its own name for
    // the overlay to show, and the badge preference round-trips.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("overlay mode badge: ") + overlayModeCheck(settings()));
        smokeNext();
    });

    // 3e8) the overlay preview in Settings: an entry per capture purpose and a
    // toolbar that survives the clamp in every configured position.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("overlay preview: ") + overlayPreviewCheck());
        smokeNext();
    });

    // 3f0) OCR auto language: the tessdata scan enumerates installed langpacks
    // and the effective spec is non-empty (auto-detected list or manual spec).
    m_smokeSteps.append([this] {
        const QString detected = OcrEngine::detectedLanguages();
        const QString effective = effectiveOcrLanguages();
        // Also pin the script→langpack narrowing (deterministic, no OSD data):
        // a distinct script → its pack + eng; Latin/Cyrillic → keep the full set.
        const QString av = QStringLiteral("eng+pol+ara+jpn");
        const bool mapOk =
            OcrEngine::languagesForScript(QStringLiteral("Arabic"), av) == QLatin1String("eng+ara")
            && OcrEngine::languagesForScript(QStringLiteral("Japanese"), av) == QLatin1String("eng+jpn")
            && OcrEngine::languagesForScript(QStringLiteral("Latin"), av).isEmpty()
            && OcrEngine::languagesForScript(QStringLiteral("Cyrillic"), av).isEmpty();
        if (effective.isEmpty() || !mapOk)
            smokeLog(QStringLiteral("ocr auto language: FAIL (%1)")
                         .arg(effective.isEmpty() ? QStringLiteral("empty spec")
                                                  : QStringLiteral("script map")));
        else
            smokeLog(QStringLiteral("ocr auto language: PASS (installed: %1; using: %2; script detect: %3)")
                         .arg(detected.isEmpty() ? QStringLiteral("none") : detected, effective,
                              OcrEngine::scriptDetectionAvailable() ? QStringLiteral("OSD")
                                                                    : QStringLiteral("load-all (no osd pack)")));
        smokeNext();
    });

    // 3f) OCR recognition — a real tesseract run on a rendered known token
    // (digits: language-neutral, works with any installed traineddata).
    m_smokeSteps.append([this] {
        QImage t(320, 120, QImage::Format_ARGB32);
        t.fill(Qt::white);
        {
            QPainter p(&t);
            p.setPen(Qt::black);
            QFont f;
            f.setPixelSize(64);
            f.setBold(true);
            p.setFont(f);
            p.drawText(t.rect(), Qt::AlignCenter, QStringLiteral("1234"));
        }
        m_ocr->recognize(t, effectiveOcrLanguages(), m_settings->ocrAutoLanguage(), [this](const QString &text, const QString &err) {
            if (!err.isEmpty())
                smokeLog(QStringLiteral("ocr recognize: FAIL (%1)").arg(err));
            else if (text.contains(QLatin1String("1234")))
                smokeLog(QStringLiteral("ocr recognize: PASS"));
            else
                smokeLog(QStringLiteral("ocr recognize: FAIL (got '%1')").arg(text.simplified()));
            smokeNext();
        });
    });

    // 3f1a) UI translations: the bundled .qm loads and a known string translates.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("language: ") + languageCheck());
        smokeNext();
    });

    // 3f2) OCR word boxes — the selectable-text overlay's data source.
    m_smokeSteps.append([this] {
        ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
            if (!err.isEmpty())
                smokeLog(QStringLiteral("ocr boxes: FAIL (%1)").arg(err));
            else if (words.size() >= 4)
                smokeLog(QStringLiteral("ocr boxes: PASS (%1 glyphs)").arg(words.size()));
            else
                smokeLog(QStringLiteral("ocr boxes: FAIL (%1 glyphs)").arg(words.size()));
            smokeNext();
        });
    });

    // 3f3) OCR selected text → permanent highlight/redaction annotations.
    m_smokeSteps.append([this] {
        ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
            smokeLog(!err.isEmpty() ? QStringLiteral("ocr highlight + redact: FAIL (%1)").arg(err)
                                     : QStringLiteral("ocr highlight + redact: ") + ocrHighlightCheck(words));
            smokeNext();
        });
    });

    // 3f3b) PaddleOCR: the bundled PP-OCRv6 tiny pair means this runs on a clean
    // profile now; only a missing ONNX Runtime skips it. The language map is
    // read for the tier that actually runs, because tiny cannot read Japanese:
    // "jpn" must route to Tesseract until Small or Medium is downloaded.
    m_smokeSteps.append([this] {
        PaddleOcr *paddle = m_ocr->paddle();
        if (!paddle) {
            smokeLog(QStringLiteral("paddleocr: SKIP (not built)"));
            smokeNext();
            return;
        }
        const QString running = paddle->effectiveTier();
        if (running.isEmpty()) {
            smokeLog(QStringLiteral("paddleocr: SKIP (no model)"));
            smokeNext();
            return;
        }
        const bool japanese = PaddleOcr::tierReadsJapanese(running);
        const bool mapOk = paddle->supportsLanguages(QStringLiteral("eng"), false)
                           && paddle->supportsLanguages(QStringLiteral("jpn"), false) == japanese
                           && paddle->supportsLanguages(QStringLiteral("chi_sim+jpn"), false) == japanese
                           && !paddle->supportsLanguages(QStringLiteral("rus"), false)
                           && !paddle->supportsLanguages(QStringLiteral("ara"), false)
                           && paddle->supportsLanguages(QString(), true);
        if (!paddle->ready()) {
            smokeLog(QStringLiteral("paddleocr: SKIP (no ONNX Runtime; script map %1)")
                         .arg(mapOk ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
            smokeNext();
            return;
        }
        paddle->recognizeBoxes(ocrBoxTestImage(), [this, mapOk, running](const QVector<OcrWord> &words, const QString &err) {
            if (!err.isEmpty())
                smokeLog(QStringLiteral("paddleocr: FAIL (%1)").arg(err));
            else
                smokeLog(QStringLiteral("paddleocr: %1 (%2 glyphs; script map %3; %4 in use)")
                             .arg(words.size() >= 4 ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                             .arg(words.size())
                             .arg(mapOk ? QStringLiteral("PASS") : QStringLiteral("FAIL"), running));
            smokeNext();
        });
    });

    // 3f3b2) PP-OCRv5 script routing, and the full det + script-rec pipeline
    // when at least one script model is installed. A clean profile has none, so
    // the routing/state half still runs and the read half is skipped.
    m_smokeSteps.append([this] {
        PaddleOcr *paddle = m_ocr->paddle();
        if (!paddle) {
            smokeLog(QStringLiteral("ocr scripts: SKIP (not built)"));
            smokeNext();
            return;
        }
        const bool routes = PaddleOcr::scriptForTesseractLanguages(QStringLiteral("kor"))
                                == QStringLiteral("korean")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("ara+fas"))
                                   == QStringLiteral("arabic")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("rus+ukr"))
                                   == QStringLiteral("cyrillic")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("hin"))
                                   == QStringLiteral("devanagari")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tam"))
                                   == QStringLiteral("tamil")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tel"))
                                   == QStringLiteral("telugu")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("tha"))
                                   == QStringLiteral("thai")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("ell"))
                                   == QStringLiteral("greek")
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("kor+jpn"))
                                   .isEmpty()
                            && PaddleOcr::scriptForTesseractLanguages(QStringLiteral("heb"))
                                   .isEmpty();
        const QVariantList states = paddle->scriptStates();
        QString installed;
        for (const QVariant &v : states) {
            if (v.toMap().value(QStringLiteral("state")).toString()
                == QLatin1String("downloaded")) {
                installed = v.toMap().value(QStringLiteral("id")).toString();
                break;
            }
        }
        if (!routes || states.size() != 8) {
            smokeLog(QStringLiteral("ocr scripts: FAIL (routing or state table)"));
            smokeNext();
            return;
        }
        if (installed.isEmpty()) {
            smokeLog(QStringLiteral("ocr scripts: PASS (routing; no script model installed)"));
            smokeNext();
            return;
        }
        if (!paddle->ready()) {
            smokeLog(QStringLiteral("ocr scripts: PASS (routing), SKIP (no ONNX Runtime; %1)")
                         .arg(installed));
            smokeNext();
            return;
        }
        paddle->recognizeScriptBoxes(
            ocrBoxTestImage(), installed,
            [this, installed](const QVector<OcrWord> &words, const QString &err) {
                if (!err.isEmpty()) {
                    smokeLog(QStringLiteral("ocr scripts: FAIL (%1)").arg(err));
                } else {
                    smokeLog(QStringLiteral("ocr scripts: %1 (%2, %3 glyphs)")
                                 .arg(words.size() >= 4 ? QStringLiteral("PASS")
                                                        : QStringLiteral("FAIL"),
                                      installed)
                                 .arg(words.size()));
                }
                smokeNext();
            });
    });

    // 3f3c) OCR result model: the result window's text and line ranges must
    // describe the same string. Runs on the digit fixture; no window is shown
    // here (the Developer button opens it), so the smoke pass does not leave a
    // top-level window behind.
    m_smokeSteps.append([this] {
        const QImage image = ocrBoxTestImage();
        ocrBoxes(image, [this, image](const QVector<OcrWord> &words, const QString &err) {
            if (!err.isEmpty() || words.isEmpty()) {
                smokeLog(QStringLiteral("ocr result: FAIL (%1)")
                             .arg(err.isEmpty() ? QStringLiteral("no text") : err));
                smokeNext();
                return;
            }
            m_ocrResult->setResult(image, words, QString());
            const QVariantList lines = m_ocrResult->lines();
            const QString text = m_ocrResult->text();
            bool ok = !lines.isEmpty() && !text.isEmpty();
            for (const QVariant &v : lines) {
                const QVariantMap line = v.toMap();
                const int start = line.value(QStringLiteral("start")).toInt();
                const int length = line.value(QStringLiteral("length")).toInt();
                if (start < 0 || length <= 0 || start + length > text.size()
                    || text.mid(start, length) != line.value(QStringLiteral("text")).toString()) {
                    ok = false;
                    break;
                }
            }
            smokeLog(QStringLiteral("ocr result: %1 (%2 lines)")
                         .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                         .arg(lines.size()));
            smokeNext();
        });
    });

    // 3f3d) Translation plumbing: OpenAI-compatible URL shapes, prompt and
    // response/error parsing. No endpoint is contacted.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation: ") + translationCheck());
        smokeNext();
    });

    // 3f3e) Translation over the picture: the per-line map the result window
    // overlays must index the joined translation and pick readable colours.
    // Synthetic image, so this step needs no OCR and no panel.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation overlay: ") + translationOverlayCheck());
        smokeNext();
    });

    // 3f3e1) Selection, token budget and streaming: the M3 paths. The local
    // mock endpoint makes the SSE and buffered-fallback half real without
    // touching a configured service or the network.
    m_smokeSteps.append([this] {
        translationStreamCheck(this, [this](const QString &verdict) {
            smokeLog(QStringLiteral("translation stream: ") + verdict);
            smokeNext();
        });
    });

    // 3f3e1a) Test connection (M4 T4.1): one small request with the configured
    // shape, the service's error verbatim, and the hard timeout. A local mock
    // answers, rejects and stalls, so no configured endpoint is touched.
    m_smokeSteps.append([this] {
        translationConnectionCheck(this, [this](const QString &verdict) {
            smokeLog(QStringLiteral("translation connection: ") + verdict);
            smokeNext();
        });
    });

    // 3f3e1b) First-send privacy (M4 T4.3): local addresses never ask, every
    // other host is asked for and named in the notice.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation privacy: ") + translationPrivacyCheck());
        smokeNext();
    });

    // 3f3e1c) Multi-select and word translation (M4.5): the line-box set, the
    // whole-line/partial decision and the exact-text prompt. No endpoint.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation selection: ") + translationSelectionCheck());
        smokeNext();
    });

    // 3f3e1d) Word and partial-line overlay (M4.6): the glyph index, the
    // in-place screen-only cover, the callout fallback and the single-line
    // rule. No endpoint: the preview seam applies fixed answers.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation partial overlay: ")
                 + translationPartialOverlayCheck());
        smokeNext();
    });

    // 3f3e2) The result window's picture: the composite Save, Copy image and
    // Edit in editor hand over is the capture's own resolution, the cover text
    // uses the one fitted size, a click still finds its line, the overshoot
    // stops at the next column, and the RTL/overflow flags ride along.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("ocr result image: ") + ocrResultImageCheck());
        smokeNext();
    });

    // 3f3e3) The one-shot capture entries: the action names, the consume-once
    // latch and the Translation-layer request. No overlay, no endpoint.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("ocr action: ") + captureActionCheck(m_ocrResult));
        smokeNext();
    });

    // 3f3e4) The translation setup gate the chip, the editor button and the
    // window's standing line share, plus the text condition. No request.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation action: ")
                 + translationActionCheck(m_ocrResult, m_settings));
        smokeNext();
    });

    // 3f3e5) The built-in engine with a real pack: the seam, the direction,
    // and one decode. SKIP when no pack is installed.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation local: ") + translationLocalCheck(m_settings));
        smokeNext();
    });

    // 3f3e6) A missing pack names itself and its size, and no endpoint is
    // contacted. Uses a temporary empty root, so it never depends on the
    // user's installed models.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation missing model: ")
                 + translationMissingModelCheck(m_settings));
        smokeNext();
    });

    // 3f3e7) Cancel a real HTTP transfer against a local stalling server; the
    // .part has to survive for the resume path.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation download cancel: ")
                 + translationDownloadCancelCheck());
        smokeNext();
    });

    // 3f3e8) The engine preference really chooses the backend it names.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("translation engine switch: ")
                 + translationEngineSwitchCheck(m_settings));
        smokeNext();
    });

    // 3f4) Auto-redact: pattern → redaction bars with no selection made.
    m_smokeSteps.append([this] {
        ocrBoxes(ocrBoxTestImage(), [this](const QVector<OcrWord> &words, const QString &err) {
            smokeLog(!err.isEmpty() ? QStringLiteral("auto-redact pattern: FAIL (%1)").arg(err)
                                     : QStringLiteral("auto-redact pattern: ") + ocrRedactPatternCheck(words));
            smokeNext();
        });
    });

    // 3f6) Recording cursor overlay — pointer/halo/ripple compositing.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("cursor overlay: ") + cursorOverlayCheck());
        smokeNext();
    });

    // 3f5) Annotation style presets — the JSON-in-a-settings-key storage.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("style presets: ") + stylePresetsCheck(m_settings));
        smokeNext();
    });

    // 4) short GIF recording (fullscreen, ~3s, auto-stop)
    m_smokeSteps.append([this] {
        if (!recordingAvailable()) {
            smokeLog(QStringLiteral("recording: SKIP"));
            smokeNext();
            return;
        }
        smokeLog(QStringLiteral("recording (GIF fullscreen, ~3s)…"));
        // `live` dies with THIS smoke recording: without it the 3s auto-stop
        // outlives an early failure (e.g. portal dialog cancelled) and would
        // kill an unrelated recording the user starts right after.
        auto live = std::make_shared<bool>(true);
        auto done = std::make_shared<QMetaObject::Connection>();
        auto fail = std::make_shared<QMetaObject::Connection>();
        auto begun = std::make_shared<QMetaObject::Connection>();
        *done = connect(m_recorder, &GifRecorder::finished, this, [this, live, done, fail, begun](const QString &f) {
            *live = false;
            disconnect(*done); disconnect(*fail); disconnect(*begun);
            smokeLog(QStringLiteral("  recording: PASS (%1)").arg(f));
            smokeNext();
        });
        *fail = connect(m_recorder, &GifRecorder::failed, this, [this, live, done, fail, begun](const QString &e) {
            *live = false;
            disconnect(*done); disconnect(*fail); disconnect(*begun);
            smokeLog(QStringLiteral("  recording: FAIL (%1)").arg(e));
            smokeNext();
        });
        // Start the 3s clock only once actually RECORDING: a cold-start ScreenCast
        // portal negotiation (the session's first recording) can exceed 3s, and
        // stopping while still Starting cancels it ("cancelled") instead of
        // testing it. started() marks the Starting→Recording edge.
        *begun = connect(m_recorder, &GifRecorder::started, this, [this, live] {
            QTimer::singleShot(3000, this, [this, live] { if (*live && recording()) stopRecording(); });
        });
        startGifFullScreen();
    });

    // 4b) short video recording (MP4 fullscreen, ~3s, auto-stop) — the video
    // pipeline (format selection, convertVideo, poster extraction) is distinct
    // from the GIF path and needs its own pass/fail line.
    m_smokeSteps.append([this] {
        if (!recordingAvailable()) {
            smokeLog(QStringLiteral("video recording: SKIP"));
            smokeNext();
            return;
        }
        smokeLog(QStringLiteral("recording (video fullscreen, ~3s)…"));
        auto live = std::make_shared<bool>(true);
        auto done = std::make_shared<QMetaObject::Connection>();
        auto fail = std::make_shared<QMetaObject::Connection>();
        auto begun = std::make_shared<QMetaObject::Connection>();
        *done = connect(m_recorder, &GifRecorder::finished, this, [this, live, done, fail, begun](const QString &f) {
            *live = false;
            disconnect(*done); disconnect(*fail); disconnect(*begun);
            smokeLog(QStringLiteral("  video recording: PASS (%1)").arg(f));
            smokeNext();
        });
        *fail = connect(m_recorder, &GifRecorder::failed, this, [this, live, done, fail, begun](const QString &e) {
            *live = false;
            disconnect(*done); disconnect(*fail); disconnect(*begun);
            smokeLog(QStringLiteral("  video recording: FAIL (%1)").arg(e));
            smokeNext();
        });
        // Same as the GIF step: begin the 3s clock only once RECORDING, so a slow
        // cold-start negotiation doesn't get stopped mid-Starting.
        *begun = connect(m_recorder, &GifRecorder::started, this, [this, live] {
            QTimer::singleShot(3000, this, [this, live] { if (*live && recording()) stopRecording(); });
        });
        startVideoScreen();
    });

    // 4c) active-window geometry - the input of the overlay's W key. Both the
    // query and the mapping are exercised, since the rect (KWin script API
    // renames, unloaded scripting module, D-Bus name clash) and the map into
    // one screen's frozen image are what can break.
    m_smokeSteps.append([this] {
        if (!KWinWindowGeometry::isAvailable()) {
            smokeLog(QStringLiteral("active window geometry: SKIP (no KWin scripting)"));
            smokeNext();
            return;
        }
        auto *geom = new KWinWindowGeometry(this);
        geom->queryActiveWindow([this, geom](const QRect &r, const QString &err) {
            geom->deleteLater();
            if (!err.isEmpty()) {
                smokeLog(QStringLiteral("active window geometry: FAIL (%1)").arg(err));
            } else if (r.isEmpty()) {
                smokeLog(QStringLiteral("active window geometry: FAIL (empty rect)"));
            } else {
                smokeLog(QStringLiteral("active window geometry: PASS (%1x%2 at %3,%4)")
                             .arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y()));
                // What the overlay's W key selects. A doubled image size stands
                // in for a scaled freeze, so a mapping that silently used the
                // logical geometry would come back at half the size.
                QScreen *screen = QGuiApplication::screenAt(r.center());
                const QSize imgSize = screen ? screen->geometry().size() * 2 : QSize();
                const QRectF sel = OverlayController::selectionForScreen(r, screen, imgSize);
                const QRect want = r.intersected(screen ? screen->geometry() : QRect());
                if (!screen)
                    smokeLog(QStringLiteral("active window mapping: FAIL (no screen at %1,%2)")
                                 .arg(r.center().x()).arg(r.center().y()));
                else if (qRound(sel.width()) != want.width() * 2
                         || qRound(sel.height()) != want.height() * 2)
                    smokeLog(QStringLiteral("active window mapping: FAIL (%1x%2, expected %3x%4)")
                                 .arg(qRound(sel.width())).arg(qRound(sel.height()))
                                 .arg(want.width() * 2).arg(want.height() * 2));
                else
                    smokeLog(QStringLiteral("active window mapping: PASS (%1x%2 in image px on %3)")
                                 .arg(qRound(sel.width())).arg(qRound(sel.height()))
                                 .arg(screen->name()));
            }
            smokeNext();
        });
    });

    // 5) capture notification
    m_smokeSteps.append([this] {
        QImage t(48, 48, QImage::Format_ARGB32);
        t.fill(QColor(0xC8, 0xAC, 0xD6));
        auto *n = showCaptureNotification(t, QString(), QStringLiteral("image"), false);
        smokeLog(QStringLiteral("notification: ") + (n ? QStringLiteral("PASS (shown)")
                 : QStringLiteral("SKIP (disabled or no server/layer-shell)")));
        smokeNext();
    });

    // 5b) settings export/import round-trip (metaobject serialization has
    // regression history — the [%General] key folding).
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("settings round-trip: ") + settingsRoundTripCheck());
        smokeLog(QStringLiteral("settings secrets: ") + settingsSecretsCheck());
        smokeLog(QStringLiteral("record page mode: ") + recordPageModeCheck());
        smokeLog(QStringLiteral("tray menu entries: ") + trayMenuCheck());
        smokeNext();
    });

    // 5c) update check: comparator semantics (synchronous, always runs), then
    // a live feed query — manual mode so the run never toasts or burns the
    // once-per-version notification.
    m_smokeSteps.append([this] {
        const bool cmpOk = UpdateVersion::isNewer(QStringLiteral("0.5.2"), QStringLiteral("0.5.1"))
                        && !UpdateVersion::isNewer(QStringLiteral("v0.5.1"), QStringLiteral("0.5.1"))
                        && UpdateVersion::isNewer(QStringLiteral("0.5.1"), QStringLiteral("0.5.1b"))
                        && !UpdateVersion::isNewer(QStringLiteral("0.5.0"), QStringLiteral("0.5.1"));
        smokeLog(QStringLiteral("version compare: ")
                 + (cmpOk ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
        const QString gate = autoRestartBlockers();
        smokeLog(QStringLiteral("auto-restart gate: ")
                 + (gate.isEmpty() ? QStringLiteral("idle")
                                   : QStringLiteral("deferred (%1)").arg(gate)));
        m_updater->check(true, [this](const UpdateChecker::Result &r) {
            // Offline is a SKIP, not a FAIL — dev machines must keep a green run.
            smokeLog(QStringLiteral("update check: ")
                     + (r.ok ? QStringLiteral("PASS (latest %1 - %2)")
                                   .arg(r.latestVersion.isEmpty() ? QStringLiteral("none")
                                                                  : r.latestVersion,
                                        r.updateAvailable ? QStringLiteral("update available")
                                                          : QStringLiteral("up to date"))
                             : QStringLiteral("SKIP (network: %1)").arg(r.error)));
            smokeNext();
        });
    });

    // 5c2) which packaging channel owns updates, and whether the buttons agree.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("install channel: ") + installChannelCheck());
        smokeNext();
    });

    // 5d) native "Install now" via install.sh: dry-run the fetch + terminal
    // detection (never spawns a terminal or installs). Offline is a SKIP.
    m_smokeSteps.append([this] {
        m_updater->verifyInstallerReady([this](bool ok, const QString &detail) {
            smokeLog(QStringLiteral("installer update: ")
                     + (ok ? QStringLiteral("PASS (%1)").arg(detail)
                           : QStringLiteral("SKIP (%1)").arg(detail)));
            smokeNext();
        });
    });

    // 5e) staged update (deb/rpm outside /usr, Windows portable): the real
    // unpack command on a stand-in package plus a pointer flip over an
    // existing pointer, in a scratch dir. Local only, so a failure is a FAIL.
    m_smokeSteps.append([this] {
        m_updater->verifyStagingReady([this](bool ok, const QString &detail) {
            smokeLog(QStringLiteral("staged update: ")
                     + (ok ? QStringLiteral("PASS (%1)").arg(detail)
                           : QStringLiteral("FAIL (%1)").arg(detail)));
            smokeNext();
        });
    });

    // 6) upload (needs a real destination + a public target — left manual)
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("upload: SKIP (active destination '%1'); run a real upload manually")
                 .arg(m_settings->activeDestination()));
        smokeNext();
    });

    // 6b) the server editor's "Test upload" button. Unlike the step above this
    // one CAN run unattended: it targets a scratch file:// directory through
    // the real curl transport, so it costs no quota and touches no server.
    m_smokeSteps.append([this] {
        destinationTestCheck([this](const QString &result) {
            smokeLog(QStringLiteral("server test upload: ") + result);
            smokeNext();
        });
    });
    m_smokeSteps.append([this] {
        s3SigningCheck([this](const QString &result) {
            smokeLog(QStringLiteral("S3 signing: ") + result);
            smokeNext();
        });
    });

    // Essentials: filename tokens, save routing, countdown, volume, channel.
    m_smokeSteps.append([this] {
        const QString name = makeFileName();
        smokeLog(QStringLiteral("filename: %1 (counter=%2, dateSubfolders=%3, stripMeta=%4) - %5")
                     .arg(name)
                     .arg(m_settings->filenameCounter())
                     .arg(m_settings->dateSubfolders() ? QStringLiteral("on") : QStringLiteral("off"),
                          m_settings->stripMetadata() ? QStringLiteral("on") : QStringLiteral("off"),
                          name.isEmpty() ? QStringLiteral("FAIL") : QStringLiteral("PASS")));
        smokeLog(QStringLiteral("record countdown: %1s; start sound: %2; sound volume: %3 %; ask-where-to-save: %4")
                     .arg(m_settings->recordCountdownSec())
                     .arg(m_settings->recordStartSound())
                     .arg(m_settings->soundVolume())
                     .arg(m_settings->askWhereToSave() ? QStringLiteral("on") : QStringLiteral("off")));
        smokeLog(QStringLiteral("update channel: %1; autostart: %2")
                     .arg(m_settings->updateChannel(),
                          autostartEnabled() ? QStringLiteral("enabled") : QStringLiteral("disabled")));
        smokeNext();
    });

    // 6c) Transcription: the model store, track probe, a real decode through
    // the controller and the artifacts beside the recording. The fixture is
    // whisper.cpp's own sample, so an installed dev build reports SKIP; a
    // missing model is a PASS too when it names itself and offers the download.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("transcription rules: ") + transcriptionRulesCheck());
        const QString fixture = asrSmokeFixture();
        if (fixture.isEmpty()) {
            smokeLog(QStringLiteral("transcription: SKIP (whisper.cpp sample not found)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        const QString copy = dir->filePath(QStringLiteral("smoke-asr.wav"));
        if (!dir->isValid() || !QFile::copy(fixture, copy)) {
            smokeLog(QStringLiteral("transcription: FAIL (could not stage the sample)"));
            smokeNext();
            return;
        }
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        auto *timer = new QTimer(this);
        timer->setInterval(200);
        connect(timer, &QTimer::timeout, this, [this, timer, elapsed, dir, copy] {
            const QString state = m_transcription->state();
            const bool settled = state == QLatin1String("done")
                                 || state == QLatin1String("failed")
                                 || state == QLatin1String("nomodel")
                                 || state == QLatin1String("noaudio")
                                 || state == QLatin1String("nospeech")
                                 || state == QLatin1String("cancelled");
            if (!settled && elapsed->elapsed() < 180000)
                return;
            timer->stop();
            timer->deleteLater();
            if (!settled) {
                m_transcription->cancel();
                smokeLog(QStringLiteral("transcription: FAIL (timed out in state '%1')").arg(state));
                m_transcription->closeViewer();
                smokeNext();
                return;
            }
            if (state == QLatin1String("nomodel")) {
                const bool names = m_transcription->error().contains(QStringLiteral("not downloaded"))
                                   && m_transcription->error().contains(
                                       m_transcription->selectedModelName());
                smokeLog(QStringLiteral("transcription: %1 (%2)")
                             .arg(names ? QStringLiteral("PASS (missing model named itself, download offered)")
                                        : QStringLiteral("FAIL"),
                                  m_transcription->error()));
                m_transcription->closeViewer();
                smokeNext();
                return;
            }
            if (state != QLatin1String("done")) {
                smokeLog(QStringLiteral("transcription: FAIL (state '%1': %2)")
                             .arg(state, m_transcription->error()));
                m_transcription->closeViewer();
                smokeNext();
                return;
            }
            const QString srt = TranscriptionController::exportPath(copy, QStringLiteral("srt"));
            const QString vtt = TranscriptionController::exportPath(copy, QStringLiteral("vtt"));
            const QString txt = TranscriptionController::exportPath(copy, QStringLiteral("txt"));
            const QString json = TranscriptionController::transcriptPath(copy);
            const bool files = QFileInfo(srt).size() > 0 && QFileInfo(vtt).size() > 0
                               && QFileInfo(txt).size() > 0 && QFileInfo(json).size() > 0;
            const QString text = m_transcription->plainText();
            const bool speech = text.contains(QStringLiteral("ask not"), Qt::CaseInsensitive)
                                && text.contains(QStringLiteral("country"), Qt::CaseInsensitive);
            smokeLog(QStringLiteral("transcription: %1 (%2 segments, %3, %4)")
                         .arg(files && speech ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                         .arg(m_transcription->totalSegmentCount())
                         .arg(m_transcription->languageName(), text.left(40)));
            m_transcription->closeViewer();
            smokeNext();
        });
        m_transcription->start(copy);
        timer->start();
    });

    // 6c2) A recording with no audio track: the viewer has to name that, not
    // fail with a decoder error. Synthetic fixture, no model needed.
    m_smokeSteps.append([this] {
        auto dir = std::make_shared<QTemporaryDir>();
        const QString clip = makeAsrSmokeClip(dir->path(), QStringLiteral("noaudio.mp4"), {}, 2);
        if (clip.isEmpty()) {
            smokeLog(QStringLiteral("transcription no audio: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        awaitTranscription(this, [](const QString &state) {
            return state == QLatin1String("noaudio") || state == QLatin1String("failed")
                   || state == QLatin1String("done");
        }, 30000, [this, dir](const QString &state) {
            // The state is the contract; the error text is TRANSLATED, so
            // matching an English substring fails on a Chinese desktop (found
            // by the first real F8 run of this step).
            const bool named = state == QLatin1String("noaudio")
                               && !m_transcription->error().isEmpty();
            smokeLog(QStringLiteral("transcription no audio: %1 (%2)")
                         .arg(named ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                              m_transcription->error()));
            m_transcription->closeViewer();
            smokeNext();
        });
        m_transcription->start(clip);
    });

    // 6c3) Multi-track pick: the recorder's mix is skipped, the two stems are
    // offered, and Cancel in that state is a real way out (it used to leave the
    // window sitting in the picker).
    m_smokeSteps.append([this] {
        auto dir = std::make_shared<QTemporaryDir>();
        const QString clip = makeAsrSmokeClip(
            dir->path(), QStringLiteral("dual.mp4"),
            {QStringLiteral("Mix"), QStringLiteral("Microphone"),
             QStringLiteral("System audio")}, 4);
        if (clip.isEmpty()) {
            smokeLog(QStringLiteral("transcription dual track: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        awaitTranscription(this, [](const QString &state) {
            return state == QLatin1String("choose") || state == QLatin1String("failed")
                   || state == QLatin1String("done");
        }, 30000, [this, dir](const QString &state) {
            const QVariantList choices = m_transcription->trackChoices();
            QStringList titles;
            for (const QVariant &value : choices)
                titles << value.toMap().value(QStringLiteral("title")).toString();
            const bool offered = state == QLatin1String("choose") && choices.size() == 2
                                 && titles.contains(QStringLiteral("Microphone"))
                                 && titles.contains(QStringLiteral("System audio"));
            m_transcription->cancel();
            const bool cancelled = m_transcription->state() == QLatin1String("cancelled");
            smokeLog(QStringLiteral("transcription dual track: %1 (state %2, %3 tracks: %4, cancel %5)")
                         .arg(offered && cancelled ? QStringLiteral("PASS")
                                                   : QStringLiteral("FAIL"),
                              state)
                         .arg(choices.size())
                         .arg(titles.join(QStringLiteral(", ")),
                              cancelled ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
            m_transcription->closeViewer();
            smokeNext();
        });
        m_transcription->start(clip);
    });

    // 6c4) Cancel while a decode is really running: the state has to become
    // "cancelled" and no SRT/JSON may be left behind. The clip is long enough
    // that the cancel always lands before the decode finishes.
    m_smokeSteps.append([this] {
        if (!m_transcription->modelReady()) {
            smokeLog(QStringLiteral("transcription cancel: SKIP (the Whisper model is not downloaded)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        const QString clip = makeAsrSmokeClip(dir->path(), QStringLiteral("cancel.mp4"),
                                              {QStringLiteral("Microphone")}, 180);
        if (clip.isEmpty()) {
            smokeLog(QStringLiteral("transcription cancel: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        // Pin the local lane: this step must never reach a remote endpoint the
        // user configured, and the model check above was for the local one.
        const QString oldEngine = m_settings->transcriptionEngine();
        m_settings->setTranscriptionEngine(QStringLiteral("local"));
        auto *timer = new QTimer(this);
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        timer->setInterval(50);
        connect(timer, &QTimer::timeout, this,
                [this, timer, elapsed, dir, clip, oldEngine] {
            const QString state = m_transcription->state();
            if (state == QLatin1String("working")) {
                m_transcription->cancel();
                return;
            }
            if (state == QLatin1String("cancelled")) {
                timer->stop();
                timer->deleteLater();
                const bool artifacts =
                    QFileInfo(TranscriptionController::exportPath(clip, QStringLiteral("srt"))).size() > 0
                    || QFileInfo(TranscriptionController::transcriptPath(clip)).size() > 0;
                m_settings->setTranscriptionEngine(oldEngine);
                smokeLog(QStringLiteral("transcription cancel: %1 (state cancelled, artifacts %2)")
                             .arg(artifacts ? QStringLiteral("FAIL") : QStringLiteral("PASS"),
                                  artifacts ? QStringLiteral("left behind") : QStringLiteral("none")));
                m_transcription->closeViewer();
                smokeNext();
                return;
            }
            const bool settled = state == QLatin1String("done") || state == QLatin1String("failed")
                                 || state == QLatin1String("nomodel")
                                 || state == QLatin1String("nospeech");
            if (!settled && elapsed->elapsed() < 120000)
                return;
            timer->stop();
            timer->deleteLater();
            m_settings->setTranscriptionEngine(oldEngine);
            smokeLog(QStringLiteral("transcription cancel: %1 (state %2)")
                         .arg(settled ? QStringLiteral("SKIP (finished before the cancel)")
                                      : QStringLiteral("FAIL (timed out)"),
                              state));
            m_transcription->closeViewer();
            smokeNext();
        });
        m_transcription->start(clip);
        timer->start();
    });

    // 6c5) B5: burn the transcript into a copy of the recording. The fixture
    // SRT is written by hand, so this exercises the burner without a decode;
    // one frame of the output is checked for the drawn text, because "the file
    // exists" would also pass an empty re-encode.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("subtitle burn: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        const QString clip = makeAsrSmokeClip(dir->path(), QStringLiteral("burn.mp4"),
                                              {QStringLiteral("Microphone")}, 3);
        if (clip.isEmpty()) {
            smokeLog(QStringLiteral("subtitle burn: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        QFile srt(SubtitleBurn::subtitlePathFor(clip));
        if (!srt.open(QIODevice::WriteOnly)
            || srt.write("1\n00:00:00,300 --> 00:00:02,500\nBurned subtitle line.\n") < 0) {
            smokeLog(QStringLiteral("subtitle burn: SKIP (could not write the SRT)"));
            smokeNext();
            return;
        }
        srt.close();
        auto *burner = new SubtitleBurner(nullptr, this);
        connect(burner, &SubtitleBurner::finished, this,
                [this, burner, dir](const QString &output, bool ok, const QString &message) {
            burner->deleteLater();
            int source = 0;
            const QString framePath = dir->filePath(QStringLiteral("frame.png"));
            if (ok && QFileInfo(output).size() > 0
                && QProcess::execute(QStringLiteral("ffmpeg"),
                                     {QStringLiteral("-y"), QStringLiteral("-loglevel"),
                                      QStringLiteral("error"), QStringLiteral("-ss"),
                                      QStringLiteral("1"), QStringLiteral("-i"), output,
                                      QStringLiteral("-frames:v"), QStringLiteral("1"),
                                      QStringLiteral("-update"), QStringLiteral("1"),
                                      framePath})
                       == 0) {
                const QImage frame(framePath);
                source = countSubtitlePixels(frame, subtitleSourceColor(nullptr));
            }
            const bool pass = ok && source >= 50;
            smokeLog(QStringLiteral("subtitle burn: %1 (%2, %3 source pixels in the burned frame)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                              ok ? QFileInfo(output).fileName() : message)
                         .arg(source));
            smokeNext();
        });
        burner->burn(clip);
    });

    // 6c6) B5 preview: the burn dialog's single-frame render through the same
    // filter as the burn. The frame must exist and show the subtitle near the
    // bottom; a bare ffmpeg exit would not prove the text was drawn.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("subtitle preview: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        const QString clip = makeAsrSmokeClip(dir->path(), QStringLiteral("preview.mp4"),
                                              {QStringLiteral("Microphone")}, 3);
        if (clip.isEmpty()) {
            smokeLog(QStringLiteral("subtitle preview: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        QFile srt(SubtitleBurn::subtitlePathFor(clip));
        if (!srt.open(QIODevice::WriteOnly)
            || srt.write("1\n00:00:00,300 --> 00:00:02,500\nPreview subtitle line.\n") < 0) {
            smokeLog(QStringLiteral("subtitle preview: SKIP (could not write the SRT)"));
            smokeNext();
            return;
        }
        srt.close();
        auto *burner = new SubtitleBurner(nullptr, this);
        auto *timer = new QTimer(this);
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        timer->setInterval(100);
        connect(timer, &QTimer::timeout, this, [this, timer, elapsed, burner, dir] {
            const QString state = burner->previewState();
            if (state == QLatin1String("idle") || state == QLatin1String("rendering")) {
                if (elapsed->elapsed() < 30000)
                    return;
                timer->stop();
                timer->deleteLater();
                burner->deleteLater();
                smokeLog(QStringLiteral("subtitle preview: FAIL (timed out)"));
                smokeNext();
                return;
            }
            timer->stop();
            timer->deleteLater();
            if (state != QLatin1String("ready")) {
                smokeLog(QStringLiteral("subtitle preview: FAIL (%1)").arg(burner->previewError()));
                burner->deleteLater();
                smokeNext();
                return;
            }
            const QImage frame(QUrl(burner->previewUrl()).toLocalFile());
            const int source = countSubtitlePixels(frame, subtitleSourceColor(m_settings));
            const bool pass = !frame.isNull() && source >= 30;
            smokeLog(QStringLiteral("subtitle preview: %1 (%2x%3, %4 source pixels at the bottom)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                         .arg(frame.width()).arg(frame.height()).arg(source));
            burner->deleteLater();
            smokeNext();
        });
        burner->requestPreview(clip, QString());
        timer->start();
    });

    // 6c6c) BL3 preview: the bilingual ASS is rendered through the same
    // prepareSubtitles() path as the burn. The frame must show both the white
    // source line and the accent translation line.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("bilingual preview: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        QString clip;
        QString sidecar;
        if (!dir->isValid() || !makeBilingualBurnFixture(dir->path(), &clip, &sidecar)) {
            smokeLog(QStringLiteral("bilingual preview: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        auto *burner = new SubtitleBurner(m_settings, this);
        auto *timer = new QTimer(this);
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        timer->setInterval(100);
        connect(timer, &QTimer::timeout, this, [this, timer, elapsed, burner, dir] {
            const QString state = burner->previewState();
            if (state == QLatin1String("idle") || state == QLatin1String("rendering")) {
                if (elapsed->elapsed() < 30000)
                    return;
                timer->stop();
                timer->deleteLater();
                burner->deleteLater();
                smokeLog(QStringLiteral("bilingual preview: FAIL (timed out)"));
                smokeNext();
                return;
            }
            timer->stop();
            timer->deleteLater();
            if (state != QLatin1String("ready")) {
                smokeLog(QStringLiteral("bilingual preview: FAIL (%1)").arg(burner->previewError()));
                burner->deleteLater();
                smokeNext();
                return;
            }
            const QImage frame(QUrl(burner->previewUrl()).toLocalFile());
            const int source = countSubtitlePixels(frame, subtitleSourceColor(m_settings));
            const int translation =
                countSubtitlePixels(frame, subtitleTranslationColor(m_settings));
            const bool pass = !frame.isNull() && source >= 20 && translation >= 10;
            smokeLog(QStringLiteral("bilingual preview: %1 (%2x%3, %4 source, %5 translation)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                         .arg(frame.width()).arg(frame.height()).arg(source).arg(translation));
            burner->deleteLater();
            smokeNext();
        });
        burner->requestPreview(clip, QString(), QStringLiteral("bilingual"), sidecar);
        timer->start();
    });

    // 6c6d) BL3 burn: the same bilingual ASS as a finished copy. Counting the
    // accent pixels is what proves the translation style was not flattened
    // into the source style by force_style or by an SRT-only path.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("bilingual burn: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        QString clip;
        QString sidecar;
        if (!dir->isValid() || !makeBilingualBurnFixture(dir->path(), &clip, &sidecar)) {
            smokeLog(QStringLiteral("bilingual burn: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        auto *burner = new SubtitleBurner(m_settings, this);
        connect(burner, &SubtitleBurner::finished, this,
                [this, burner, dir](const QString &output, bool ok, const QString &message) {
            int source = 0;
            int translation = 0;
            if (ok && QFileInfo(output).size() > 0) {
                const QImage frame = burnFrameAt(
                    output, 1.0, dir->filePath(QStringLiteral("bilingual-frame.png")));
                source = countSubtitlePixels(frame, subtitleSourceColor(m_settings));
                translation = countSubtitlePixels(frame, subtitleTranslationColor(m_settings));
            }
            const bool pass = ok && source >= 20 && translation >= 10;
            smokeLog(QStringLiteral("bilingual burn: %1 (%2, %3 source, %4 translation pixels)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                              ok ? QFileInfo(output).fileName() : message)
                         .arg(source).arg(translation));
            burner->deleteLater();
            smokeNext();
        });
        burner->burn(clip, QString(), QStringLiteral("bilingual"), sidecar);
    });

    // 6c6e) BL4 translation-only burn: the same sidecar, one line per cue. The
    // frame must carry the translation style and NO source line, which is what
    // separates this mode from the bilingual burn.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("translation burn: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        QString clip;
        QString sidecar;
        if (!dir->isValid() || !makeBilingualBurnFixture(dir->path(), &clip, &sidecar)) {
            smokeLog(QStringLiteral("translation burn: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        auto *burner = new SubtitleBurner(m_settings, this);
        connect(burner, &SubtitleBurner::finished, this,
                [this, burner, dir](const QString &output, bool ok, const QString &message) {
            int source = 0;
            int translation = 0;
            if (ok && QFileInfo(output).size() > 0) {
                const QImage frame = burnFrameAt(
                    output, 1.0, dir->filePath(QStringLiteral("translation-frame.png")));
                source = countSubtitlePixels(frame, subtitleSourceColor(m_settings));
                translation = countSubtitlePixels(frame, subtitleTranslationColor(m_settings));
            }
            const bool pass = ok && translation >= 10 && source < 20;
            smokeLog(QStringLiteral("translation burn: %1 (%2, %3 source, %4 translation pixels)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                              ok ? QFileInfo(output).fileName() : message)
                         .arg(source).arg(translation));
            burner->deleteLater();
            smokeNext();
        });
        burner->burn(clip, QString(), QStringLiteral("translation"), sidecar);
    });

    // 6c6f) BL3 track pairing: two real audio tracks, two cue lists that
    // overlap by time. The burned frame must carry both styles.
    m_smokeSteps.append([this] {
        if (!m_subtitleBurner->supported()) {
            smokeLog(QStringLiteral("two-track burn: SKIP (this ffmpeg has no libass subtitles filter)"));
            smokeNext();
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        QString clip;
        if (!dir->isValid() || !makeTrackPairBurnFixture(dir->path(), &clip)) {
            smokeLog(QStringLiteral("two-track burn: SKIP (could not build the fixture)"));
            smokeNext();
            return;
        }
        auto *burner = new SubtitleBurner(m_settings, this);
        connect(burner, &SubtitleBurner::finished, this,
                [this, burner, dir](const QString &output, bool ok, const QString &message) {
            int source = 0;
            int translation = 0;
            if (ok && QFileInfo(output).size() > 0) {
                const QImage frame = burnFrameAt(
                    output, 1.0, dir->filePath(QStringLiteral("pair-frame.png")));
                source = countSubtitlePixels(frame, subtitleSourceColor(m_settings));
                translation = countSubtitlePixels(frame, subtitleTranslationColor(m_settings));
            }
            const bool pass = ok && source >= 20 && translation >= 10;
            smokeLog(QStringLiteral("two-track burn: %1 (%2, %3 source, %4 translation pixels)")
                         .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"),
                              ok ? QFileInfo(output).fileName() : message)
                         .arg(source).arg(translation));
            burner->deleteLater();
            smokeNext();
        });
        burner->burn(clip, QString(), QStringLiteral("pair"), QString(),
                     QStringLiteral("Microphone"), QStringLiteral("Desktop"));
    });

    // 6c7) BL1: translate a synthetic transcript against a local mock endpoint
    // and verify the sidecar plus both bilingual files. The mock merges its
    // first answer, so this also proves a merging provider is re-asked with a
    // smaller batch instead of failing the job (the dev button runs it plain).
    // Settings are restored.
    m_smokeSteps.append([this] {
        bilingualSubtitlesCheck(
            this, QString(),
            [this](const QString &result) {
                smokeLog(QStringLiteral("bilingual subtitles: ") + result);
                smokeNext();
            },
            /*mergeFirst=*/true);
    });

    // 6c7b) BL2: the viewer discovers the sidecar, draws one or two lines per
    // mode, honours the line order, and keeps a failed cue in the original.
    // The fixture is local and the window is closed before the step returns.
    m_smokeSteps.append([this] {
        smokeLog(QStringLiteral("bilingual viewer: ") + bilingualViewerCheck(this));
        smokeNext();
    });

    // 6b) B4: a saved recording is transcribed without opening the viewer.
    m_smokeSteps.append([this] {
        backgroundTranscriptionCheck(this, [this](const QString &result) {
            smokeLog(QStringLiteral("background transcription: ") + result);
            smokeNext();
        });
    });

    // 6c) The remote gate: a missing key is named without a request, and a
    // non-local host asks for consent once. Settings are restored.
    m_smokeSteps.append([this] {
        transcriptionRemoteGateCheck(this, [this](const QString &result) {
            smokeLog(QStringLiteral("remote gate: ") + result);
            smokeNext();
        });
    });

    // 6d) The remote lane against a local mock: ffmpeg chunking, multipart,
    // Authorization and the verbose_json parse. No external service or key.
    m_smokeSteps.append([this] {
        remoteTranscriptionCheck(this, [this](const QString &result) {
            smokeLog(QStringLiteral("remote transcription: ") + result);
            smokeNext();
        });
    });

    // 7) cleanup: close every editor/preview window the run opened and give the
    // clipboard back - F8 must verify and leave the desktop as it found it.
    m_smokeSteps.append([this] {
        int closed = 0;
        for (const QPointer<QQuickWindow> &w : std::as_const(m_smokeWindows)) {
            if (w) {
                w->close();
                ++closed;
            }
        }
        m_smokeWindows.clear();
        smokeLog(QStringLiteral("cleanup: closed %1 test window(s)").arg(closed));
        smokeLog(QStringLiteral("clipboard: ") + restoreClipboardAfterSmoke());
        smokeNext();
    });

    smokeNext();
}

QString AppContext::desktopShortcutsCheck()
{
    const ShortcutBinder::Backend b = ShortcutBinder::detect();
    if (hotkeysAvailable())
        return QStringLiteral("SKIP (native hotkey backend active)");
    if (!ShortcutBinder::autoInstallable(b))
        return QStringLiteral("SKIP (no writable store here; copy-paste only)");
    // Only ever touches Unisic's own entries, so the round-trip leaves the
    // user's other custom shortcuts untouched.
    const ShortcutBinder::Result ins = ShortcutBinder::install(b, desktopShortcutBindings());
    const ShortcutBinder::Result rem = ShortcutBinder::remove(b);
    if (ins.ok && ins.written > 0 && rem.ok)
        return QStringLiteral("PASS (%1 install+remove round-trip, %2 entries)")
            .arg(ShortcutBinder::desktopName(b)).arg(ins.written);
    return QStringLiteral("FAIL (%1: install ok=%2 n=%3, remove ok=%4)")
        .arg(ShortcutBinder::desktopName(b))
        .arg(ins.ok ? QStringLiteral("y") : QStringLiteral("n")).arg(ins.written)
        .arg(rem.ok ? QStringLiteral("y") : QStringLiteral("n"));
}

void AppContext::devTestDesktopShortcuts()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: desktop shortcuts: %1").arg(desktopShortcutsCheck()));
}

QString AppContext::scrollStitchCheck() const
{
    // A text document behind a sticky header, scrolled in irregular steps
    // down and back up: the stitched image must equal the original pixels.
    const int w = 320, vh = 200, hdr = 24, docH = 900;
    QImage doc(w, docH, QImage::Format_RGB32);
    doc.fill(Qt::white);
    {
        QPainter p(&doc);
        p.setPen(Qt::black);
        for (int y = 14; y < docH; y += 15)
            p.drawText(8, y, QStringLiteral("Line %1 of the scrolled page").arg(y / 15));
    }
    auto frame = [&](int y) {
        QImage f(w, vh, QImage::Format_RGB32);
        QPainter p(&f);
        p.fillRect(0, 0, w, hdr, QColor(40, 40, 90));
        p.drawImage(0, hdr, doc.copy(0, y, w, vh - hdr));
        return f;
    };

    ScrollStitcher stitcher;
    int lo = 300, hi = 300;
    stitcher.addFrame(frame(300));
    for (int y : {340, 341, 420, 500, 437, 330, 260, 200, 255}) {
        if (stitcher.addFrame(frame(y)) == ScrollStitcher::Result::Unmatched)
            return QStringLiteral("FAIL (lost track at y=%1)").arg(y);
        lo = std::min(lo, y);
        hi = std::max(hi, y);
    }

    // The rows a full-height region's badge covered join below the frame at
    // the bottom of the image (y=500, row 200 from the start), never below
    // the last one (y=255).
    const int below = 20;
    if (stitcher.appendBelow(stitcher.framePos(), doc.copy(0, 255 + vh - hdr, w, below)))
        return QStringLiteral("FAIL (covered rows placed mid-image)");
    if (!stitcher.appendBelow(hi - 300, doc.copy(0, hi + vh - hdr, w, below)))
        return QStringLiteral("FAIL (covered rows refused)");

    QImage expect(w, hi - lo + vh + below, QImage::Format_RGB32);
    {
        QPainter p(&expect);
        p.drawImage(0, 0, frame(lo).copy(0, 0, w, hdr));
        p.drawImage(0, hdr, doc.copy(0, lo, w, hi - lo + vh + below - hdr));
    }
    const QImage got = stitcher.stitchedImage();
    if (got.size() != expect.size())
        return QStringLiteral("FAIL (%1x%2, expected %3x%4)")
            .arg(got.width()).arg(got.height()).arg(expect.width()).arg(expect.height());
    if (got != expect)
        return QStringLiteral("FAIL (pixels differ)");

    // A bar floating over the page, inset from the sides and the top, leaves
    // no row standing still: it must still appear once, not at every step.
    auto floating = [&](int y) {
        QImage f = doc.copy(0, y, w, vh);
        QPainter p(&f);
        p.fillRect(12, 6, w - 24, 20, QColor(40, 40, 90));
        p.setPen(Qt::white);
        p.drawText(20, 20, QStringLiteral("Floating navigation"));
        return f;
    };
    ScrollStitcher bar;
    bar.addFrame(floating(0));
    for (int y : {30, 75, 76, 140, 230}) {
        if (bar.addFrame(floating(y)) != ScrollStitcher::Result::Stitched)
            return QStringLiteral("FAIL (floating bar: lost track at y=%1)").arg(y);
    }
    QImage barExpect = doc.copy(0, 0, w, 230 + vh);
    {
        QPainter p(&barExpect);
        p.drawImage(0, 0, floating(0).copy(0, 0, w, 26));
    }
    if (bar.stitchedImage() != barExpect)
        return QStringLiteral("FAIL (floating bar repeated)");
    return QStringLiteral("PASS (%1x%2, byte-exact, %3 frames, floating bar once)")
        .arg(got.width()).arg(got.height()).arg(stitcher.frameCount());
}

// Starting a scrolling capture from the overlay must pay off the overlay's
// pending callback, or AppContext's capture-in-flight guard stays armed and
// every later screenshot and recording is refused without a word for the rest
// of the session. Checks both halves without a frozen screen: the overlay's
// hand-off calls exactly one callback, and the scroll pick callback disarms
// the guard (fed an empty rect, so no real stream is opened).
QString AppContext::scrollHandoffCheck()
{
    if (m_captureInFlight || m_overlay->active() || scrollCaptureActive())
        return QStringLiteral("SKIP (a capture is in progress)");

    const QRect rect(10, 20, 300, 400);
    int regionCalls = 0;
    QRect seen;
    const OverlayController::RegionCallback regionCb = [&](const QRect &r, QScreen *, qreal) {
        ++regionCalls;
        seen = r;
    };
    if (OverlayController::handOffScrollPick(regionCb, nullptr, rect, nullptr))
        return QStringLiteral("FAIL (a scroll pick was started twice)");
    if (regionCalls != 1 || seen != rect)
        return QStringLiteral("FAIL (region callback called %1 times)").arg(regionCalls);

    int imageCalls = 0;
    bool released = false;
    const OverlayController::ImageCallback imageCb = [&](const QImage &img) {
        ++imageCalls;
        released = img.isNull();
    };
    if (!OverlayController::handOffScrollPick(nullptr, imageCb, rect, nullptr))
        return QStringLiteral("FAIL (screenshot overlay did not start the scroll)");
    if (imageCalls != 1 || !released)
        return QStringLiteral("FAIL (screenshot callback not released)");

    m_captureInFlight = true;
    beginCaptureIsolation();
    onScrollRegionPicked(QRect(), nullptr);
    if (m_captureInFlight) {
        m_captureInFlight = false;
        return QStringLiteral("FAIL (capture guard left armed)");
    }

    // A selection the stitcher would refuse every frame of must not open a
    // session that can only end empty, and must drop the one-shot task.
    m_nextCaptureTask.active = true;
    startScrollCapture(QRect(10, 20, ScrollStitcher::kMinFrameWidth - 1, 400),
                       QGuiApplication::primaryScreen());
    if (scrollCaptureActive())
        return QStringLiteral("FAIL (a too-narrow selection started a scroll)");
    startScrollCapture(QRect(10, 20, 300, ScrollStitcher::kMinFrameHeight - 1),
                       QGuiApplication::primaryScreen());
    if (scrollCaptureActive())
        return QStringLiteral("FAIL (a too-short selection started a scroll)");
    if (m_nextCaptureTask.active) {
        m_nextCaptureTask = {};
        return QStringLiteral("FAIL (refused scroll left its task armed)");
    }
    // A refused selection never opened a session, so nothing may hold the
    // main window down on its behalf.
    if (m_scrollHoldsWindow)
        return QStringLiteral("FAIL (refused scroll kept the window down)");
    return QStringLiteral("PASS (one callback per path, guard released, tiny selection refused)");
}

void AppContext::devTestScrollHandoff()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: scrolling hand-off: %1").arg(scrollHandoffCheck()));
}

void AppContext::devTestScrollStitch()
{
    if (!devBuild())
        return;
    showToast(tr("Dev: scrolling stitch: %1").arg(scrollStitchCheck()));
}
