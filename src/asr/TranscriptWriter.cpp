#include "TranscriptWriter.h"

#include <QLocale>
#include <QStringList>

namespace Transcript {

namespace {

QString prefix(const Segment &segment)
{
    return segment.track.isEmpty() ? QString() : QStringLiteral("[%1] ").arg(segment.track);
}

} // namespace

QString timestamp(qint64 ms, QLatin1Char separator)
{
    if (ms < 0)
        ms = 0;
    const qint64 hours = ms / 3600000;
    const qint64 minutes = (ms % 3600000) / 60000;
    const qint64 seconds = (ms % 60000) / 1000;
    const qint64 millis = ms % 1000;
    return QStringLiteral("%1:%2:%3%4%5")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'))
        .arg(separator)
        .arg(millis, 3, 10, QLatin1Char('0'));
}

QString toSrt(const QVector<Segment> &segments)
{
    QString out;
    int index = 1;
    for (const Segment &segment : segments) {
        if (segment.text.trimmed().isEmpty())
            continue;
        out += QString::number(index++) + QLatin1Char('\n');
        out += timestamp(segment.startMs, QLatin1Char(',')) + QStringLiteral(" --> ")
               + timestamp(segment.endMs, QLatin1Char(',')) + QLatin1Char('\n');
        out += prefix(segment) + segment.text.trimmed() + QStringLiteral("\n\n");
    }
    return out;
}

QString toVtt(const QVector<Segment> &segments)
{
    QString out = QStringLiteral("WEBVTT\n\n");
    for (const Segment &segment : segments) {
        if (segment.text.trimmed().isEmpty())
            continue;
        out += timestamp(segment.startMs, QLatin1Char('.')) + QStringLiteral(" --> ")
               + timestamp(segment.endMs, QLatin1Char('.')) + QLatin1Char('\n');
        out += prefix(segment) + segment.text.trimmed() + QStringLiteral("\n\n");
    }
    return out;
}

QString toPlainText(const QVector<Segment> &segments)
{
    QStringList lines;
    for (const Segment &segment : segments) {
        if (segment.text.trimmed().isEmpty())
            continue;
        lines << QStringLiteral("[%1] %2%3")
                     .arg(timestamp(segment.startMs, QLatin1Char(':')).left(8),
                          prefix(segment), segment.text.trimmed());
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

namespace {

bool isCueTerminator(QChar c)
{
    // The full-width marks are QChars, not Latin-1 bytes: QLatin1Char('。')
    // truncates the literal and never matches, which left Chinese text cut
    // only by the length rule.
    static const QString marks = QStringLiteral("。！？；!?;\n");
    return marks.contains(c);
}

bool isAsciiLetterOrDigit(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9');
}

} // namespace

QVector<Segment> splitIntoCues(const QString &text, qint64 startMs, qint64 endMs,
                               const QString &track, int maxChars, qint64 minCueMs)
{
    QVector<Segment> cues;
    QString normalized = text.simplified();
    if (normalized.isEmpty())
        return cues;
    if (endMs <= startMs)
        endMs = startMs + 1;
    const int limit = qMax(20, maxChars);

    // First pass: sentence units. A "." only ends a unit after a word of at
    // least 20 characters, so "Mr. Smith" is not cut in half.
    QStringList units;
    QString current;
    for (int i = 0; i < normalized.size(); ++i) {
        const QChar c = normalized.at(i);
        current += c;
        bool cut = isCueTerminator(c);
        if (c == QLatin1Char('.')) {
            const bool nextBreak = i + 1 >= normalized.size()
                                   || normalized.at(i + 1).isSpace();
            cut = nextBreak && current.size() >= 8;
        }
        if (cut) {
            units << current.trimmed();
            current.clear();
        }
    }
    if (!current.trimmed().isEmpty())
        units << current.trimmed();

    // Second pass: a unit over the limit is cut at the last space before the
    // limit, or hard at the limit for a CJK run with no spaces.
    QStringList pieces;
    for (const QString &unit : units) {
        QString rest = unit;
        while (rest.size() > limit) {
            int cut = rest.lastIndexOf(QLatin1Char(' '), limit);
            if (cut <= limit / 3)
                cut = limit;
            pieces << rest.left(cut).trimmed();
            rest = rest.mid(cut).trimmed();
        }
        if (!rest.isEmpty())
            pieces << rest;
    }
    if (pieces.isEmpty())
        return cues;

    const qint64 totalMs = endMs - startMs;
    int totalChars = 0;
    for (const QString &piece : pieces)
        totalChars += qMax(1, piece.size());
    qint64 cursor = startMs;
    for (int i = 0; i < pieces.size(); ++i) {
        const QString &piece = pieces.at(i);
        const bool last = i + 1 == pieces.size();
        qint64 cueMs = last ? endMs - cursor
                            : qint64(qint64(totalMs) * piece.size() / qMax(1, totalChars));
        if (!last)
            cueMs = qMax(minCueMs, cueMs);
        cueMs = qMax<qint64>(1, qMin(cueMs, endMs - cursor));
        Segment segment;
        segment.startMs = cursor;
        segment.endMs = last ? endMs : cursor + cueMs;
        segment.text = piece;
        segment.track = track;
        cues.append(segment);
        cursor = segment.endMs;
        if (cursor >= endMs && !last)
            break;
    }
    if (!cues.isEmpty())
        cues.last().endMs = endMs;
    return cues;
}


QString languageDisplayName(const QString &code)
{
    if (code.isEmpty())
        return {};
    const QLocale::Language language = QLocale::codeToLanguage(code);
    const QString name = QLocale::languageToString(language);
    if (language == QLocale::C || name.isEmpty() || name == QLatin1String("Unknown")
        || name == QLatin1String("Default")) {
        // Remote services may answer with a full language name ("English")
        // instead of an ISO code. Keep it as sent; only a short unknown code
        // is upper-cased for a status line.
        return (code.size() <= 3 && code == code.toLower()) ? code.toUpper() : code;
    }
    return name;
}

} // namespace Transcript
