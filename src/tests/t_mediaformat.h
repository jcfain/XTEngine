#ifndef T_MEDIAFORMAT_H
#define T_MEDIAFORMAT_H

#include <QObject>

// Unit tests for MediaFormat: the FFmpeg codec probe.
//
// probeFFmpegCodecs() is a static that dlopens the FFmpeg library the Qt media
// backend uses. The test only asserts the probe returns a well-formed result
// (it may report FFmpeg unavailable on systems without it) and never crashes.
class T_MediaFormat : public QObject
{
    Q_OBJECT

private slots:
    void probeReturnsConsistentResult();
};

#endif // T_MEDIAFORMAT_H
