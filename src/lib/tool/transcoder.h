#ifndef TRANSCODER_H
#define TRANSCODER_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QProcess>
#include <functional>

// Server-side media transcoding for the web player.
//
// XTEngine never links FFmpeg (the Qt media backend owns it). Transcoding is
// done by spawning the FFmpeg CLI that ships with the XTPlayer codec pack
// (helper_scripts/build-ffmpeg-av1.sh builds libx264 + NVENC into it). When a
// browser cannot play a source codec (e.g. HEVC video or DTS audio) the web
// player requests /transcode/<path>; this streams a browser-safe H.264
// (libx264) + AAC fragmented-MP4 transcode of the file.
//
// The decode/encode/mux work is FFmpeg's; this class only locates the binary,
// builds the command line and starts the process. Streaming the output to the
// HTTP response is the caller's job (see HttpHandler::handleTranscodeStream).
class Transcoder
{
public:
    // Absolute path to a usable ffmpeg binary, or an empty string when none can
    // be found. Searched in order:
    //   1. $XTP_FFMPEG override (dev / testing)
    //   2. <app dir>/ffmpeg and <app dir>/bin/ffmpeg
    //   3. codec pack: $CODEC_LIB_DIR/../bin/ffmpeg and each LD_LIBRARY_PATH
    //      dir's ../bin/ffmpeg (the codec pack layout is <dir>/lib + <dir>/bin)
    //   4. ffmpeg on PATH
    // The result is cached for the process lifetime.
    static QString findFFmpegPath();

    // True when a ffmpeg binary was located (see findFFmpegPath).
    static bool isAvailable();

    // Hardware decode/encode backends the transcoder can run on. None keeps
    // the software pipeline (libx264); the others keep the frames on the GPU
    // from decode to encode. VideoToolboxScaled is the macOS fallback for
    // sources the zero-copy VT chain cannot handle (>1080p or odd dimensions):
    // VT decode -> software scale -> VT encode. Which one (if any) is usable is
    // decided by gpuBackend() / effectiveBackend() at runtime - never assumed
    // from the build.
    enum class GpuBackend { None, Nvidia, Vaapi, VideoToolbox, VideoToolboxScaled };

    // The hardware backend the transcoder should use on this host, probed
    // once, lazily, on the first transcode request: the bundled ffmpeg lists
    // cuda/vaapi and the hardware encoders, but the driver may be missing or
    // the device unreachable (headless / sandboxed session, no such GPU at
    // all), which only shows up when a hardware decode is really attempted.
    // The answer is cached for the process lifetime; GpuBackend::None means
    // the software pipeline.
    static GpuBackend gpuBackend();

    // True once gpuBackend() has run (the probe result is cached). The stream
    // handler uses this to keep the - never on the server thread - probe off
    // the event loop: while it is false the probe runs on a pool thread and
    // the stream starts from the queued call; while it is true the cached
    // answer is used immediately.
    static bool gpuProbeDone();

    // Duration of `input` in seconds, or 0.0 when it cannot be determined.
    //
    // The transcode stream is a fragmented MP4 muxed with empty_moov so it can
    // be written to a pipe. That muxer cannot seek back to patch the mvhd
    // duration once the fragments are flowing, so it writes 0 and the browser
    // reports video.duration as 0 / Infinity - which leaves the web player's
    // timeline and heat map with nothing to scale against. The duration has to
    // come from the source file instead; this probes it by running the ffmpeg
    // CLI with no output, which prints "Duration: HH:MM:SS.ms" to stderr before
    // exiting. Results are cached per absolute path for the process lifetime.
    static double probeDuration(const QString& input);

    // Source video resolution in pixels, or false when it cannot be determined.
    // Shares the probe cache with probeDuration (one ffmpeg -i run per file
    // fills both), so asking for both costs a single spawn.
    static bool probeResolution(const QString& input, int& width, int& height);

    // True when probeDuration / probeResolution already hold a cached entry for
    // `input` (path + mtime + size). The stream handler uses this to keep the
    // resolution probe - like the GPU probe - off the server thread.
    static bool probeInfoCached(const QString& input);

    // The backend to actually use for `input`. The VideoToolbox chain is
    // zero-copy (FFmpeg has no scale filter for VT surfaces), so it cannot
    // apply the 1080p-height decoder-safety cap nor force the even dimensions
    // H.264 4:2:0 needs; sources that do not fit are routed to
    // VideoToolboxScaled (VT decode -> software scale -> VT encode), which
    // applies both caps while keeping decode and encode on the GPU. Other
    // backends pass through unchanged.
    static GpuBackend effectiveBackend(const QString& input, GpuBackend backend);

    // Builds the ffmpeg argument list (WITHOUT the program name) that transcodes
    // `input` to a browser-playable H.264 (libx264) + AAC fragmented MP4 written
    // to stdout. Video is capped at 1080p height: oversized sources (SBS / VR
    // rips) make browser decoders trap and take the player page down with them
    // (see the -vf scale cap in the implementation). Pure / deterministic so it
    // can be unit-tested.
    //
    // `startSeconds` > 0 makes ffmpeg start the transcode at that position of
    // the input (-ss BEFORE -i: a fast demuxer seek - it jumps to the nearest
    // keyframe before the target and decodes forward to the exact position).
    // This is how seeking works on the non-seekable transcode pipe: the web
    // player cannot set video.currentTime on a forward-only stream (no HTTP
    // Range), so it restarts the stream at the requested position instead (see
    // HttpHandler::handleTranscodeStream and VideoService.restartTranscodeAt).
    // The muxed stream's timestamps always start at 0 again - the player adds
    // the offset itself (VideoService.positionOffsetSecs) so the timeline, heat
    // map and position reports stay correct.
    //
    // `backend` switches to a hardware pipeline (see gpuBackend): Nvidia uses
    // cuda decode + scale_cuda + h264_nvenc, Vaapi uses VAAPI decode +
    // scale_vaapi + h264_vaapi, VideoToolbox uses a zero-copy VT decode -> VT
    // encode chain with no filter at all, and VideoToolboxScaled uses VT decode
    // + software scale + VT encode for sources the zero-copy chain cannot take
    // (see effectiveBackend for when each is chosen). The default
    // GpuBackend::None keeps the software pipeline that runs everywhere.
    static QStringList buildTranscodeArgs(const QString& input, double startSeconds = 0.0,
                                          GpuBackend backend = GpuBackend::None);

    // LD_LIBRARY_PATH value for the ffmpeg child process (directories joined
    // with ':').
    //
    // The CLI is built against the codec pack's FFmpeg, which is not on the
    // system loader path, and it carries no usable RPATH: FFmpeg's configure
    // cannot be made to emit one (the $ORIGIN in -Wl,-rpath is consumed by
    // make's shell before the linker sees it), and linuxdeploy only patches
    // binaries reachable from the Qt app, so a hand-staged CLI gets none.
    // Without this the child fails to start outright with
    //   "error while loading shared libraries: libavdevice.so.63"
    // and /transcode/<path> never works.
    //
    // Both deployment layouts are covered by adding the "lib" directory beside
    // the binary's own directory: the codec pack is <prefix>/bin + <prefix>/lib,
    // the AppImage is usr/bin + usr/lib.
    static QString librarySearchPaths();

    // Starts `ffmpeg buildTranscodeArgs(input, startSeconds)` as a child of `parent`.
    //  - onChunk receives each block of encoded data read from stdout.
    //  - onFinished is called once when the process exits (exitCode / status).
    //  - isCanceled (optional) is polled before each chunk; when it returns true
    //    the process is killed (client disconnected) and no more chunks are
    //    delivered.
    //  - startSeconds > 0 seeks the input to that position before transcoding
    //    (see buildTranscodeArgs); 0 transcodes the whole file from the start.
    // The returned QProcess is owned by `parent` and deleteLater()'d when it
    // finishes; nullptr is returned if no ffmpeg binary is available.
    static QProcess* startTranscode(const QString& input, QObject* parent,
                                    std::function<void(QByteArray)> onChunk,
                                    std::function<void(int exitCode, QProcess::ExitStatus status)> onFinished,
                                    std::function<bool()> isCanceled = nullptr,
                                    double startSeconds = 0.0,
                                    GpuBackend backend = GpuBackend::None);
};

#endif // TRANSCODER_H