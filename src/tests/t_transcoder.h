#ifndef T_TRANSCODER_H
#define T_TRANSCODER_H

#include <QObject>

// Unit tests for Transcoder: the FFmpeg CLI transcode used by the web player's
// /transcode/<path> route.
//
// buildTranscodeArgs() is pure / deterministic, so it is asserted exactly. The
// binary lookup (findFFmpegPath / isAvailable) depends on the host, so it is
// only checked for self-consistency - it must never crash and the two entry
// points must agree.
class T_Transcoder : public QObject
{
    Q_OBJECT

private slots:
    void buildTranscodeArgsProducesBrowserSafeH264AacFmp4();
    void buildTranscodeArgsHandlesPathsWithSpaces();
    void buildTranscodeArgsHasNoStrayArguments();
    void buildTranscodeArgsWithStartSecondsSeeksTheInput();
    void buildTranscodeArgsWithoutStartSecondsHasNoSeekFlags();
    void buildTranscodeArgsCapsResolutionForBrowserDecoders();
    void buildTranscodeArgsWithGpuUsesNvdecAndNvenc();
    void buildTranscodeArgsWithVaapiBackendUsesVaapiDecodeAndEncode();
    void buildTranscodeArgsWithVideoToolboxBackendUsesZeroCopyChain();
    void buildTranscodeArgsWithVideoToolboxScaledBackendUsesVtDecodeAndEncode();
    void ffmpegLookupIsSelfConsistent();
    void librarySearchPathsIsWellFormed();
};

#endif // T_TRANSCODER_H