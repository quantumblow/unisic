#include "AudioExtractor.h"

#include <QElapsedTimer>
#include <QProcess>

#include <cstring>

namespace AudioExtract {

bool toMono16kFloat(const QString &mediaPath, int audioIndex,
                    std::vector<float> *samples, QString *error,
                    const AbortFn &abort)
{
    samples->clear();
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(QStringLiteral("ffmpeg"),
                  {QStringLiteral("-v"), QStringLiteral("error"),
                   QStringLiteral("-i"), mediaPath,
                   QStringLiteral("-map"),
                   QStringLiteral("0:a:%1").arg(audioIndex),
                   QStringLiteral("-vn"),
                   QStringLiteral("-ac"), QStringLiteral("1"),
                   QStringLiteral("-ar"), QStringLiteral("16000"),
                   QStringLiteral("-f"), QStringLiteral("f32le"),
                   QStringLiteral("-")});
    if (!process.waitForStarted(10000)) {
        *error = QStringLiteral("ffmpeg could not be started");
        return false;
    }
    // A corrupt file must not wedge the caller; 30 minutes covers any lecture.
    QElapsedTimer timer;
    timer.start();
    while (!process.waitForFinished(200)) {
        if (abort && abort()) {
            process.kill();
            process.waitForFinished();
            *error = QStringLiteral("cancelled");
            return false;
        }
        if (timer.elapsed() > 30 * 60 * 1000) {
            process.kill();
            process.waitForFinished();
            *error = QStringLiteral("ffmpeg did not finish");
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        if (error->isEmpty())
            *error = QStringLiteral("ffmpeg exited with code %1").arg(process.exitCode());
        return false;
    }
    const QByteArray pcm = process.readAllStandardOutput();
    if (pcm.isEmpty()) {
        *error = QStringLiteral("the track decoded to no samples");
        return false;
    }
    const int count = pcm.size() / int(sizeof(float));
    samples->resize(size_t(count));
    std::memcpy(samples->data(), pcm.constData(), size_t(count) * sizeof(float));
    return true;
}

} // namespace AudioExtract
