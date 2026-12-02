#include <QtTest>

#include "asr/AudioTracks.h"

// ffprobe parsing and the "which streams to transcribe" rule. The fixture is a
// trimmed copy of real ffprobe output for a recording with separate tracks: a
// video stream, the mix, then one named stem.
static const char *kProbe = R"({
  "streams": [
    {"codec_type": "video", "codec_name": "h264"},
    {"codec_type": "audio", "codec_name": "aac", "sample_rate": "48000",
     "channels": 2, "duration": "12.500000", "tags": {"title": "Mix"}},
    {"codec_type": "audio", "codec_name": "aac", "sample_rate": "48000",
     "channels": 1, "duration": "12.500000", "tags": {"title": "System audio"}}
  ],
  "format": {"duration": "12.500000"}
})";

class AsrTracksTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesAudioStreamsOnly();
    void fallsBackToContainerDuration();
    void dropsTheMixTrack();
    void keepsASingleTrack();
    void readsTheMp4HandlerName();
    void ignoresFfmpegDefaultHandlerNames();
    void labelsUntitledTracks();
    void toleratesGarbage();
};

void AsrTracksTest::parsesAudioStreamsOnly()
{
    const auto tracks = AudioTracks::parseProbeJson(QByteArray(kProbe));
    QCOMPARE(tracks.size(), 2);
    QCOMPARE(tracks[0].audioIndex, 0);
    QCOMPARE(tracks[0].title, QStringLiteral("Mix"));
    QCOMPARE(tracks[0].codec, QStringLiteral("aac"));
    QCOMPARE(tracks[0].sampleRate, 48000);
    QCOMPARE(tracks[0].channels, 2);
    QCOMPARE(tracks[1].audioIndex, 1);
    QCOMPARE(tracks[1].title, QStringLiteral("System audio"));
}

void AsrTracksTest::fallsBackToContainerDuration()
{
    const QByteArray json = R"({
      "streams": [{"codec_type": "audio", "codec_name": "opus"}],
      "format": {"duration": "90.25"}
    })";
    const auto tracks = AudioTracks::parseProbeJson(json);
    QCOMPARE(tracks.size(), 1);
    QCOMPARE(tracks[0].durationMs, 90250);
}

void AsrTracksTest::dropsTheMixTrack()
{
    const auto all = AudioTracks::parseProbeJson(QByteArray(kProbe));
    const auto picked = AudioTracks::transcribable(all);
    QCOMPARE(picked.size(), 1);
    QCOMPARE(picked[0].title, QStringLiteral("System audio"));
}

void AsrTracksTest::keepsASingleTrack()
{
    const QByteArray json = R"({
      "streams": [{"codec_type": "audio", "codec_name": "aac", "tags": {"title": "Microphone"}}]
    })";
    const auto picked = AudioTracks::transcribable(AudioTracks::parseProbeJson(json));
    QCOMPARE(picked.size(), 1);
    QCOMPARE(picked[0].title, QStringLiteral("Microphone"));
    QVERIFY(AudioTracks::transcribable({}).isEmpty());
}

void AsrTracksTest::readsTheMp4HandlerName()
{
    // An MP4 has no stream title; the recorder writes it into handler_name.
    const QByteArray json = R"({
      "streams": [
        {"codec_type": "audio", "codec_name": "aac", "tags": {"handler_name": "Mix"}},
        {"codec_type": "audio", "codec_name": "aac", "tags": {"handler_name": "Microphone"}}
      ]
    })";
    const auto tracks = AudioTracks::parseProbeJson(json);
    QCOMPARE(tracks.size(), 2);
    QCOMPARE(tracks[0].title, QStringLiteral("Mix"));
    QCOMPARE(tracks[1].title, QStringLiteral("Microphone"));
    // The title wins where a container carries both.
    const QByteArray both = R"({
      "streams": [{"codec_type": "audio", "tags": {"title": "System audio", "handler_name": "other"}}]
    })";
    QCOMPARE(AudioTracks::parseProbeJson(both)[0].title, QStringLiteral("System audio"));
}

void AsrTracksTest::ignoresFfmpegDefaultHandlerNames()
{
    const QByteArray json = R"({
      "streams": [{"codec_type": "audio", "tags": {"handler_name": "SoundHandler"}}]
    })";
    const auto tracks = AudioTracks::parseProbeJson(json);
    QCOMPARE(tracks.size(), 1);
    QVERIFY(tracks[0].title.isEmpty());
}

void AsrTracksTest::labelsUntitledTracks()
{
    AudioTrack track;
    track.audioIndex = 1;
    QCOMPARE(AudioTracks::labelFor(track), QStringLiteral("Audio 2"));
    track.title = QStringLiteral("Microphone");
    QCOMPARE(AudioTracks::labelFor(track), QStringLiteral("Microphone"));
}

void AsrTracksTest::toleratesGarbage()
{
    QVERIFY(AudioTracks::parseProbeJson(QByteArray("not json")).isEmpty());
    QVERIFY(AudioTracks::parseProbeJson(QByteArray("{}")).isEmpty());
}

QTEST_APPLESS_MAIN(AsrTracksTest)
#include "AsrTracksTest.moc"
