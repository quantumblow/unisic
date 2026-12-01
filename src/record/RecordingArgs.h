#pragma once
#include <QStringList>

#include "media/FfmpegUtil.h"

// The recorder's ffmpeg input arguments, shared with tests/RecordingArgsTest.
// The screen stream is a streamed Matroska file on stdin (see
// MatroskaRawStream.h); its input options must all sit before -i. Keeping this
// in one place is what lets a real-ffmpeg test catch an option that a future
// ffmpeg reclassifies as output-only, which is exactly how the Windows -22
// happened with -thread_queue_size.
namespace RecordingArgs {

inline QStringList videoInput(int queuePackets = 2)
{
    QStringList args{QStringLiteral("-f"), QStringLiteral("matroska")};
    args << FfmpegUtil::inputQueueArgs(queuePackets);
    args << QStringLiteral("-i") << QStringLiteral("-");
    return args;
}

} // namespace RecordingArgs
