#include "transcoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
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

QStringList Transcoder::buildTranscodeArgs(const QString& input)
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
         << "-nostdin"
         << "-i" << input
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

QProcess* Transcoder::startTranscode(const QString& input, QObject* parent,
                                     std::function<void(QByteArray)> onChunk,
                                     std::function<void(int exitCode, QProcess::ExitStatus status)> onFinished,
                                     std::function<bool()> isCanceled)
{
    const QString ffmpeg = findFFmpegPath();
    if (ffmpeg.isEmpty()) {
        LogHandler::Error("Transcoder: no ffmpeg binary found; cannot transcode.");
        return nullptr;
    }

    QProcess* proc = new QProcess(parent);
    // Keep stderr out of the MP4 stream (it would corrupt it); log it instead.
    proc->setProcessChannelMode(QProcess::SeparateChannels);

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

    proc->start(ffmpeg, buildTranscodeArgs(input));
    return proc;
}