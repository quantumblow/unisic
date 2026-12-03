#pragma once

#include <QByteArray>
#include <QChar>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QStringList>
#include <QRegularExpression>
#include <QVector>

#include "asr/BilingualSubtitles.h"

// The pure half of B5/BL3, burning the transcript's SRT or the generated
// bilingual ASS into the recording.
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

// A "#RRGGBB" setting to ASS's &HAABBGGRR. The fallback is the value the
// setting defaults to: a hand-edited config with a bad string must not fail a
// burn, it just burns in the default colour. Parsed without QColor so this
// header stays Qt Core only.
inline QString assColor(const QString &hex, const QString &fallback)
{
    const auto parse = [](const QString &value, bool *ok) -> uint {
        QString text = value.trimmed();
        if (text.startsWith(QLatin1Char('#')))
            text.remove(0, 1);
        if (text.size() == 3) {
            const QChar r = text.at(0);
            const QChar g = text.at(1);
            const QChar b = text.at(2);
            text = QString() + r + r + g + g + b + b;
        }
        if (text.size() != 6) {
            *ok = false;
            return 0;
        }
        return text.toUInt(ok, 16);
    };
    bool ok = false;
    uint rgb = parse(hex, &ok);
    if (!ok)
        rgb = parse(fallback, &ok);
    if (!ok)
        rgb = 0xFFFFFF;
    const int r = int((rgb >> 16) & 0xFF);
    const int g = int((rgb >> 8) & 0xFF);
    const int b = int(rgb & 0xFF);
    const auto hexByte = [](int value) {
        return QString::number(value, 16).toUpper().rightJustified(2, QLatin1Char('0'));
    };
    return QStringLiteral("&H00%1%2%3").arg(hexByte(b), hexByte(g), hexByte(r));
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
inline QString subtitleFilter(const QString &fileName, int fontSize = 18, int marginV = 30,
                              const QString &sourceColor = QStringLiteral("#FFFFFF"))
{
    const int size = qBound(8, fontSize, 96);
    const int margin = qBound(0, marginV, 400);
    const QString style =
        QStringLiteral("FontSize=%1,Outline=2,Shadow=0,MarginV=%2,Alignment=2,PrimaryColour=%3")
            .arg(size)
            .arg(margin)
            .arg(assColor(sourceColor, QStringLiteral("#FFFFFF")));
    return QStringLiteral("subtitles=filename=%1:force_style=%2")
        .arg(quoteFilterValue(fileName), quoteFilterValue(style));
}

// The burn dialog's style settings, defaulting to the values every build used
// before they became settings. toAss() and subtitleFilter() are the only
// places these turn into output, so the preview and the finished file cannot
// drift.
struct Style {
    QString sourceColor = QStringLiteral("#FFFFFF");
    QString translationColor = QStringLiteral("#C8ACD6");
    int lineGapPercent = 135;
};

// ---------- BL3: source selection and the bilingual ASS writer ----------

// BL4 adds TranslationOnly: one line per cue, drawn with the Translation style
// (the same accent and 82% size the second line has in a bilingual burn). It is
// a distinct mode, not "Bilingual minus a line", because a single line must sit
// at the bottom margin instead of in the upper slot that the display order
// decides.
enum class SourceMode { CurrentTrack, AllTracks, TranslationOnly, Bilingual, TrackPair };

struct Selection {
    SourceMode mode = SourceMode::CurrentTrack;
    QString track;        // the viewer's current track filter
    QString sidecarPath;  // Bilingual
    QString trackA;       // TrackPair, first track (source style)
    QString trackB;       // TrackPair, second track (translation style)
};

inline QString sourceModeId(SourceMode mode)
{
    switch (mode) {
    case SourceMode::AllTracks:
        return QStringLiteral("all");
    case SourceMode::TranslationOnly:
        return QStringLiteral("translation");
    case SourceMode::Bilingual:
        return QStringLiteral("bilingual");
    case SourceMode::TrackPair:
        return QStringLiteral("pair");
    case SourceMode::CurrentTrack:
        break;
    }
    return QStringLiteral("track");
}

inline SourceMode sourceModeFromId(const QString &id)
{
    const QString value = id.trimmed().toLower();
    if (value == QLatin1String("all"))
        return SourceMode::AllTracks;
    if (value == QLatin1String("translation") || value == QLatin1String("translated"))
        return SourceMode::TranslationOnly;
    if (value == QLatin1String("bilingual"))
        return SourceMode::Bilingual;
    if (value == QLatin1String("pair") || value == QLatin1String("tracks"))
        return SourceMode::TrackPair;
    return SourceMode::CurrentTrack;
}

// The ASS filter must NOT carry force_style: the two styles in the file are
// the whole point, and force_style would flatten both lines to one size and
// one margin. The SRT path keeps subtitleFilter() with its force_style.
inline QString assFilter(const QString &fileName)
{
    return QStringLiteral("subtitles=filename=%1").arg(quoteFilterValue(fileName));
}

inline QString stagedFilter(bool ass, const QString &fileName, int fontSize, int marginV,
                           const QString &sourceColor = QStringLiteral("#FFFFFF"))
{
    return ass ? assFilter(fileName) : subtitleFilter(fileName, fontSize, marginV, sourceColor);
}

// ASS PlayRes is 384x288, the same script resolution ffmpeg hands libass for
// an SRT. Keeping it means the burn dialog's existing 12-36 size slider keeps
// its measured meaning when the source switches from SRT to ASS; libass scales
// the script to the frame, so 4K and portrait recordings keep the same
// relative size.
inline int assTranslationFontSize(int fontSize)
{
    return qBound(8, qRound(qBound(8, fontSize, 96) * 0.82), 96);
}

// ASS timestamps are H:MM:SS.cc. Round to the nearest centisecond; a value
// that rounds up a whole second carries through the minute/hour fields.
inline QString assTimestamp(qint64 ms)
{
    if (ms < 0)
        ms = 0;
    const qint64 centiseconds = (ms + 5) / 10;
    const qint64 hours = centiseconds / 360000;
    const qint64 minutes = (centiseconds % 360000) / 6000;
    const qint64 seconds = (centiseconds % 6000) / 100;
    const qint64 cs = centiseconds % 100;
    return QStringLiteral("%1:%2:%3.%4")
        .arg(hours)
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'))
        .arg(cs, 2, 10, QLatin1Char('0'));
}

// Text outside an override block is literal except for braces and the
// backslash escapes. Collapsing whitespace first keeps a multi-line ASR cue
// on one ASS line; escaping `{`/`}` stops a stray brace from opening a tag,
// and `\\` keeps a literal backslash from starting `\N`.
inline QString escapeAssText(QString text)
{
    text.replace(QLatin1Char('\r'), QLatin1Char(' '));
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    text.replace(QLatin1Char('\t'), QLatin1Char(' '));
    text = text.simplified();
    text.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    text.replace(QLatin1Char('{'), QStringLiteral("\\{"));
    text.replace(QLatin1Char('}'), QStringLiteral("\\}"));
    return text.trimmed();
}

// The bilingual script. Source and Translation are real ASS styles, so the two
// lines can have different sizes and colours. Each DisplayLine becomes one
// Dialogue event; the style's MarginV puts the upper line above the lower one,
// which is why `translationFirst` swaps the two margins rather than the events
// (the event order still follows the display order for readers and tests).
inline QString toAss(const QVector<Bilingual::AssEvent> &events, bool translationFirst,
                     int fontSize, int marginV, const Style &style = Style{})
{
    const int sourceSize = qBound(8, fontSize, 96);
    const int translationSize = assTranslationFontSize(sourceSize);
    const int bottomMargin = qBound(0, marginV, 400);
    const int bottomSize = translationFirst ? sourceSize : translationSize;
    // The gap is a percentage of the LOWER line's size, so the two lines stay
    // apart at every font size and both orders. 135 is the old fixed 1.35x.
    const int gapPercent = qBound(100, style.lineGapPercent, 250);
    const int upperMargin = qMin(400, bottomMargin + qRound(bottomSize * gapPercent / 100.0));
    const int sourceMargin = translationFirst ? bottomMargin : upperMargin;
    const int translationMargin = translationFirst ? upperMargin : bottomMargin;

    const auto styleLine = [](const QString &name, int size, const QString &colour,
                              int margin) {
        return QStringLiteral("Style: %1,Noto Sans,%2,%3,%3,&H00000000,&H00000000,"
                              "0,0,0,0,100,100,0,0,1,2,0,2,40,40,%4,1")
            .arg(name)
            .arg(size)
            .arg(colour)
            .arg(margin);
    };

    QString out;
    out += QStringLiteral("[Script Info]\n");
    out += QStringLiteral("; Generated by Unisic\n");
    out += QStringLiteral("ScriptType: v4.00+\n");
    out += QStringLiteral("PlayResX: 384\n");
    out += QStringLiteral("PlayResY: 288\n");
    out += QStringLiteral("WrapStyle: 0\n");
    out += QStringLiteral("ScaledBorderAndShadow: yes\n");
    out += QStringLiteral("\n[V4+ Styles]\n");
    out += QStringLiteral("Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, "
                          "OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, "
                          "ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
                          "Alignment, MarginL, MarginR, MarginV, Encoding\n");
    out += styleLine(QStringLiteral("Source"), sourceSize,
                     assColor(style.sourceColor, QStringLiteral("#FFFFFF")), sourceMargin)
           + QLatin1Char('\n');
    out += styleLine(QStringLiteral("Translation"), translationSize,
                     assColor(style.translationColor, QStringLiteral("#C8ACD6")),
                     translationMargin)
           + QLatin1Char('\n');
    out += QStringLiteral("\n[Events]\n");
    out += QStringLiteral("Format: Layer, Start, End, Style, Name, MarginL, MarginR, "
                          "MarginV, Effect, Text\n");
    for (const Bilingual::AssEvent &event : events) {
        const qint64 endMs = qMax(event.startMs + 10, event.endMs);
        for (const Bilingual::DisplayLine &line : event.lines) {
            const QString text = escapeAssText(line.text);
            if (text.isEmpty())
                continue;
            out += QStringLiteral("Dialogue: %1,%2,%3,%4,,0,0,0,,%5\n")
                       .arg(line.isTranslation ? 1 : 0)
                       .arg(assTimestamp(event.startMs), assTimestamp(endMs),
                            line.isTranslation ? QStringLiteral("Translation")
                                               : QStringLiteral("Source"),
                            text);
        }
    }
    return out;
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
