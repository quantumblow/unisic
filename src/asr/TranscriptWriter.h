#pragma once

#include <QString>
#include <QVector>

// SRT, WebVTT and plain-text output for a finished transcript. Pure formatting,
// so the shapes are unit tested without a model or an audio file.
namespace Transcript {

struct Segment {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
    QString track;   // empty when the recording has one track
};

// "00:01:02,250" (comma) for SRT, "00:01:02.250" (dot) for WebVTT.
QString timestamp(qint64 ms, QLatin1Char separator);

QString toSrt(const QVector<Segment> &segments);
QString toVtt(const QVector<Segment> &segments);
// "[00:01:02] [Microphone] text", one line per segment.
QString toPlainText(const QVector<Segment> &segments);

} // namespace Transcript
