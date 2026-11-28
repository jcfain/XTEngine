#ifndef MEDIALIBRARYHANDLER_H
#define MEDIALIBRARYHANDLER_H

#include <QObject>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>
#include <QImage>
#include <QAtomicInt>

#include "../struct/LibraryListItem27.h"
#include "../struct/ScriptInfo.h"
#include "../struct/LibraryListItemMetaData258.h"
#include "../tool/medialibrarycache.h"
#include "../tool/thumbextractor.h"

#include "XTEngine_global.h"

class XTENGINE_EXPORT MediaLibraryHandler : public QObject
{
    Q_OBJECT
signals:
    void prepareLibraryLoad();
    void libraryNotFound(QStringList paths);
    void noLibraryFound();
    //void libraryItemFound(LibraryListItem27 item);
    void libraryLoadingStatus(QString message);
    void libraryLoading();
    void libraryLoaded();
    void libraryStopped();
    void libraryChange();
    void itemAdded(int index, int newSize);
    void itemRemoved(int index, int newSize);
    void itemRemoved(QString itemID);
    void itemUpdated(int index, QVector<int> roles);
    //void playListItem(LibraryListItem27 item);

    void backgroundProcessStateChange(QString message, float percentage);
    void thumbProcessBegin();
    void thumbProcessEnd();
    void metadataProcessBegin();
    void metadataProcessEnd();
    void cleanUpThumbsFinished();
    void cleanUpThumbsFailed();
    void saveNewThumbLoading(LibraryListItem27 item);
    void saveNewThumb(LibraryListItem27 item, QString thumbFile);
    void saveThumbError(LibraryListItem27 item, QString error);
//    void frameExtracted(LibraryListItem27 item, bool vrMode, QImage frame);
//    void frameExtractedError(LibraryListItem27 item, bool vrMode, const QString &errorMessage);
//    void videoLoadError(LibraryListItem27 item, bool vrMode, QtAV::AVError er);
public:
    MediaLibraryHandler(QObject* parent = nullptr);
    ~MediaLibraryHandler();
    void saveSingleThumb(QString id, qint64 position = -1);
    bool thumbProcessRunning();
    void processThumbs();
    // Clears the cached thumb extract errors of every item in the current
    // library cache (persisted with a single settings sync) and then runs the
    // full thumb process, so items that previously failed get retried.
    // Returns false when a library process is already running.
    bool retryFailedThumbs();
    void processThumb(ThumbExtractor* preview, LibraryListItem27& item, qint64 position = -1);
    // void startThumbProcess(bool vrMode = false);
    void stopThumbProcess();
    void loadLibraryAsync();
    bool isLibraryProcessing();
    bool isLoadingMediaPaths();
    bool isThumbProcessRunning();
    bool isMetadataProcessing();
    bool isThumbCleanupRunning();
    void stopLibraryLoading();
    LibraryListItem27 setupPlaylistItem(QString name);
    LibraryListItem27 setupTempExternalItem(QString mediapath, QString scriptPath = nullptr, quint64 duration = 0);
    void updateItem(LibraryListItem27 item, QVector<int> roles, bool notify = true);
    void updateItem(int index, QVector<int> roles);
    void removeFromCache(LibraryListItem27 item);
    void addItemFront(LibraryListItem27 item);
    void addItemBack(LibraryListItem27 item);
    void deleteItem(const QString& itemID, QStringList& errors);
    MediaLibraryCache* getLibraryCache();
    QList<LibraryListItem27> getPlaylist(QString name);
    void fixPlaylist(QString name);
    //QList<LibraryListItem27> getVRLibraryCache();
    void setLiveProperties(LibraryListItem27 &item);
    void lockThumb(LibraryListItem27 &item);
    void unlockThumb(LibraryListItem27 &item);
    QString getScreenType(QString mediaPath);
    QString getStereoMode(QString mediaPath);
    bool isStereo(QString mediaPath);
    LibraryListItem27* findItemByID(QString id);
    LibraryListItem27* findItemByNameNoExtension(QString nameNoExtension);
    LibraryListItem27* findItemByName(QString name);
    LibraryListItem27* findItemByMediaPath(QString mediaPath);
    LibraryListItem27* findItemByPartialMediaPath(QString partialMediaPath);
    LibraryListItem27* findItemByThumbPath(QString thumbPath);
    LibraryListItem27* findItemByPartialThumbPath(QString partialThumbPath);
    LibraryListItem27* findItemBySubtitle(QString subtitle);
    LibraryListItem27* findItemByPartialSubtitle(QString partialSubtitle);
    LibraryListItem27* findItemByAltScript(QString value);
    LibraryListItem27* findItemByPartialAltScript(QString value);
    LibraryListItem27* findItemByMetadataKey(QString value);
    LibraryListItem27* findItemByReference(const LibraryListItem27* playListItem);
    int findItemIndexByID(QString id);
    bool isLibraryItemVideo(LibraryListItem27 item);
    void cleanGlobalThumbDirectory();
    void findAlternateFunscripts(LibraryListItem27& item);
    QList<ScriptInfo> filterAlternateFunscriptsForMediaItem(const LibraryListItem27* item);
    bool metadataProcessing();
    void processMetadata(LibraryListItem27 &item);
    void startMetadataProcess(bool fullProcess = false);
    void startMetadataCleanProcess();
    void startMetadata1024Cleanup();
    // Stops every background sub-process (loading / thumbs / metadata / thumb
    // cleanup) and blocks until each worker has fully exited. Exposed so
    // XTEngine can drain the workers in its destructor body, i.e. BEFORE the
    // QSettings child is destroyed, preventing a use-after-free on exit.
    void stopAllSubProcesses();

private:
    int _libraryItemIDTracker = 1;
    bool _thumbProcessIsRunning = false;
    int _thumbNailSearchIterator = 0;
    // Set during shutdown (stopThumbProcess) so the in-flight thumb worker bails
    // out of its blocking extract() loops quickly, guaranteeing the worker is
    // dead before QSettings / QThreadPool are torn down (prevents a use-after-free
    // in storeMediaMetaDatas -> QSettings::setValue on exit).
    QAtomicInt m_thumbStopRequested = 0;
    MediaLibraryCache m_mediaLibraryCache;
    //QList<LibraryListItem27> _cachedVRItems;
    QFuture<void> _metadataFuture;
    QFuture<void> _loadingLibraryFuture;
    QFuture<void> m_thumbCleanupFuture;
    QFuture<void> m_thumbProcessFuture;
    QTimer _thumbTimeoutTimer;

    void on_load_library(QStringList paths, bool vrMode);
    //void saveThumbs(QList<LibraryListItem27> items, qint64 position = 0, bool vrMode = false);
    void onPrepareLibraryLoad();
    void onLibraryItemFound(LibraryListItem27 item);
    // void onSaveThumb(QString itemID, bool vrMode, QString errorMessage = nullptr);
    void setThumbPath(LibraryListItem27 &item);
    bool setLocalThumbPath(LibraryListItem27 &item);
    // Assigns the thumb file and (re)computes the animatedThumb flag from the
    // file header. All thumbFile assignments go through this so the flag is
    // always in sync (also used by the XTP Qt widget).
    void applyThumbFile(LibraryListItem27 &item, const QString &thumbFile);
    void setThumbState(ThumbState state, LibraryListItem27 &item);
    // void saveNewThumbs(bool vrMode = false);
    // void saveThumb(LibraryListItem27 &item, qint64 position = 0, bool vrMode = false);
    void assignID(LibraryListItem27 &item);

    LibraryListItem27 createLibraryListItemFromFunscript(QString funscript);
    void stopThumbCleanupProcess();
    void processMetadata(LibraryListItem27 &item, bool &metadataChanged, QVector<int> &rolesChanged, bool fullProcess = false);
    void stopMetadataProcess();
    bool updateToolTip(LibraryListItem27 &item);
    bool discoverMultiAxis(LibraryListItem27 &item);
    void updateScriptMetadata(LibraryListItem27 &item);
};

#endif // MEDIALIBRARYHANDLER_H
