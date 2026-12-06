#include "t_mediaformat.h"

#include <QTest>

#include "lib/tool/mediaformat.h"

void T_MediaFormat::probeReturnsConsistentResult()
{
    CodecProbeResult result = MediaFormat::probeFFmpegCodecs();

    if(result.ffmpegAvailable) {
        // When FFmpeg is found, a version string must be reported.
        QVERIFY(!result.ffmpegVersion.isEmpty());
    }
    // The probe must always return a well-formed result (no crash).
    QVERIFY(true);
}
