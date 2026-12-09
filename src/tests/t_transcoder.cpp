#include "t_transcoder.h"

#include <QDir>
#include <QFileInfo>
#include <QTest>

#include <limits>

#include "lib/tool/transcoder.h"

namespace {
// Index of `flag` in `args`, or -1 when it is not present.
int indexOf(const QStringList& args, const QString& flag)
{
    return args.indexOf(flag);
}

// Value that follows `flag` in `args`, or an empty string when the flag is
// missing or is the last argument.
QString valueAfter(const QStringList& args, const QString& flag)
{
    const int i = args.indexOf(flag);
    if (i < 0 || i + 1 >= args.size())
        return QString();
    return args.at(i + 1);
}
} // namespace

void T_Transcoder::buildTranscodeArgsProducesBrowserSafeH264AacFmp4()
{
    const QString input = "/media/library/video.mkv";
    const QStringList args = Transcoder::buildTranscodeArgs(input);

    // The input has to be passed through untouched.
    QVERIFY(indexOf(args, "-i") >= 0);
    QCOMPARE(valueAfter(args, "-i"), input);

    // Video: H.264 via libx264, the portable software encoder that is always in
    // the codec pack, at a pixel format every browser accepts.
    QCOMPARE(valueAfter(args, "-c:v"), QString("libx264"));
    QCOMPARE(valueAfter(args, "-pix_fmt"), QString("yuv420p"));

    // Audio: AAC, which is what makes DTS / other exotic audio playable.
    QCOMPARE(valueAfter(args, "-c:a"), QString("aac"));

    // Fragmented MP4 that can be written to a pipe: no seek-back, so it works
    // without a second pass over the file.
    QCOMPARE(valueAfter(args, "-movflags"), QString("frag_keyframe+empty_moov+default_base_moof"));
    QCOMPARE(valueAfter(args, "-f"), QString("mp4"));

    // Output goes to stdout so it can be piped straight into the HTTP response.
    QVERIFY(args.contains("pipe:1"));

    // Both the first video stream and (optionally) the first audio stream are
    // mapped, so a video without an audio track still transcodes.
    QVERIFY(args.contains("-map"));
    QVERIFY(args.contains("0:v:0"));
    QVERIFY(args.contains("0:a:0?"));
}

void T_Transcoder::buildTranscodeArgsHandlesPathsWithSpaces()
{
    // A single argument per value: QProcess passes the list to execvp, so a
    // path containing spaces must stay ONE element and never be split.
    const QString input = "/media/My Library/some video (2024).mkv";
    const QStringList args = Transcoder::buildTranscodeArgs(input);

    QCOMPARE(valueAfter(args, "-i"), input);
    // The input must not appear anywhere else (e.g. spliced into another flag).
    QCOMPARE(args.count(input), 1);
}

void T_Transcoder::buildTranscodeArgsHasNoStrayArguments()
{
    const QStringList args = Transcoder::buildTranscodeArgs("/media/a.mkv");

    // Never read from stdin: the server must not hand the child the user's
    // terminal / service stdin.
    QVERIFY(args.contains("-nostdin"));
    // Keep the banner and progress noise off stdout, where it would corrupt the
    // MP4 stream.
    QVERIFY(args.contains("-hide_banner"));
    QCOMPARE(valueAfter(args, "-loglevel"), QString("error"));
    // No program name in the list (that is the first argument to start()).
    QVERIFY(!args.contains("ffmpeg"));
    // Every argument is non-empty.
    for (const QString& arg : args) {
        QVERIFY2(!arg.isEmpty(), qPrintable("empty argument in " + args.join(' ')));
    }
}

void T_Transcoder::buildTranscodeArgsWithStartSecondsSeeksTheInput()
{
    // Seeking restarts the transcode at the requested position: -ss must be
    // present, carry the position, and - critically - come BEFORE -i. An -ss
    // placed after the input is an output option and would decode (and encode)
    // the whole file from the start instead of seeking the demuxer.
    const QString input = "/media/library/video.mkv";
    const QStringList args = Transcoder::buildTranscodeArgs(input, 125.5);

    QCOMPARE(valueAfter(args, "-ss"), QString("125.500"));
    QVERIFY(indexOf(args, "-ss") < indexOf(args, "-i"));
    // Everything else is unchanged: same input, same browser-safe output.
    QCOMPARE(valueAfter(args, "-i"), input);
    QCOMPARE(valueAfter(args, "-c:v"), QString("libx264"));
    QCOMPARE(valueAfter(args, "-c:a"), QString("aac"));
    QCOMPARE(valueAfter(args, "-movflags"), QString("frag_keyframe+empty_moov+default_base_moof"));
    QVERIFY(args.contains("pipe:1"));
}

void T_Transcoder::buildTranscodeArgsWithoutStartSecondsHasNoSeekFlags()
{
    // The default (no seek) must stay exactly the plain full-file transcode:
    // no -ss at all, so existing behaviour cannot regress.
    const QStringList defaulted = Transcoder::buildTranscodeArgs("/media/a.mkv");
    const QStringList explicitZero = Transcoder::buildTranscodeArgs("/media/a.mkv", 0.0);
    QVERIFY(!defaulted.contains("-ss"));
    QVERIFY(!explicitZero.contains("-ss"));
    QCOMPARE(defaulted, Transcoder::buildTranscodeArgs("/media/a.mkv"));

    // Nonsense positions are ignored rather than emitted as garbage arguments
    // (the HTTP handler filters them too, but the builder must not leak them).
    QVERIFY(!Transcoder::buildTranscodeArgs("/media/a.mkv", -5.0).contains("-ss"));
    QVERIFY(!Transcoder::buildTranscodeArgs("/media/a.mkv",
                                            std::numeric_limits<double>::quiet_NaN()).contains("-ss"));
}

void T_Transcoder::buildTranscodeArgsCapsResolutionForBrowserDecoders()
{
    // Oversized sources (SBS / VR rips, e.g. 6912x1944 = 13.4 MPa) make browser
    // decoders trap (SIGTRAP) and take the whole player page down with them;
    // the -vf scale cap keeps every frame at or below 1080p height. The
    // expression must stay ONE argument (QProcess hands the list to execvp) and
    // cap height only, so the aspect ratio is preserved.
    const QStringList args = Transcoder::buildTranscodeArgs("/media/library/video.mkv");

    QCOMPARE(valueAfter(args, "-vf"), QString("scale=w=-2:h='min(1080,ih)'"));
    // The cap is a video-stream option: it must sit with the video encoding
    // options, after the stream mappings.
    const int vf = indexOf(args, "-vf");
    QVERIFY(vf >= 0);
    QVERIFY(vf > indexOf(args, "-map"));
    QVERIFY(vf < indexOf(args, "-c:v"));
}

void T_Transcoder::buildTranscodeArgsWithGpuUsesNvdecAndNvenc()
{
    // The GPU pipeline: explicit cuda hwaccel (never "-hwaccel auto", which
    // may settle for vdpau/vulkan and then fail on software frames), NVDEC
    // decode, software scale+format filter chain (applies the 1080p cap and
    // converts 10-bit sources to 8-bit for h264_nvenc), NVENC encode.
    const QStringList args = Transcoder::buildTranscodeArgs("/media/library/video.mkv", 0.0,
                                                            Transcoder::GpuBackend::Nvidia);

    QCOMPARE(valueAfter(args, "-hwaccel"), QString("cuda"));
    // No -hwaccel_output_format: the software scale+format chain needs the
    // frames in system memory, so NVDEC downloads them itself.
    QVERIFY(!args.contains("-hwaccel_output_format"));
    QCOMPARE(valueAfter(args, "-c:v"), QString("h264_nvenc"));
    QVERIFY(valueAfter(args, "-vf").startsWith(QLatin1String("scale=")));
    // The format=nv12 filter converts 10-bit sources to 8-bit for NVENC.
    QVERIFY(valueAfter(args, "-vf").contains(QLatin1String("format=nv12")));
    // The 1080p-height decoder-safety cap survives on the hardware path too.
    QVERIFY(valueAfter(args, "-vf").contains(QLatin1String("1080")));
    // The hwaccel option is an input option: it must precede -i.
    QVERIFY(indexOf(args, "-hwaccel") < indexOf(args, "-i"));
    // The seek flag keeps its position (demuxer seek, before the input).
    const QStringList seeking = Transcoder::buildTranscodeArgs("/media/library/video.mkv", 125.5,
                                                               Transcoder::GpuBackend::Nvidia);
    QCOMPARE(valueAfter(seeking, "-ss"), QString("125.500"));
    QVERIFY(indexOf(seeking, "-ss") < indexOf(seeking, "-hwaccel"));
    // The software default must stay untouched.
    QVERIFY(!Transcoder::buildTranscodeArgs("/media/library/video.mkv").contains("-hwaccel"));
}

void T_Transcoder::buildTranscodeArgsWithVaapiBackendUsesVaapiDecodeAndEncode()
{
    // The AMD/Intel path: same shape as the NVIDIA chain but with the VAAPI
    // pieces, and CQP rate control - the one mode every VAAPI driver has.
    const QStringList args = Transcoder::buildTranscodeArgs("/media/library/video.mkv", 0.0,
                                                            Transcoder::GpuBackend::Vaapi);

    QCOMPARE(valueAfter(args, "-hwaccel"), QString("vaapi"));
    QCOMPARE(valueAfter(args, "-hwaccel_output_format"), QString("vaapi"));
    QCOMPARE(valueAfter(args, "-c:v"), QString("h264_vaapi"));
    QCOMPARE(valueAfter(args, "-rc_mode"), QString("1"));
    QVERIFY(valueAfter(args, "-vf").startsWith(QLatin1String("scale_vaapi=")));
    // The surface format is an option of scale_vaapi itself, not a separate
    // software format filter.
    QVERIFY(valueAfter(args, "-vf").contains(QLatin1String(":format=nv12")));
    // The hwaccel options are input options: they must precede -i.
    QVERIFY(indexOf(args, "-hwaccel") < indexOf(args, "-i"));
    // The 1080p-height decoder-safety cap survives on the hardware path too.
    QVERIFY(valueAfter(args, "-vf").contains(QLatin1String("1080")));
}

void T_Transcoder::buildTranscodeArgsWithVideoToolboxBackendUsesZeroCopyChain()
{
    // The macOS path: zero-copy VT decode -> VT encode. FFmpeg has no scale
    // filter for VT surfaces, so the chain carries NO -vf at all; the 1080p
    // cap and even-dimension routing live in effectiveBackend(). Bitrate mode
    // because the VT encoder rejects qscale on most macOS versions.
    const QStringList args = Transcoder::buildTranscodeArgs("/media/library/video.mkv", 0.0,
                                                            Transcoder::GpuBackend::VideoToolbox);

    QCOMPARE(valueAfter(args, "-hwaccel"), QString("videotoolbox"));
    QCOMPARE(valueAfter(args, "-hwaccel_output_format"), QString("videotoolbox"));
    QCOMPARE(valueAfter(args, "-c:v"), QString("h264_videotoolbox"));
    QCOMPARE(valueAfter(args, "-b:v"), QString("10M"));
    // -pix_fmt yuv420p guards the software-decode fallback: when VT decode
    // fails (e.g. MPEG-4 Part 2) the frames land in system memory and the VT
    // encoder needs the standard 8-bit 4:2:0 layout. Harmless on the GPU path.
    QCOMPARE(valueAfter(args, "-pix_fmt"), QString("yuv420p"));
    QVERIFY(!args.contains("-vf"));
    QCOMPARE(valueAfter(args, "-g"), QString("60"));
    // The hwaccel options are input options: they must precede -i.
    QVERIFY(indexOf(args, "-hwaccel") < indexOf(args, "-i"));
    // The browser-safe output contract survives on the hardware path too.
    QCOMPARE(valueAfter(args, "-c:a"), QString("aac"));
    QVERIFY(args.contains("pipe:1"));
}

void T_Transcoder::buildTranscodeArgsWithVideoToolboxScaledBackendUsesVtDecodeAndEncode()
{
    // The macOS fallback for sources the zero-copy VT chain cannot take
    // (>1080p or odd dimensions): VT decode -> software scale -> VT encode.
    // Unlike the zero-copy chain this one DOES carry a -vf (the software scale
    // applies the 1080p cap + even dimensions), and it must NOT set
    // -hwaccel_output_format (the scale needs the frames in system memory).
    const QStringList args = Transcoder::buildTranscodeArgs("/media/library/video.mkv", 0.0,
                                                            Transcoder::GpuBackend::VideoToolboxScaled);

    QCOMPARE(valueAfter(args, "-hwaccel"), QString("videotoolbox"));
    QVERIFY(!args.contains("-hwaccel_output_format"));
    QCOMPARE(valueAfter(args, "-c:v"), QString("h264_videotoolbox"));
    QCOMPARE(valueAfter(args, "-b:v"), QString("10M"));
    QVERIFY(valueAfter(args, "-vf").contains(QLatin1String("1080")));
    QCOMPARE(valueAfter(args, "-pix_fmt"), QString("yuv420p"));
    QCOMPARE(valueAfter(args, "-g"), QString("60"));
    // The hwaccel option is an input option: it must precede -i.
    QVERIFY(indexOf(args, "-hwaccel") < indexOf(args, "-i"));
    // The browser-safe output contract survives on this path too.
    QCOMPARE(valueAfter(args, "-c:a"), QString("aac"));
    QVERIFY(args.contains("pipe:1"));
}

void T_Transcoder::ffmpegLookupIsSelfConsistent()
{
    // The lookup is host dependent (the binary may or may not be installed), so
    // only assert that it is well behaved and that the two entry points agree.
    const QString path = Transcoder::findFFmpegPath();
    if (path.isEmpty()) {
        QVERIFY(!Transcoder::isAvailable());
    } else {
        QVERIFY(Transcoder::isAvailable());
        QVERIFY(QFileInfo(path).isFile());
        QVERIFY(QFileInfo(path).isExecutable());
    }
    // Repeated lookups are cached and must keep returning the same value.
    QCOMPARE(Transcoder::findFFmpegPath(), path);
}

void T_Transcoder::librarySearchPathsIsWellFormed()
{
    // The contents depend on the host and on how the app was packaged, so only
    // the invariants are asserted. The important one is that no entry is empty:
    // an empty entry in LD_LIBRARY_PATH means "the current directory" to the
    // loader, which would let a stray libavcodec.so.63 in the cwd shadow the
    // bundled one.
    const QString paths = Transcoder::librarySearchPaths();

    // Never a leading / trailing / doubled separator - each of those produces an
    // empty entry.
    QVERIFY2(!paths.startsWith(QLatin1Char(':')), qPrintable("leading ':' in " + paths));
    QVERIFY2(!paths.endsWith(QLatin1Char(':')), qPrintable("trailing ':' in " + paths));
    QVERIFY2(!paths.contains(QStringLiteral("::")), qPrintable("empty entry in " + paths));

    const QStringList dirs = paths.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString& dir : dirs) {
        QVERIFY2(!dir.isEmpty(), "empty entry in LD_LIBRARY_PATH");
        QVERIFY2(QDir::isAbsolutePath(dir),
                 qPrintable("relative entry in LD_LIBRARY_PATH: " + dir));
    }

    // Repeated calls must agree (the lookup they build on is cached).
    QCOMPARE(Transcoder::librarySearchPaths(), paths);
}