#include "transcoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

#include "../handler/loghandler.h"

QString Transcoder::findFFmpegPath()
{
    // Cache the lookup: the binary location does not change at runtime.
    static const QString cached = []() -> QString {
        auto isExecutable = [](const QString& path) {
            return !path.isEmpty() && QFileInfo(path).isFile() && QFileInfo(path).isExecutable();
        };

        // 1) Explicit override (dev / testing).
        const QString envOverride = QString::fromLocal8Bit(qgetenv("XTP_FFMPEG"));
        if (isExecutable(envOverride))
            return envOverride;

        // 2) Bundled next to the application binary (AppImage / codec pack).
        //    Windows binaries carry the .exe suffix - probe both names.
        const QString appDir = QCoreApplication::applicationDirPath();
        for (const QString& candidate : { appDir + "/ffmpeg", appDir + "/ffmpeg.exe",
                                          appDir + "/bin/ffmpeg", appDir + "/bin/ffmpeg.exe" }) {
            if (isExecutable(candidate))
                return candidate;
        }

        // 3) Codec pack. The launcher / AppImage export CODEC_LIB_DIR and put the
        //    codec libs on LD_LIBRARY_PATH; the CLI lives in the sibling bin dir.
        QStringList searchDirs;
        const QString codecLibDir = QString::fromLocal8Bit(qgetenv("CODEC_LIB_DIR"));
        if (!codecLibDir.isEmpty())
            searchDirs << codecLibDir;
        const QStringList ldDirs = QString::fromLocal8Bit(qgetenv("LD_LIBRARY_PATH")).split(':', Qt::SkipEmptyParts);
        searchDirs += ldDirs;
        for (const QString& dir : searchDirs) {
            for (const QString& name : { QStringLiteral("../bin/ffmpeg"), QStringLiteral("../bin/ffmpeg.exe") }) {
                const QString candidate = QDir(dir).absoluteFilePath(name);
                if (isExecutable(candidate))
                    return QFileInfo(candidate).absoluteFilePath();
            }
        }

        // 4) System PATH. Probe both names: QStandardPaths::findExecutable
        //    resolves PATHEXT on Windows, but a stricter lookup would miss a
        //    bare ffmpeg.exe entry.
        for (const QString& name : { QStringLiteral("ffmpeg"), QStringLiteral("ffmpeg.exe") }) {
            const QString onPath = QStandardPaths::findExecutable(name);
            if (isExecutable(onPath))
                return onPath;
        }

        return QString();
    }();
    return cached;
}

bool Transcoder::isAvailable()
{
    return !findFFmpegPath().isEmpty();
}

namespace {
// Outcome of a short ffmpeg run: exit code (-1 when the process could not be
// started or did not finish in time) plus what it printed on either stream.
struct FFmpegRun {
    int exitCode = -1;
    QString stdOut;
    QString stdErr;
};

// Gives the ffmpeg child the loader environment its platform needs. On Unix
// the codec pack's libraries are found through LD_LIBRARY_PATH (the CLI
// carries no usable RPATH - see librarySearchPaths()). On Windows the loader
// resolves DLLs from the executable's own directory and from PATH only, and
// the codec pack ships its DLLs in CODEC_LIB_DIR / ../lib rather than beside
// the CLI, so those directories go onto PATH. macOS dyld ignores both
// variables for protected processes and the mac codec pack is @rpath-linked -
// nothing to do there.
void applyChildLoaderEnv(QProcessEnvironment& env)
{
#if defined(Q_OS_WIN)
    QStringList dirs = Transcoder::librarySearchPaths().split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const QString inherited = QString::fromLocal8Bit(qgetenv("PATH"));
    if (!inherited.isEmpty())
        dirs << inherited.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    env.insert(QStringLiteral("PATH"), dirs.join(QDir::listSeparator()));
#else
    env.insert(QStringLiteral("LD_LIBRARY_PATH"), Transcoder::librarySearchPaths());
#endif
}

FFmpegRun runFFmpegCapture(const QStringList& args, int timeoutMs = 15000)
{
    FFmpegRun run;
    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    // Same loader setup as the transcode child - see applyChildLoaderEnv().
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    applyChildLoaderEnv(env);
    proc.setProcessEnvironment(env);
    proc.start(Transcoder::findFFmpegPath(), args);
    if (!proc.waitForStarted(5000) || !proc.waitForFinished(timeoutMs)) {
        proc.kill();
        return run;
    }
    if (proc.exitStatus() == QProcess::NormalExit)
        run.exitCode = proc.exitCode();
    run.stdOut = QString::fromUtf8(proc.readAllStandardOutput());
    run.stdErr = QString::fromUtf8(proc.readAllStandardError());
    return run;
}

// The hardware scale/format filter chain shared by the argument builder and
// the functional probe, so the two can never drift apart. Same 1080p-height
// decoder-safety cap as the software path, expressed per backend.
//
// NVIDIA: the frames are downloaded from NVDEC to system memory (no
// -hwaccel_output_format), so the software scale filter can apply both the
// 1080p cap and the 10->8 bit conversion that h264_nvenc requires (it
// rejects 10-bit input). scale_cuda cannot do the conversion - it has no
// format option - and a separate format filter after scale_cuda demands a
// hw->sw->hw conversion ffmpeg cannot negotiate.
//
// VAAPI: scale_vaapi carries the surface format as one of its own options
// (format=nv12), so the 10->8 conversion happens within the VAAPI surface
// pipeline without a download.
QString hardwareFilterChain(Transcoder::GpuBackend backend)
{
    if (backend == Transcoder::GpuBackend::Nvidia) {
        return QStringLiteral("scale=w='floor(min(iw,1080*iw/ih)/2)*2':h='floor(min(ih,1080)/2)*2',format=nv12");
    }
    return QStringLiteral("scale_vaapi=w='floor(min(iw,1080*iw/ih)/2)*2':h='floor(min(ih,1080)/2)*2':format=nv12");
}

// Runs the exact hardware chain the transcode would use on a tiny clip:
// hardware decode -> scale_* -> hardware encode into the null muxer. Build
// flags alone prove nothing about the driver or the device; this does.
bool probeHardwareChain(Transcoder::GpuBackend backend, const QString& probeFile)
{
    // loglevel error so stderr carries nothing but the actual failure - the
    // input info lines would otherwise be the first thing the reason grab
    // picks up.
    QStringList args({QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error")});
    if (backend == Transcoder::GpuBackend::Nvidia) {
        // No -hwaccel_output_format: the software scale+format filter chain
        // needs the frames in system memory, so NVDEC downloads them itself.
        // This matches the transcode path exactly.
        args << QStringLiteral("-hwaccel") << QStringLiteral("cuda");
    } else if (backend == Transcoder::GpuBackend::VideoToolbox) {
        args << QStringLiteral("-hwaccel") << QStringLiteral("videotoolbox")
             << QStringLiteral("-hwaccel_output_format") << QStringLiteral("videotoolbox");
    } else {
        args << QStringLiteral("-hwaccel") << QStringLiteral("vaapi")
             << QStringLiteral("-hwaccel_output_format") << QStringLiteral("vaapi");
    }
    args << QStringLiteral("-i") << probeFile;
    // No filter for the VT chain: FFmpeg has no scale/vpp filter for VT
    // surfaces (only cuda/vaapi/qsv/amf have one), so the probe exercises the
    // zero-copy decode -> encode path exactly as the transcode runs it. The
    // 1080p cap / even dimensions are routed upstream by effectiveBackend().
    if (backend != Transcoder::GpuBackend::VideoToolbox) {
        args << QStringLiteral("-vf") << hardwareFilterChain(backend);
    }
    if (backend == Transcoder::GpuBackend::Nvidia) {
        args << QStringLiteral("-c:v") << QStringLiteral("h264_nvenc");
    } else if (backend == Transcoder::GpuBackend::VideoToolbox) {
        // Bitrate mode: the VT encoder rejects qscale on most macOS versions
        // ("use -b:v bitrate instead"), and 10 Mbps matches the software
        // -crf 23 / NVENC cq23 target.
        args << QStringLiteral("-c:v") << QStringLiteral("h264_videotoolbox")
             << QStringLiteral("-b:v") << QStringLiteral("10M");
    } else {
        // CQP is the one rate-control mode every VAAPI driver implements;
        // qp 23 is the VAAPI counterpart of the software -crf 23. The mode
        // must be given numerically - the option parser does not accept the
        // enum names the help text shows (CQP = 1).
        args << QStringLiteral("-c:v") << QStringLiteral("h264_vaapi")
             << QStringLiteral("-rc_mode") << QStringLiteral("1")
             << QStringLiteral("-qp") << QStringLiteral("23");
    }
    args << QStringLiteral("-f") << QStringLiteral("null") << QStringLiteral("-");

    const FFmpegRun run = runFFmpegCapture(args, 20000);
    if (run.exitCode != 0) {
        QString reason;
        const auto lines = run.stdErr.split(QLatin1Char('\n'));
        for (const QString& line : lines) {
            const QString trimmed = line.trimmed();
            if (!trimmed.isEmpty()) {
                reason = trimmed;
                break;
            }
        }
        LogHandler::Warn("Transcoder: " + (backend == Transcoder::GpuBackend::Nvidia
                                               ? QStringLiteral("cuda")
                                               : backend == Transcoder::GpuBackend::VideoToolbox
                                                     ? QStringLiteral("videotoolbox")
                                                     : QStringLiteral("vaapi"))
                         + " hardware chain unusable (" + (reason.isEmpty() ? QStringLiteral("no detail") : reason) + ")");
    }
    return run.exitCode == 0;
}
} // namespace

namespace {
// Probe cache, at file scope so gpuProbeDone() can read it without triggering
// a probe. -1 unprobed; otherwise the GpuBackend value.
int gpuBackendCached = -1;
QMutex gpuBackendMutex;
} // namespace

bool Transcoder::gpuProbeDone()
{
    QMutexLocker locker(&gpuBackendMutex);
    return gpuBackendCached >= 0;
}

Transcoder::GpuBackend Transcoder::gpuBackend()
{
    {
        QMutexLocker locker(&gpuBackendMutex);
        if (gpuBackendCached >= 0)
            return static_cast<GpuBackend>(gpuBackendCached);
    }

    GpuBackend backend = GpuBackend::None;
    const QString ffmpeg = findFFmpegPath();
    if (ffmpeg.isEmpty()) {
        LogHandler::Warn("Transcoder: cannot probe GPU pipelines, no ffmpeg binary found.");
    } else {
        // Build support first (cheap), then a functional probe per backend:
        // the bundled ffmpeg lists cuda/vaapi and the hardware encoders, but
        // that says nothing about the driver or the device (no such GPU,
        // missing driver, a sandboxed session that cannot reach it), which
        // only shows up when a hardware decode is really attempted. NVIDIA
        // first (most capable chain), VAAPI for AMD/Intel, software as the
        // last resort.
        const FFmpegRun hwaccels = runFFmpegCapture({QStringLiteral("-hide_banner"), QStringLiteral("-hwaccels")});
        const FFmpegRun encoders = runFFmpegCapture({QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
        // A tiny clip to run the chains on; encoded in software so the probe
        // never depends on the very thing it tests. yuv420p is forced on
        // purpose: the default testsrc pixels would come out as High 4:4:4,
        // which NVDEC refuses to decode - the probe would then fail on the
        // clip instead of on the hardware. 640x360 instead of something
        // postage-stamp sized because NVENC rejects dimensions below its own
        // minimum ("Frame Dimension less than the minimum supported value");
        // the probe must exercise the chain at a size real content has.
        const QString probe = QDir(QDir::tempPath()).absoluteFilePath("xt_gpu_probe.h264");
        runFFmpegCapture({QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                          QStringLiteral("-f"), QStringLiteral("lavfi"),
                          QStringLiteral("-i"), QStringLiteral("testsrc=s=640x360:d=0.5:r=10"),
                          QStringLiteral("-c:v"), QStringLiteral("libx264"),
                          QStringLiteral("-preset"), QStringLiteral("ultrafast"),
                          QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                          QStringLiteral("-f"), QStringLiteral("h264"), probe}, 20000);
        if (hwaccels.stdOut.contains(QLatin1String("cuda")) && encoders.stdOut.contains(QLatin1String("h264_nvenc"))
            && probeHardwareChain(GpuBackend::Nvidia, probe)) {
            backend = GpuBackend::Nvidia;
        }
#if defined(Q_OS_LINUX)
        // VAAPI is the AMD/Intel chain and exists on Linux (and BSD) only. On
        // Windows / macOS the functional probe would fail by definition, so
        // skip it there instead of spawning a doomed ffmpeg and logging an
        // "unusable" warning on every first run.
        else if (hwaccels.stdOut.contains(QLatin1String("vaapi")) && encoders.stdOut.contains(QLatin1String("h264_vaapi"))
                 && probeHardwareChain(GpuBackend::Vaapi, probe)) {
            backend = GpuBackend::Vaapi;
        }
#endif
        // VideoToolbox (macOS): no OS guard needed - the -hwaccels / -encoders
        // lists above already exclude it on every other platform, because the
        // SDK headers only exist on macOS.
        else if (hwaccels.stdOut.contains(QLatin1String("videotoolbox")) && encoders.stdOut.contains(QLatin1String("h264_videotoolbox"))
                 && probeHardwareChain(GpuBackend::VideoToolbox, probe)) {
            backend = GpuBackend::VideoToolbox;
        }
        QFile::remove(probe);
    }
    switch (backend) {
    case GpuBackend::Nvidia:
        LogHandler::Info("Transcoder: GPU pipeline available (NVDEC + NVENC); transcodes will use it.");
        break;
    case GpuBackend::Vaapi:
        LogHandler::Info("Transcoder: GPU pipeline available (VAAPI); transcodes will use it.");
        break;
    case GpuBackend::VideoToolbox:
        LogHandler::Info("Transcoder: GPU pipeline available (VideoToolbox); transcodes will use it.");
        break;
    default:
        break;
    }

    QMutexLocker locker(&gpuBackendMutex);
    gpuBackendCached = static_cast<int>(backend);
    return backend;
}

namespace {
// What a single ffmpeg -i run tells us about a file: duration AND resolution.
struct ProbeInfo {
    qint64 mtime = 0;
    qint64 size = 0;
    double seconds = 0.0;
    int width = 0;
    int height = 0;
};

// The cache and its mutex at file scope so probeInfoCached() can read them
// without triggering a probe.
QHash<QString, ProbeInfo>& probeCache()
{
    static QHash<QString, ProbeInfo> cache;
    return cache;
}
QMutex& probeCacheMutex()
{
    static QMutex mutex;
    return mutex;
}
} // namespace

// One ffmpeg -i run fills the cache entry for `input` (duration AND
// resolution). Cached per file, keyed on the path AND its mtime and size.
// Probing spawns a process, so the result is worth keeping - but the duration
// of a given PATH is not stable: the library tracks items by file name, so
// replacing a video with a different file of the same name is a normal
// occurrence, and a path-only key would serve the stale duration until the
// server restarts. Keying on the stat means a replaced file is simply
// re-probed. Failures are cached too (as zeros) so an unprobeable file is not
// re-probed on every request.
static void probeFileInfo(const QString& input, ProbeInfo& out)
{
    // Stat BEFORE probing, so the entry records the identity of the file whose
    // duration was actually measured. Statting after would store the NEW file's
    // mtime against the OLD file's duration, and every later call would then
    // hit the cache with the wrong value.
    const QFileInfo info(input);
    const QString key = info.absoluteFilePath();
    const qint64 mtime = info.lastModified().toSecsSinceEpoch();
    const qint64 size = info.size();
    {
        QMutexLocker locker(&probeCacheMutex());
        const auto it = probeCache().constFind(key);
        if (it != probeCache().constEnd() && it->mtime == mtime && it->size == size) {
            out = *it;
            return;
        }
    }

    ProbeInfo fresh;
    fresh.mtime = mtime;
    fresh.size = size;
    const QString ffmpeg = Transcoder::findFFmpegPath();
    if (ffmpeg.isEmpty()) {
        LogHandler::Warn("Transcoder: cannot probe media info, no ffmpeg binary found.");
    } else {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::SeparateChannels);
        // Same loader setup as the transcode child - see applyChildLoaderEnv().
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        applyChildLoaderEnv(env);
        proc.setProcessEnvironment(env);

        // No output file: ffmpeg prints the input information (including the
        // Duration line) and then exits with "At least one output file must be
        // specified". That failure is expected; only stderr is interesting.
        proc.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-i"), input});
        if (proc.waitForStarted(5000) && proc.waitForFinished(15000)) {
            const QString err = QString::fromUtf8(proc.readAllStandardError());
            //   Duration: 00:21:19.88, start: 0.000000, bitrate: 12345 kb/s
            static const QRegularExpression durationRe(
                QStringLiteral("Duration:\\s*(\\d+):(\\d+):(\\d+(?:\\.\\d+)?)"));
            const QRegularExpressionMatch match = durationRe.match(err);
            if (match.hasMatch()) {
                const double h = match.captured(1).toDouble();
                const double m = match.captured(2).toDouble();
                const double s = match.captured(3).toDouble();
                fresh.seconds = h * 3600.0 + m * 60.0 + s;
            }
            //   Stream #0:0(und): Video: h264 (High) (avc1 / 0x31637661), yuv420p(...), 1920x1080 [...]
            // The resolution feeds effectiveBackend()'s zero-copy routing; the
            // first WxH after "Video:" is the encoded frame size.
            static const QRegularExpression resolutionRe(
                QStringLiteral("Video:.*?(\\d{2,5})x(\\d{2,5})"));
            const QRegularExpressionMatch resMatch = resolutionRe.match(err);
            if (resMatch.hasMatch()) {
                fresh.width = resMatch.captured(1).toInt();
                fresh.height = resMatch.captured(2).toInt();
            }
        } else {
            LogHandler::Warn("Transcoder: duration probe timed out for " + input);
            proc.kill();
        }
    }

    QMutexLocker locker(&probeCacheMutex());
    probeCache().insert(key, fresh);
    out = fresh;
}

double Transcoder::probeDuration(const QString& input)
{
    ProbeInfo info;
    probeFileInfo(input, info);
    if (info.seconds <= 0.0) {
        LogHandler::Warn("Transcoder: could not determine duration of " + input);
    }
    return info.seconds;
}

bool Transcoder::probeResolution(const QString& input, int& width, int& height)
{
    ProbeInfo info;
    probeFileInfo(input, info);
    if (info.width <= 0 || info.height <= 0)
        return false;
    width = info.width;
    height = info.height;
    return true;
}

bool Transcoder::probeInfoCached(const QString& input)
{
    const QFileInfo info(input);
    const qint64 mtime = info.lastModified().toSecsSinceEpoch();
    const qint64 size = info.size();
    QMutexLocker locker(&probeCacheMutex());
    const auto it = probeCache().constFind(info.absoluteFilePath());
    return it != probeCache().constEnd() && it->mtime == mtime && it->size == size;
}

Transcoder::GpuBackend Transcoder::effectiveBackend(const QString& input, GpuBackend backend)
{
    if (backend != GpuBackend::VideoToolbox)
        return backend;
    // The zero-copy VT chain has no scale filter for VT surfaces, so it cannot
    // apply the 1080p-height decoder-safety cap nor force the even dimensions
    // H.264 4:2:0 needs. Route anything that does not fit to VideoToolboxScaled
    // instead of the software pipeline: VT decode -> software scale (which
    // applies both caps) -> VT encode. That keeps the expensive decode and
    // encode on the GPU - a 13 MPa SBS source in pure software is slow enough
    // that the browser gives up on the first fragment - while still producing
    // the capped, even-dimensioned output browsers require.
    int width = 0;
    int height = 0;
    if (!probeResolution(input, width, height)) {
        LogHandler::Debug("Transcoder: cannot resolve source dimensions; VideoToolbox chain skipped, using software.");
        return GpuBackend::None;
    }
    if (height > 1080 || (width % 2) != 0 || (height % 2) != 0) {
        LogHandler::Debug(QString("Transcoder: source %1x%2 not zero-copy VT compatible (>1080p or odd dimensions); using VT decode + software scale + VT encode.")
                              .arg(width).arg(height));
        return GpuBackend::VideoToolboxScaled;
    }
    return backend;
}

QStringList Transcoder::buildTranscodeArgs(const QString& input, double startSeconds, GpuBackend backend)
{
    // H.264 + AAC in a fragmented MP4 written to stdout. These are the settings
    // that make a transcode playable by every current browser:
    //  - H.264: the baseline browser codec (libx264 in software, h264_nvenc on
    //    the GPU - see useGpu).
    //  - yuv420p / nv12 + even dimensions: the baseline browsers require.
    //  - aac: universally supported audio (also fixes DTS / other exotic audio).
    //  - frag_keyframe+empty_moov+default_base_moof: fragmented MP4 that can be
    //    streamed to a pipe (no seek-back, so no "faststart").
    QStringList args;
    args << "-hide_banner"
         << "-loglevel" << "error"
         << "-nostdin";
    if (startSeconds > 0.0) {
        // Seek support for the non-seekable pipe: -ss BEFORE -i is a demuxer
        // seek - ffmpeg jumps to the nearest keyframe before the target and
        // decodes forward to the exact position, which stays fast on multi-GB
        // files (an output-side -ss would decode from the start instead). The
        // muxed timestamps restart at 0; the player tracks the offset itself
        // (see the header comment on buildTranscodeArgs). NaN / negative / zero
        // values fall through to a plain full-file transcode.
        args << "-ss" << QString::number(startSeconds, 'f', 3);
    }
    if (backend == GpuBackend::VideoToolboxScaled) {
        // VT decode, but deliberately NO -hwaccel_output_format: the software
        // scale below needs the frames in system memory, so ffmpeg downloads
        // them from the VT surfaces itself. (The zero-copy VideoToolbox chain
        // keeps them on the GPU and sets the output format; this one must not.)
        args << "-hwaccel" << "videotoolbox";
    } else if (backend == GpuBackend::Nvidia) {
        // NVDEC decode, but deliberately NO -hwaccel_output_format: the
        // software scale+format filter chain below needs the frames in system
        // memory, so NVDEC downloads them itself. This also allows the 10->8
        // bit conversion that h264_nvenc requires - it rejects 10-bit input,
        // and the conversion cannot happen on cuda surfaces (scale_cuda has no
        // format option, and a separate format filter after it demands a
        // hw->sw->hw round-trip ffmpeg cannot negotiate).
        args << "-hwaccel" << "cuda";
    } else if (backend != GpuBackend::None) {
        // Explicit backend, never "-hwaccel auto": auto may settle for vdpau
        // or vulkan (both are listed ahead of cuda) and the hardware filter
        // chain below would then fail on software frames.
        const QString hw = backend == GpuBackend::Nvidia ? QStringLiteral("cuda")
                           : backend == GpuBackend::VideoToolbox ? QStringLiteral("videotoolbox")
                                                                 : QStringLiteral("vaapi");
        args << "-hwaccel" << hw
             << "-hwaccel_output_format" << hw;
    }
    args << "-i" << input
         << "-map" << "0:v:0"
         << "-map" << "0:a:0?";
    if (backend == GpuBackend::Nvidia) {
        // The same 1080p-height decoder-safety cap as the software path (see
        // below), expressed as a software scale+format filter chain: the scale
        // applies the cap and even dimensions, format=nv12 converts 10-bit
        // sources to the 8-bit H.264 baseline that h264_nvenc requires. The
        // frames live in system memory between NVDEC and NVENC (see the
        // -hwaccel block above for why -hwaccel_output_format is not set).
        args << "-vf" << hardwareFilterChain(backend)
             << "-c:v" << "h264_nvenc"
             << "-preset" << "p5"
             << "-rc" << "vbr"
             << "-cq" << "23"
             // Same keyframe interval as the software path: fragmented MP4
             // fragments are emitted at keyframes, and an unbounded GOP would
             // make them huge and sparse - bad for streaming and for seeks.
             << "-g" << "60";
    } else if (backend == GpuBackend::Vaapi) {
        // Same hardware chain on AMD/Intel: VAAPI decode, scale_vaapi, VAAPI
        // encode. CQP (mode 1 - the option parser takes the number, not the
        // name) is the one rate-control mode every VAAPI driver implements;
        // qp 23 is the VAAPI counterpart of the software -crf 23 below.
        args << "-vf" << hardwareFilterChain(backend)
             << "-c:v" << "h264_vaapi"
             << "-rc_mode" << "1"
             << "-qp" << "23";
    } else if (backend == GpuBackend::VideoToolbox) {
        // Zero-copy chain: VT decode surfaces straight into the VT encoder.
        // FFmpeg has no scale/vpp filter for VT surfaces, so there is no -vf
        // at all - the 1080p cap and the even dimensions are enforced upstream
        // by effectiveBackend(), which routes sources that do not fit to the
        // software pipeline. Bitrate mode because the VT encoder rejects
        // qscale on most macOS; 10 Mbps matches the software / NVENC target.
        // -pix_fmt yuv420p: when VT decode fails (e.g. MPEG-4 Part 2 sources)
        // and ffmpeg falls back to software decode, the frames land in system
        // memory in whatever format the decoder chose. The VT encoder may not
        // handle that gracefully; forcing yuv420p gives it the standard 8-bit
        // 4:2:0 layout it expects. Harmless when VT decode succeeds (the
        // encoder ignores the hint for GPU surfaces).
        args << "-c:v" << "h264_videotoolbox"
             << "-b:v" << "10M"
             << "-pix_fmt" << "yuv420p"
             // Same keyframe interval as every other path: fragmented MP4
             // fragments are emitted at keyframes.
             << "-g" << "60";
    } else if (backend == GpuBackend::VideoToolboxScaled) {
        // VT decode -> software scale -> VT encode (see effectiveBackend). The
        // scale applies the same 1080p-height decoder-safety cap and even
        // dimensions as the software path; -2 keeps the width even. The VT
        // encoder keeps the encode off the CPU. Bitrate mode because the VT
        // encoder rejects qscale on most macOS; 10 Mbps matches the other paths.
        args << "-vf" << "scale=w=-2:h='min(1080,ih)'"
             << "-c:v" << "h264_videotoolbox"
             << "-b:v" << "10M"
             << "-pix_fmt" << "yuv420p"
             << "-g" << "60";
    } else {
        // Decoder safety cap: sources can carry oversized frames (side-by-side
        // VR rips run 6912x1944 = 13.4 MPa, ~52.7k macroblocks - past the
        // H.264 level 5.2 limit of 36,864). Browser decoders do not cope with
        // such streams: Chromium/Vivaldi renderers trap (SIGTRAP, a CHECK
        // failure) on them and take the whole player page down with them.
        // Capping the height at 1080 keeps every frame at or below 3840x1080
        // (an SBS rip then shows 1080p per eye), well inside what decoders
        // handle, and cuts the encode cost of the biggest sources too. -2 keeps
        // the width even and the aspect intact.
        args << "-vf" << "scale=w=-2:h='min(1080,ih)'"
             << "-c:v" << "libx264"
             << "-preset" << "veryfast"
             << "-crf" << "23"
             << "-pix_fmt" << "yuv420p"
             << "-g" << "60";
    }
    args << "-c:a" << "aac"
         << "-b:a" << "192k"
         << "-movflags" << "frag_keyframe+empty_moov+default_base_moof"
         << "-f" << "mp4"
         << "pipe:1";
    return args;
}

QString Transcoder::librarySearchPaths()
{
    QStringList dirs;
    const auto addDir = [&dirs](const QString& path) {
        if (path.isEmpty())
            return;
        const QString abs = QFileInfo(path).absoluteFilePath();
        if (!dirs.contains(abs))
            dirs << abs;
    };

    // 1) The codec pack, when the launcher / AppImage exported it.
    addDir(QString::fromLocal8Bit(qgetenv("CODEC_LIB_DIR")));

    // 2) The "lib" directory beside the CLI we are about to run. This is what
    //    covers both deployment layouts: <prefix>/bin + <prefix>/lib for the
    //    codec pack, usr/bin + usr/lib inside the AppImage.
    const QString ffmpeg = findFFmpegPath();
    if (!ffmpeg.isEmpty())
        addDir(QFileInfo(ffmpeg).dir().absoluteFilePath("../lib"));

    // 3) The application's own bundled libs.
    addDir(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../lib"));

    // 4) Whatever the parent already had, so a system-installed ffmpeg (which
    //    resolves its own libs) is unaffected.
    const QStringList inherited =
        QString::fromLocal8Bit(qgetenv("LD_LIBRARY_PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const QString& dir : inherited)
        addDir(dir);

    // Platform separator: ':' for LD_LIBRARY_PATH on Unix, ';' on Windows -
    // where a ':' join would cut every drive letter in half. The Windows
    // child loader env reads this list back with the same separator (see
    // applyChildLoaderEnv()).
    return dirs.join(QDir::listSeparator());
}

QProcess* Transcoder::startTranscode(const QString& input, QObject* parent,
                                     std::function<void(QByteArray)> onChunk,
                                     std::function<void(int exitCode, QProcess::ExitStatus status)> onFinished,
                                     std::function<bool()> isCanceled,
                                     double startSeconds,
                                     GpuBackend backend)
{
    const QString ffmpeg = findFFmpegPath();
    if (ffmpeg.isEmpty()) {
        LogHandler::Error("Transcoder: no ffmpeg binary found; cannot transcode.");
        return nullptr;
    }

    QProcess* proc = new QProcess(parent);
    // Keep stderr out of the MP4 stream (it would corrupt it); log it instead.
    proc->setProcessChannelMode(QProcess::SeparateChannels);

    // The CLI is built against the codec pack's FFmpeg, which is not on the
    // system loader path, and it carries no usable RPATH - see
    // applyChildLoaderEnv(). Without this the child cannot even start.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    applyChildLoaderEnv(env);
    proc->setProcessEnvironment(env);

    QObject::connect(proc, &QProcess::readyReadStandardOutput, proc, [proc, onChunk, isCanceled]() {
        if (isCanceled && isCanceled()) {
            // Client disconnected: stop encoding instead of running to completion.
            // Log it: a silent kill here is indistinguishable, in the server log,
            // from an encoder that finished or died on its own.
            LogHandler::Debug("Transcoder: client disconnected; killing ffmpeg");
            proc->kill();
            return;
        }
        const QByteArray data = proc->readAllStandardOutput();
        if (!data.isEmpty() && onChunk)
            onChunk(data);
    });

    QObject::connect(proc, &QProcess::readyReadStandardError, proc, [proc]() {
        const QByteArray err = proc->readAllStandardError().trimmed();
        if (!err.isEmpty())
            LogHandler::Debug("ffmpeg transcode: " + QString::fromUtf8(err));
    });

    QObject::connect(proc, &QProcess::errorOccurred, proc, [proc](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            LogHandler::Error("Transcoder: failed to start ffmpeg: " + proc->errorString());
    });

    QObject::connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                     proc, [proc, onFinished](int exitCode, QProcess::ExitStatus status) {
        if (onFinished)
            onFinished(exitCode, status);
        proc->deleteLater();
    });

    proc->start(ffmpeg, buildTranscodeArgs(input, startSeconds, backend));
    return proc;
}