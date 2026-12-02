#pragma once

#include <QByteArray>
#include <QChar>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QStringList>
#include <QRegularExpression>

// The pure half of B5, burning the transcript's SRT into the recording.
//
// Everything here is string and path arithmetic: the ffmpeg filter graph that
// libass renders through, the output name beside the recording, and the
// progress lines ffmpeg writes to -progress pipe:1. No process is started, so
// tests pin all of it without an ffmpeg or libass.
namespace SubtitleBurn {

// Whether an `ffmpeg -filters` listing contains the `subtitles` filter, which
// is the one filter that needs libass. Matched as a whole word: `ass` and
// `drawtext` are separate filters with different dependencies, and a build can
// carry them without carrying subtitles.
inline bool listingHasSubtitles(const QString &filtersListing)
{
    const QStringList lines = filtersListing.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList fields = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (fields.size() >= 2 && fields[1] == QLatin1String("subtitles"))
            return true;
    }
    return false;
}

// Quote one ffmpeg filter-option value. The filter graph is parsed in two
// levels and only the second one honours quotes, which is why a colon in a
// quoted value still separates options - measured, not guessed. Unisic only
// ever puts two values here: the staged SRT's fixed relative name and the
// style string, and neither may contain ' or : for that reason.
inline QString quoteFilterValue(const QString &value)
{
    return QLatin1Char('\'') + value + QLatin1Char('\'');
}

// The `subtitles` filter with a readable look. FontSize is in libass script
// units (ffmpeg converts the SRT at the frame height); 18 measured about 4
// percent of the frame height on a 1080p render (22 was 5-6 percent, and the
// first end-to-end test called that too large). Outline 2 keeps the text
// legible over a light page; MarginV leaves it clear of the bottom edge. Both
// are the burn dialog's sliders, so the preview and the finished burn build
// the same filter from the same numbers.
//
// `fileName` is the burn's staged SRT relative to the process working
// directory ("subs.srt"), never a user path: ffmpeg parses a filter option
// value twice and a drive letter or a folder name would have to be escaped
// for both levels, which is a bug waiting to happen for no gain.
inline QString subtitleFilter(const QString &fileName, int fontSize = 18, int marginV = 30)
{
    const int size = qBound(8, fontSize, 96);
    const int margin = qBound(0, marginV, 400);
    const QString style = QStringLiteral("FontSize=%1,Outline=2,Shadow=0,MarginV=%2,Alignment=2")
                              .arg(size).arg(margin);
    return QStringLiteral("subtitles=filename=%1:force_style=%2")
        .arg(quoteFilterValue(fileName), quoteFilterValue(style));
}

// Midpoint of the SRT's FIRST cue, in milliseconds: the frame the burn dialog
// previews. -1 when there is no parsable cue, so the caller can fall back to a
// fixed time. SRT times may use ',' or '.' before the milliseconds.
inline int firstCueMidpointMs(const QString &srt)
{
    static const QRegularExpression re(
        QStringLiteral("(\\d{2}):(\\d{2}):(\\d{2})[,.](\\d{3})"
                       "\\s*-->\\s*"
                       "(\\d{2}):(\\d{2}):(\\d{2})[,.](\\d{3})"));
    const QRegularExpressionMatch match = re.match(srt);
    if (!match.hasMatch())
        return -1;
    auto toMs = [&match](int first) {
        return ((match.captured(first).toInt() * 60 + match.captured(first + 1).toInt()) * 60
                + match.captured(first + 2).toInt()) * 1000
               + match.captured(first + 3).toInt();
    };
    const int start = toMs(1);
    const int end = toMs(5);
    return start + qMax(0, end - start) / 2;
}

// "<dir>/<stem>.srt" - the SRT the transcription wrote beside the recording.
inline QString subtitlePathFor(const QString &recordingPath)
{
    const QFileInfo info(recordingPath);
    return info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
           + QStringLiteral(".srt");
}

// "<dir>/<stem>.subtitled.<ext>", numbered when an earlier burn is still
// there. A second burn of the same recording must never overwrite the first.
inline QString outputPathFor(const QString &recordingPath)
{
    const QFileInfo info(recordingPath);
    const QString base = info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
                         + QStringLiteral(".subtitled");
    const QString suffix = info.suffix();
    QString path = base + QLatin1Char('.') + suffix;
    for (int i = 1; QFileInfo::exists(path); ++i)
        path = base + QLatin1Char('-') + QString::number(i) + QLatin1Char('.') + suffix;
    return path;
}

// The one line of ffmpeg's stderr that explains why a burn or a preview
// failed. The last line is usually a generic "Error opening output files:
// Invalid argument"; the cause ("no decoder found for: hevc", "No such file",
// "Permission denied") is printed earlier, so a line naming a cause wins over
// the last one. ffmpeg's own "[vist#0:0/hevc @ 0x...]" prefix is stripped, and
// an empty answer means ffmpeg said nothing at all.
inline QString diagnosticLine(const QString &stderrText)
{
    const QStringList lines = stderrText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const auto stripPrefix = [](const QString &line) {
        if (!line.startsWith(QLatin1Char('[')))
            return line;
        const int end = line.indexOf(QLatin1String("] "));
        return end > 0 ? line.mid(end + 2).trimmed() : line;
    };
    for (const QString &raw : lines) {
        const QString line = stripPrefix(raw.trimmed());
        // Whole phrases, not bare words: a codec name ("h264") in a stats line
        // is not a failure, and "not found" alone is already specific enough.
        if (line.contains(QLatin1String("no decoder found"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Unknown encoder"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Decoder"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("No such file"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Permission denied"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Invalid data found"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("not found"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Unable to"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Could not"), Qt::CaseInsensitive))
            return line;
    }
    return lines.isEmpty() ? QString() : stripPrefix(lines.last().trimmed());
}

// The last `out_time_us=` value in a chunk of ffmpeg's -progress output, in
// microseconds, or -1 when the chunk has none. `out_time_ms` is deliberately
// NOT read: despite the name ffmpeg writes microseconds to it too, and the
// explicit field is the one that means what it says.
inline qint64 progressMicroseconds(const QByteArray &chunk)
{
    constexpr int kPrefix = int(sizeof("out_time_us=") - 1);
    qint64 value = -1;
    const QList<QByteArray> lines = chunk.split('\n');
    for (const QByteArray &line : lines) {
        if (!line.startsWith(QByteArrayLiteral("out_time_us=")))
            continue;
        bool ok = false;
        const qint64 parsed = line.mid(kPrefix).trimmed().toLongLong(&ok);
        if (ok)
            value = parsed;
    }
    return value;
}

} // namespace SubtitleBurn
