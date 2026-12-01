#include <QtTest>
#include <QProcess>
#include <QStandardPaths>

#include "media/FfmpegUtil.h"
#include "record/MatroskaRawStream.h"
#include "record/RecordingArgs.h"

// The recorder feeds ffmpeg a streamed Matroska file on stdin. Its input
// options are the class of bug that broke Windows: -thread_queue_size was
// still a valid input option on the Linux ffmpeg 7.1 used in development, but
// the bundled Windows ffmpeg 9 treats it as output-only and exits with EINVAL
// before reading a frame. This test runs the REAL ffmpeg on the REAL argument
// builder, so a future reclassification fails here instead of at a user's
// first recording.
class RecordingArgsTest : public QObject
{
    Q_OBJECT
private slots:
    void inputQueueFollowsTheProbe();
    void ffmpegParsesTheRecorderInput();

private:
    static bool haveFfmpeg()
    {
        return !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
    }

    static QByteArray stream()
    {
        const int w = 16, h = 8;
        QByteArray out = MatroskaRawStream::header(w, h, QStringLiteral("bgr0"), 30);
        const QByteArray frame(w * h * 4, '\x10');
        for (qint64 pts : {0, 33, 66})
            out += MatroskaRawStream::frameHeader(pts, frame.size()) + frame;
        return out;
    }
};

void RecordingArgsTest::inputQueueFollowsTheProbe()
{
    if (!haveFfmpeg())
        QSKIP("no ffmpeg in PATH");
    const QStringList args = RecordingArgs::videoInput(2);
    const int option = args.indexOf(QStringLiteral("-thread_queue_size"));
    const int input = args.indexOf(QStringLiteral("-i"));
    QVERIFY(input >= 0);
    QCOMPARE(option >= 0, FfmpegUtil::supportsInputThreadQueueSize());
    if (option >= 0)
        QVERIFY2(option < input, "the queue option must be an INPUT option, before -i");
}

void RecordingArgsTest::ffmpegParsesTheRecorderInput()
{
    if (!haveFfmpeg())
        QSKIP("no ffmpeg in PATH");
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(QStringLiteral("ffmpeg"),
            RecordingArgs::videoInput(2)
                + QStringList{QStringLiteral("-c:v"), QStringLiteral("rawvideo"),
                              QStringLiteral("-f"), QStringLiteral("null"),
                              QStringLiteral("-")});
    QVERIFY2(p.waitForStarted(5000), "ffmpeg did not start");
    p.write(stream());
    p.closeWriteChannel();
    QVERIFY2(p.waitForFinished(20000), "ffmpeg did not finish");
    const QByteArray out = p.readAll();
    QVERIFY2(p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0,
             qPrintable(QStringLiteral("ffmpeg rejected the recorder input (exit %1): %2")
                            .arg(p.exitCode())
                            .arg(QString::fromUtf8(out.right(400)))));
}

QTEST_GUILESS_MAIN(RecordingArgsTest)
#include "RecordingArgsTest.moc"
