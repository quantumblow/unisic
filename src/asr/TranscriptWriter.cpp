#include "TranscriptWriter.h"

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

} // namespace Transcript
