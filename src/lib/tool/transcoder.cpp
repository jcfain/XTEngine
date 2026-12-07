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
        const QString appDir = QCoreApplication::applicationDirPath();
        for (const QString& candidate : { appDir + "/ffmpeg", appDir + "/bin/ffmpeg" }) {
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
            const QString candidate = QDir(dir).absoluteFilePath("../bin/ffmpeg");
            if (isExecutable(candidate))
                return QFileInfo(candidate).absoluteFilePath();
        }

        // 4) System PATH.
        const QString onPath = QStandardPaths::findExecutable("ffmpeg");
        if (isExecutable(onPath))
            return onPath;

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

FFmpegRun runFFmpegCapture(const QStringList& args, int timeoutMs = 15000)
{
    FFmpegRun run;
    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    // Same loader setup as the transcode child - see librarySearchPaths().
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LD_LIBRARY_PATH"), Transcoder::librarySearchPaths());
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
// Note the per-backend shape: the surface format is NOT set with a separate
// format=nv12 filter. That filter is a software-format filter - after a
// hardware scale it demands a hw->sw->hw conversion ffmpeg cannot negotiate
// ("Impossible to convert between the formats supported by ... and
// 'auto_scale_0'"). NVENC takes the cuda frames as they are; scale_vaapi
// carries the surface format as one of its own options.
QString hardwareFilterChain(Transcoder::GpuBackend backend)
{
    if (backend == Transcoder::GpuBackend::Nvidia) {
        return QStringLiteral("scale_cuda=w='floor(min(iw,1080*iw/ih)/2)*2':h='floor(min(ih,1080)/2)*2'");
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
        args << QStringLiteral("-hwaccel") << QStringLiteral("cuda")
             << QStringLiteral("-hwaccel_output_format") << QStringLiteral("cuda");
    } else {
        args << QStringLiteral("-hwaccel") << QStringLiteral("vaapi")
             << QStringLiteral("-hwaccel_output_format") << QStringLiteral("vaapi");
    }
    args << QStringLiteral("-i") << probeFile
         << QStringLiteral("-vf") << hardwareFilterChain(backend);
    if (backend == Transcoder::GpuBackend::Nvidia) {
        args << QStringLiteral("-c:v") << QStringLiteral("h264_nvenc");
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
        } else if (hwaccels.stdOut.contains(QLatin1String("vaapi")) && encoders.stdOut.contains(QLatin1String("h264_vaapi"))
                   && probeHardwareChain(GpuBackend::Vaapi, probe)) {
            backend = GpuBackend::Vaapi;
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
    default:
        break;
    }

    QMutexLocker locker(&gpuBackendMutex);
    gpuBackendCached = static_cast<int>(backend);
    return backend;
}

double Transcoder::probeDuration(const QString& input)
{
    // Cached per file, keyed on the path AND its mtime and size. Probing spawns
    // a process, so the result is worth keeping - but the duration of a given
    // PATH is not stable: the library tracks items by file name, so replacing a
    // video with a different file of the same name is a normal occurrence, and
    // a path-only key would serve the stale duration until the server restarts.
    // Keying on the stat means a replaced file is simply re-probed. Failures
    // are cached too (as 0.0) so an unprobeable file is not re-probed on every
    // request.
    struct CacheEntry {
        qint64 mtime = 0;
        qint64 size = 0;
        double seconds = 0.0;
    };
    static QHash<QString, CacheEntry> cache;
    static QMutex mutex;

    // Stat BEFORE probing, so the entry records the identity of the file whose
    // duration was actually measured. Statting after would store the NEW file's
    // mtime against the OLD file's duration, and every later call would then
    // hit the cache with the wrong value.
    const QFileInfo info(input);
    const QString key = info.absoluteFilePath();
    const qint64 mtime = info.lastModified().toSecsSinceEpoch();
    const qint64 size = info.size();
    {
        QMutexLocker locker(&mutex);
        const auto it = cache.constFind(key);
        if (it != cache.constEnd() && it->mtime == mtime && it->size == size)
            return it->seconds;
    }

    double seconds = 0.0;
    const QString ffmpeg = findFFmpegPath();
    if (ffmpeg.isEmpty()) {
        LogHandler::Warn("Transcoder: cannot probe duration, no ffmpeg binary found.");
    } else {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::SeparateChannels);
        // Same loader setup as the transcode child - see librarySearchPaths().
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("LD_LIBRARY_PATH"), librarySearchPaths());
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
                seconds = h * 3600.0 + m * 60.0 + s;
            }
        } else {
            LogHandler::Warn("Transcoder: duration probe timed out for " + input);
            proc.kill();
        }
    }

    if (seconds <= 0.0) {
        LogHandler::Warn("Transcoder: could not determine duration of " + input);
    }

    QMutexLocker locker(&mutex);
    cache.insert(key, CacheEntry{mtime, size, seconds});
    return seconds;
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
    if (backend != GpuBackend::None) {
        // Explicit backend, never "-hwaccel auto": auto may settle for vdpau
        // or vulkan (both are listed ahead of cuda) and the hardware filter
        // chain below would then fail on software frames.
        const QString hw = backend == GpuBackend::Nvidia ? QStringLiteral("cuda") : QStringLiteral("vaapi");
        args << "-hwaccel" << hw
             << "-hwaccel_output_format" << hw;
    }
    args << "-i" << input
         << "-map" << "0:v:0"
         << "-map" << "0:a:0?";
    if (backend == GpuBackend::Nvidia) {
        // The same 1080p-height decoder-safety cap as the software path (see
        // below), expressed as hardware filters: the scale filter keeps the
        // frames on the GPU from decode to encode, format=nv12 keeps the
        // H.264 8-bit.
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
        QString::fromLocal8Bit(qgetenv("LD_LIBRARY_PATH")).split(':', Qt::SkipEmptyParts);
    for (const QString& dir : inherited)
        addDir(dir);

    return dirs.join(QLatin1Char(':'));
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
    // librarySearchPaths(). Without this the child cannot even start.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LD_LIBRARY_PATH"), librarySearchPaths());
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