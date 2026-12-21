#ifndef HTTPHANDLER_H
#define HTTPHANDLER_H

#include <QHttpServer>
#include <QTcpServer>
#include <QTimer>
#include <QBuffer>
#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMutex>
#include <QSet>
#include <QtConcurrent/QtConcurrent>

#include "websockethandler.h"
#include "medialibraryhandler.h"
#include "../struct/ConnectionChangedSignal.h"
#include "../lookup/ChannelType.h"
#include "XTEngine_global.h"

class XTENGINE_EXPORT HttpHandler : public QObject
{
    Q_OBJECT
signals:
    void error(QString error);
    void settingChange(QString settingName, QVariant value);
    void mediaAction(QString action);
    void actionExecuted(QString action, QString spokenText, QVariant value);
    void xtpWebPacketReceive(QByteArray data);
    void tcode(QString tcode);
    void connectOutputDevice(ConnectionInterface deviceName, bool checked);
    void connectInputDevice(ConnectionInterface deviceName, bool checked);
    void restartService();
    void cleanupThumbs();
    void skipToMoneyShot();
    void skipToNextAction();
    void channelPositionChange(QString channel, int position, int time, ChannelTimeType timeType);
    void scriptTogglePaused(bool paused);
    void heatmapGenerated(QString svg);
    // Current playback position of the external player (HereSphere/DeoVR),
    // forwarded from the sync packets so the web external player UI can show
    // a position indicator on the heat map. `id` is the playing media item,
    // so a client that opens while a session is running can adopt it from
    // this same stream (see ExternalPlayerComponent).
    void externalMediaPosition(qint64 time, qint64 duration, bool playing, double playbackSpeed, QString id);
    void swapScript(ScriptInfo script);
    void clean1024();
    void updateMetadata(LibraryListItemMetaData258 value);
    void setMoneyShot(QString itemID, qint64 pos);

public slots:
    void on_DeviceConnection_StateChange(ConnectionChangedSignal status);
    void stopAllMedia();
    void onSettingChange(QString settingName, QVariant value);
    void itemUpdated(const LibraryListItem27* item, const QVector<int>& roles);

public:
    HttpHandler(MediaLibraryHandler* mediaLibraryHandler, QObject *parent = nullptr);
    ~HttpHandler();
    bool listen();
    void handleRoot(const QHttpServerRequest &req, QHttpServerResponder &responder);
    QHttpServerResponse handleFile(const QUrl &url, const QHttpServerRequest &request);
    void handleAuth(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleActiveSessions(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleExpireSession(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleLogout(const QHttpServerRequest &req, QHttpServerResponder &responder);
    QFuture<QHttpServerResponse> handleVideoStream(const QHttpServerRequest &req);
    // Live H.264/AAC transcode of a library item for browsers that cannot play
    // the source codec. Streams the ffmpeg output as a chunked response, so the
    // responder is moved into a shared_ptr and used after this returns.
    void handleTranscodeStream(const QHttpServerRequest &req, QHttpServerResponder &&responder);
    // Duration of a media item as JSON ({"duration": <seconds>}). The web player
    // needs this because a transcode stream cannot carry its own duration - see
    // Transcoder::probeDuration.
    void handleTranscodeDuration(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleMediaList(const QHttpServerRequest &req, QHttpServerResponder &responder);
    QHttpServerResponse handleThumbFile(const QHttpServerRequest &req);
    void handleFunscriptFile(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleSettings(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleChannels(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleAvailableSerialPorts(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleMediaActions(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleTCodeCommands(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleSettingsUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleMediaItemMetadataUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleTCodeCommandsUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder);
    QHttpServerResponse handleSubtitle(const QHttpServerRequest &req);
    void handleExportedList(const QHttpServerRequest &req, QHttpServerResponder &responder);
    QHttpServerResponse handleDownloadExported(const QHttpServerRequest &req);


    void handleChannelsUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleDeviceConnected(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleConnectDevice(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleTCodeIn(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleDeo(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleHereSphere(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleWebTimeUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder);
    void handleDeleteExported(const QHttpServerRequest &req, QHttpServerResponder &responder);


    void sendWebSocketTextMessage(QString command, QString message = nullptr);

private:
    QHttpServer* _server = 0;
    QMimeDatabase mimeDatabase;
    WebSocketHandler* _webSocketHandler = 0;
    MediaLibraryHandler* _mediaLibraryHandler = 0;
    bool _libraryLoaded = false;
    QString _libraryLoadingStatus = "Loading...";
    // QMutex _mutex;
    QMutex m_fileMutex;
    QHash<QString, QDateTime> m_authenticated;
    QStringList m_authenticatedForMedia;
    // Sessions created with "Remember me" checked. These persist (no idle
    // expiry); all other sessions expire after m_sessionTimeout of inactivity.
    QSet<QString> m_rememberMeSessions;
    // FIFO of sessionIDs for WebSocket upgrades that are about to connect. The
    // upgrade verifier (which has the cookie) and the connection callback (which
    // has the socket) are separate, so we bridge them with this queue.
    QStringList m_pendingWebSocketSessions;
    QTimer m_sessionPolice;
    int m_sessionTimeoutInSecs = 3600; // 1 hr
    QString m_hostAddress;

    // Last position (ms) reported by the external player, cached from the
    // externalMediaPosition updates so a client connecting later can be sent
    // the current position immediately (see on_webSocketClient_Connected).
    qint64 m_externalPlayerTime = 0;

    // /media response cache: the serialized library is rebuilt lazily and only
    // when it changes, so repeat requests are served from cache (or a 304).
    QJsonDocument m_mediaListCache;
    quint64 m_mediaListVersion = 0;
    bool m_mediaListDirty = true;
    QMutex m_mediaListMutex;

    QJsonObject createMediaObject(const LibraryListItem27& libraryListItem, QString hostAddress);
    void rebuildMediaListCache();
    void invalidateMediaListCache();
    // Persistent cache-bust version for a thumb file (mtime + size tie-breaker).
    // 0 = no version (e.g. "://..." resource thumbs).
    qint64 thumbFileVersion(const QString &thumbFile);
    QJsonObject createDeoObject(const LibraryListItem27& libraryListItem, QString hostAddress);
    QJsonObject createHeresphereObject(const LibraryListItem27&  libraryListItem, QString hostAddress);
    QJsonObject createSelectedChannels();
    QJsonDocument createError(QString message);
    void on_webSocketClient_Connected(QWebSocket* client);
    void onSetLibraryLoaded();
    void onSetLibraryLoading();
    void onLibraryLoadingStatusChange(QString message);
    bool isAuthenticated(const QHttpServerRequest &req);
    bool isSessionValid(const QString &sessionID);
    void touchSession(const QString &sessionID);
    QString getURL(const QHttpServerRequest &request);
    QString getCookie(const QHttpServerRequest &request, const QString& name);
    void sendFile(QHttpServerResponder &responder, const QString &path);
    void sendFile(QHttpServerResponder &responder, QHttpHeaders& headers, const QString &path);
    // void sendFile(const QByteArray &byte);
    // void sendFile(const QIODevice &device);
    QHttpServerResponse sendFile(const QString &path);
    QHttpServerResponse sendFile(const QString &path, QHttpHeaders& headers);
    void inputDeviceConnectionChange(QJsonObject object);
    void outputDeviceConnectionChange(QJsonObject object);

};

#endif // HTTPHANDLER_H
