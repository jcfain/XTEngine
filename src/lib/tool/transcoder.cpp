#include "transcoder.h"

#include <QCoreApplication>
#include <QDir>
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

QStringList Transcoder::buildTranscodeArgs(const QString& input, double startSeconds)
{
    // H.264 (libx264) + AAC in a fragmented MP4 written to stdout. These are the
    // settings that make a transcode playable by every current browser:
    //  - libx264: the portable software H.264 encoder (always in the codec pack).
    //  - yuv420p + even dimensions: the baseline browsers require.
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
    args << "-i" << input
         << "-map" << "0:v:0"
         << "-map" << "0:a:0?"
         << "-c:v" << "libx264"
         << "-preset" << "veryfast"
         << "-crf" << "23"
         << "-pix_fmt" << "yuv420p"
         << "-g" << "60"
         << "-c:a" << "aac"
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
                                     double startSeconds)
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

    proc->start(ffmpeg, buildTranscodeArgs(input, startSeconds));
    return proc;
}