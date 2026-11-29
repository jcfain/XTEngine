#ifndef XMEDIASTATEHANDLER_H
#define XMEDIASTATEHANDLER_H

#include "XTEngine_global.h"

#include <QObject>
#include <atomic>
#include "../struct/LibraryListItem27.h"

class MediaLibraryHandler;

class XTENGINE_EXPORT XMediaStateHandler// : public QObject
{
    //Q_OBJECT
// signals:
//     void playing(LibraryListItem27* item);
//     void stopped();
public:
    // static XMediaStateHandler* instance();
    static void setMediaLibraryHandler(MediaLibraryHandler* libraryHandler);
    static bool isPlaying();
    static bool isExternal();
    //static void setPlaying(LibraryListItem27& playingItem, bool internal = true);
    static void setPlaying(const LibraryListItem27* playingItem, bool internal = true);
    static LibraryListItem27* getPlaying();
    static QString getPlayingID();
    static void stop();
    static void updateDuration(QString mediaPath, qint64 currentPos, qint64 duration);
    static void setPlaybackSpeed(qreal speed);
    static qreal getPlaybackSpeed();

//signals:

private:
    static MediaLibraryHandler* m_libraryHandler;
    static LibraryListItem27 m_playingItem;
    static bool m_isInternal;
    // Written from the main thread and the QtConcurrent worker threads, so it
    // must be atomic for cross-core visibility on weakly-ordered architectures.
    static std::atomic<qreal> m_playbackSpeed;
};

#endif // XMEDIASTATEHANDLER_H
