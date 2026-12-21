#include "httphandler.h"
#include <QUuid>
#include <QNetworkCookie>
#include <QUrlQuery>
#include <memory>
#include "../tool/transcoder.h"
#include "../tool/imagefactory.h"
#include "settingshandler.h"
#include "funscripthandler.h"
#include "../tool/medialibrarycache.h"
#include "xmediastatehandler.h"
#include <csignal>
#include <QTimer>
#include <QtConcurrent/QtConcurrent>
#include <functional>
#ifndef Q_OS_WIN
#include <execinfo.h>
#include <unistd.h>
#endif
// #include "xtpwebhandler.h"
// #include "../tool/videoformat.h"

#ifndef Q_OS_WIN
// Diagnostic SIGPIPE handler: proves the disposition is installed, captures a
// backtrace to stderr the instant SIGPIPE is delivered, then ignores the signal
// so the process survives. This is temporary -- once the offending write site is
// identified it can be swapped back to a plain SIG_IGN.
static void sigpipeDiagnosticHandler(int)
{
    // write() is async-signal-safe; qInfo/printf are not.
    const char msg[] = "\n=== SIGPIPE received: client aborted a socket write ===\n";
    ssize_t w = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)w;

    void* frames[64];
    int n = backtrace(frames, 64);
    // backtrace_symbols_fd is not strictly async-signal-safe, but it is the
    // standard tool for pinpointing the offending write site from a signal.
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
}
#endif

#ifndef Q_OS_WIN
// Resident set size of this process in MiB, for the event-loop heartbeat.
qint64 residentMemoryMiB()
{
    QFile statm("/proc/self/statm");
    if(!statm.open(QIODevice::ReadOnly))
        return -1;
    const QStringList fields = QString::fromLatin1(statm.readAll()).split(' ', Qt::SkipEmptyParts);
    if(fields.size() < 2)
        return -1;
    return fields.at(1).toLongLong() * sysconf(_SC_PAGESIZE) / (1024 * 1024);
}
#endif

HttpHandler::HttpHandler(MediaLibraryHandler* mediaLibraryHandler, QObject *parent) : QObject(parent)
{
#ifndef Q_OS_WIN
    // Install a SIGPIPE disposition so a client that cancels an in-flight
    // request (e.g. a page refresh aborting a response/stream) doesn't kill the
    // process. Writes then fail with EPIPE, which Qt handles cleanly.
    //
    // sigaction() is used instead of signal() because signal() has
    // implementation-defined semantics on some platforms (the handler can be
    // reset to SIG_DFL after delivery) and can be clobbered by other libraries.
    //
    // NOTE: this is a DIAGNOSTIC handler (logs a backtrace) so we can confirm
    // the disposition is actually in effect and find the exact write site.
    struct sigaction sa;
    sa.sa_handler = sigpipeDiagnosticHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    int saResult = sigaction(SIGPIPE, &sa, nullptr);
    LogHandler::Info(QString("HttpHandler: SIGPIPE disposition installed (sigaction result=%1; 0=ok, -1=failed)").arg(saResult));
#endif

    _mediaLibraryHandler = mediaLibraryHandler;



    _webSocketHandler = new WebSocketHandler(this);

    connect(SettingsHandler::instance(), &SettingsHandler::tagsChanged, this, [this]() {
        QJsonObject obj;
        QJsonArray userTags;
        QJsonArray smartTags;
        foreach(auto tag, SettingsHandler::getUserTags()) {
            userTags.append(tag);
        }
        foreach(auto tag, SettingsHandler::getUserSmartTags()) {
            smartTags.append(tag);
        }
        obj["userTags"] = userTags;
        obj["smartTags"] = smartTags;
        _webSocketHandler->sendCommand("tagsUpdate", obj);
        invalidateMediaListCache();
    });
    // Any server setting that is embedded in the media objects (e.g. thumb size)
    // changes the serialized /media payload, so mark the cache dirty.
    connect(SettingsHandler::instance(), &SettingsHandler::settingChange, this, [this](QString, QVariant) {
        invalidateMediaListCache();
    });
    connect(SettingsHandler::instance(), &SettingsHandler::settingsExported, this, [this](QString message, QString path, bool success) {
        QJsonObject obj;
        obj["message"] = message;
        obj["path"] = path;
        obj["success"] = success;
        _webSocketHandler->sendCommand("settingsExported", obj);
    });
    connect(SettingsHandler::instance(), &SettingsHandler::settingsImported, this, [this](QString message, QString path, bool success) {
        QJsonObject obj;
        obj["message"] = message;
        obj["path"] = path;
        obj["success"] = success;
        _webSocketHandler->sendCommand("settingsImported", obj);
        // Only auto-restart for WebUI-initiated imports. The WebSocketHandler
        // arms the guard when a "settingsQuickImport" request arrives; a
        // desktop-UI import (Import) never sets it and relies on
        // SettingsDialog's own restart prompt. Consume the guard here so a
        // failed import (or a later desktop import) can't trigger a restart.
        bool pendingRestart = _webSocketHandler->pendingWebImportRestart();
        _webSocketHandler->clearPendingWebImportRestart();
        if(success && pendingRestart)
        {
            QTimer::singleShot(500, [this]() {
                SettingsHandler::Restart();
            });
        }
    });
    connect(SettingsHandler::instance(), &SettingsHandler::messageSend, this, [this](QString message, XLogLevel loglevel) {
        QJsonObject obj;
        obj["message"] = message;
        obj["loglevel"] = (int)loglevel;
        _webSocketHandler->sendCommand("messageSend", obj);
    });

    connect(_webSocketHandler, &WebSocketHandler::clean1024, this, &HttpHandler::clean1024);
    connect(_webSocketHandler, &WebSocketHandler::connectOutputDevice, this, &HttpHandler::connectOutputDevice);
    connect(_webSocketHandler, &WebSocketHandler::connectInputDevice, this, &HttpHandler::connectInputDevice);
    connect(_webSocketHandler, &WebSocketHandler::tcode, this, &HttpHandler::tcode);
    connect(_webSocketHandler, &WebSocketHandler::setChannelRange, this, [](QString channelName, int min, int max) {
        TCodeChannelLookup::setChannelRange(channelName, min, max);
    });
    connect(_webSocketHandler, &WebSocketHandler::changeChannelProfile, this, [](QString name) {
        if(TCodeChannelLookup::getSelectedChannelProfile() != name)
            TCodeChannelLookup::setSelectedChannelProfile(name);
    });
    connect(_webSocketHandler, &WebSocketHandler::addChannelProfile, this, [](QString name) {
        if(!TCodeChannelLookup::hasProfile(name))
            TCodeChannelLookup::addChannelsProfile(name);
    });
    connect(_webSocketHandler, &WebSocketHandler::deleteChannelProfile, this, [](QString name) {
        if(TCodeChannelLookup::hasProfile(name))
            TCodeChannelLookup::deleteChannelsProfile(name);
    });
    connect(_webSocketHandler, &WebSocketHandler::cloneChannelProfile, this, [](QString fromName, QString toName) {
        if(TCodeChannelLookup::hasProfile(fromName))
            TCodeChannelLookup::copyChannelsProfile(toName, fromName);
    });
    connect(_webSocketHandler, &WebSocketHandler::newWebSocketConnected, this, &HttpHandler::on_webSocketClient_Connected);
    // A live WebSocket keeps its session alive (see touchSession).
    connect(_webSocketHandler, &WebSocketHandler::clientActivity, this, &HttpHandler::touchSession);
    connect(_webSocketHandler, &WebSocketHandler::restartService, this, &HttpHandler::restartService);
    connect(_webSocketHandler, &WebSocketHandler::skipToMoneyShot, this, &HttpHandler::skipToMoneyShot);
    connect(_webSocketHandler, &WebSocketHandler::skipToNextAction, this, &HttpHandler::skipToNextAction);
    connect(_webSocketHandler, &WebSocketHandler::saveSingleThumb, this, [this](QString itemID, qint64 pos) {
        _mediaLibraryHandler->saveSingleThumb(itemID, pos);
    });
    connect(_webSocketHandler, &WebSocketHandler::setMoneyShot, this, &HttpHandler::setMoneyShot);
    connect(_webSocketHandler, &WebSocketHandler::cleanupThumbs, this, &HttpHandler::cleanupThumbs);
    connect(_webSocketHandler, &WebSocketHandler::reloadLibrary, _mediaLibraryHandler, &MediaLibraryHandler::loadLibraryAsync);
    connect(_webSocketHandler, &WebSocketHandler::startMetadataProcess, this, [this]() {
        if(!_mediaLibraryHandler->isLibraryProcessing() &&
            !_mediaLibraryHandler->metadataProcessing() &&
            !_mediaLibraryHandler->thumbProcessRunning())
        {
            connect(_mediaLibraryHandler, &MediaLibraryHandler::metadataProcessEnd, this, [this]() {
                disconnect(_mediaLibraryHandler, &MediaLibraryHandler::metadataProcessEnd, this, nullptr);
                _webSocketHandler->sendCommand("metadataProcessingFinished");
            });
            _mediaLibraryHandler->startMetadataProcess(true);
        }
    });
    connect(_webSocketHandler, &WebSocketHandler::cleanupMetadata, this, [this]() {
        if(!_mediaLibraryHandler->isLibraryProcessing() &&
            !_mediaLibraryHandler->metadataProcessing() &&
            !_mediaLibraryHandler->thumbProcessRunning())
        {
            _mediaLibraryHandler->startMetadataCleanProcess();
        }
    });
    connect(_webSocketHandler, &WebSocketHandler::retryFailedThumbs, this, [this]() {
        if(!_mediaLibraryHandler->retryFailedThumbs())
            _webSocketHandler->sendUserWarning(tr("Please wait for the current media library process to complete!"));
    });
    connect(_webSocketHandler, &WebSocketHandler::processMetadata, this, [this](QString metadataKey) {
        if(!_mediaLibraryHandler->metadataProcessing()) {
            auto item = _mediaLibraryHandler->findItemByMetadataKey(metadataKey);
            if(item) {
                _mediaLibraryHandler->processMetadata(*item);
                invalidateMediaListCache();
            } else
                _webSocketHandler->sendError(tr("Unknown library item"));
        } else {
            _webSocketHandler->sendUserWarning(tr("Please wait for metadata process to complete!"));
        }
    });
    connect(_webSocketHandler, &WebSocketHandler::mediaAction, this, &HttpHandler::mediaAction);
    connect(_webSocketHandler, &WebSocketHandler::swapScript, this, &HttpHandler::swapScript);
    connect(_webSocketHandler, &WebSocketHandler::stopMedia, this, [this]() {
        XMediaStateHandler::stop();
    });
    connect(_webSocketHandler, &WebSocketHandler::playMedia, this, [this](QString id) {
        if(id.isEmpty())
        {
            QString error = tr("Failed to set playing item because media item ID was empty.");
            LogHandler::Error(error);
            _webSocketHandler->sendError(error);
            return;
        }
        auto itemRef = _mediaLibraryHandler->findItemByID(id);
        if(!itemRef) {
            // QString error = "No external item found in media library for ID. Setting up temporary item for: "+id;
            // LogHandler::Error(error);
            // _webSocketHandler->sendError(error);
            // _mediaLibraryHandler->setupTempExternalItem(mediaPath, funscriptPath, mediaDuration);
            // itemRef = _mediaLibraryHandler->findItemByName(fileName);
            // XMediaStateHandler::setPlaying(itemRef);
            XMediaStateHandler::stop();// TODO: what to do when item is not found?
        } else {
            XMediaStateHandler::setPlaying(itemRef);
        }
    });

    connect(_webSocketHandler, &WebSocketHandler::settingChange, this, &HttpHandler::settingChange);
    connect(_mediaLibraryHandler, &MediaLibraryHandler::libraryLoading, this, &HttpHandler::onSetLibraryLoading);
    connect(_mediaLibraryHandler, &MediaLibraryHandler::libraryLoadingStatus, this, &HttpHandler::onLibraryLoadingStatusChange);
    connect(_mediaLibraryHandler, &MediaLibraryHandler::libraryLoaded, this, &HttpHandler::onSetLibraryLoaded);

    connect(_mediaLibraryHandler, &MediaLibraryHandler::saveThumbError, this, [this](LibraryListItem27 item, QString error) {_webSocketHandler->sendUpdateThumb(item.ID, ERROR_IMAGE, error);});
    connect(_mediaLibraryHandler, &MediaLibraryHandler::saveNewThumb, this, [this](LibraryListItem27 item, QString thumbFile) {
        QString relativeThumb;
        // Same persistent version as the media list, so the live update and a
        // post-refresh load use the same (cache-busted) URL.
        qint64 thumbVersion = thumbFileVersion(thumbFile);
        if(thumbFile.startsWith(SettingsHandler::getSelectedThumbsDir())) {
            relativeThumb = thumbFile.replace(SettingsHandler::getSelectedThumbsDir(), "");
            _webSocketHandler->sendUpdateThumb(item.ID, relativeThumb, QString(), item.animatedThumb, thumbVersion);
            return;
        }
        auto selectLibraryPaths = SettingsHandler::mediaLibrarySettings->get(LibraryType::MAIN);
        selectLibraryPaths.append(SettingsHandler::mediaLibrarySettings->get(LibraryType::VR));
        foreach (auto path, selectLibraryPaths) {
            if(thumbFile.startsWith(path)) {
                relativeThumb = thumbFile.replace(path, "");
                break;
            }
        }
        _webSocketHandler->sendUpdateThumb(item.ID, relativeThumb, QString(), item.animatedThumb, thumbVersion);
    });
    connect(_mediaLibraryHandler, &MediaLibraryHandler::itemUpdated, this, [this](int index, QVector<int> roles) {
        if(_mediaLibraryHandler->isLibraryProcessing() || index < 0)
            return;
        _mediaLibraryHandler->getLibraryCache()->lockForRead();
        auto item = _mediaLibraryHandler->getLibraryCache()->at(index);
        itemUpdated(&item, roles);
        invalidateMediaListCache();
    });
    connect(_mediaLibraryHandler, &MediaLibraryHandler::itemAdded, this, [this](int index, int newSize) {
        if(_mediaLibraryHandler->isLibraryProcessing() || index < 0)
            return;
        _mediaLibraryHandler->getLibraryCache()->lockForRead();
        auto item = _mediaLibraryHandler->getLibraryCache()->at(index);
        QJsonDocument doc(createMediaObject(item, m_hostAddress));
        _mediaLibraryHandler->getLibraryCache()->unlock();
        QString itemJson = QString(doc.toJson(QJsonDocument::Compact));
        _webSocketHandler->sendAddItem(itemJson);
        invalidateMediaListCache();
    });
    connect(_mediaLibraryHandler, QOverload<QString>::of(&MediaLibraryHandler::itemRemoved), this, [this](QString itemID) {
        QJsonObject ret;
        ret["itemID"] = itemID;
        _webSocketHandler->sendCommand("deleteItem", ret);
        invalidateMediaListCache();
    });
    connect(_webSocketHandler, &WebSocketHandler::deleteMediaItem, this, [this](QString itemID) {
        QStringList errors;
        _mediaLibraryHandler->deleteItem(itemID, errors);
        if(!errors.empty()) {
            QString errorString = tr("There was errors when deleteing the media item.<br>");
            errorString += errors.join("<br>");
            _webSocketHandler->sendError(errorString);
        }
    });
    connect(_mediaLibraryHandler, &MediaLibraryHandler::backgroundProcessStateChange, this, [this](QString message, float percentage) {
        QJsonObject obj;
        obj["message"] = message;
        obj["percentage"] = percentage;
        _webSocketHandler->sendCommand("statusOutput", obj);
    });
    connect(_mediaLibraryHandler, &MediaLibraryHandler::saveNewThumbLoading, this, [this](LibraryListItem27 item) {_webSocketHandler->sendUpdateThumb(item.ID, LOADING_CURRENT_IMAGE);});

    // connect(_mediaLibraryHandler, &MediaLibraryHandler::thumbProcessBegin, this, [this]() {onLibraryLoadingStatusChange("Loading thumbs...");});

    connect(TCodeChannelLookup::instance(), &TCodeChannelLookup::channelProfileChanged, this, [this](QMap<QString, ChannelModel33>* channelProfile) {
        sendWebSocketTextMessage("channelProfileChanged", TCodeChannelLookup::getSelectedChannelProfile());
    });

    // config.port = SettingsHandler::getHTTPPort();
    // config.requestTimeout = 20;
    // if(LogHandler::getUserDebug())
    //     config.verbosity = HttpServerConfig::Verbose::All;
    // config.maxMultipartSize = 512 * 1024 * 1024;
    _server = new QHttpServer(this);
    connect(this, &HttpHandler::channelPositionChange, this, [this](QString channel, int position, int time, ChannelTimeType timeType){
        QJsonObject obj;
        obj["channel"] = channel;
        obj["position"] = position;
        obj["time"] = time;
        obj["timeType"] = (uint8_t)timeType;
        _webSocketHandler->sendCommand("channelPositionChange", obj);
    });

    connect(this, &HttpHandler::scriptTogglePaused, this, [this](bool paused){
        _webSocketHandler->sendScriptPaused(paused);
    });

    connect(this, &HttpHandler::heatmapGenerated, this, [this](QString svg){
        if(svg.isEmpty())
            return;
        QJsonObject obj;
        obj["svg"] = svg;
        _webSocketHandler->sendCommand("heatmap", obj);
    });

    connect(this, &HttpHandler::externalMediaPosition, this, [this](qint64 time, qint64 duration, bool playing, double playbackSpeed, QString id){
        // Cache the position so a client connecting later can be sent the
        // current position immediately (see on_webSocketClient_Connected).
        m_externalPlayerTime = time;
        QJsonObject obj;
        obj["time"] = (qint64)time;
        obj["duration"] = (qint64)duration;
        obj["playing"] = playing;
        obj["playbackSpeed"] = playbackSpeed;
        // The playing media item, so a client that opens while a session is
        // running can adopt it from this same stream (no separate message).
        obj["id"] = id;
        _webSocketHandler->sendCommand("externalMediaPosition", obj);
    });

    connect(this, &HttpHandler::actionExecuted, this, [this](QString action, QString spokenText, QVariant value){
        QJsonObject obj;
        obj["mediaAction"] = action;
        obj["spokenText"] = spokenText;
        switch(value.metaType().id())
        {
            case QMetaType::Bool:
                obj["value"] = value.toBool();
                break;
            case QMetaType::QString:
                obj["value"] = value.toString();
                break;
            case QMetaType::Double:
                obj["value"] = value.toDouble();
                break;
            case QMetaType::LongLong:
            case QMetaType::ULongLong:
                obj["value"] = value.toString();
                break;
            case QMetaType::Int:
            case QMetaType::UInt:
                obj["value"] = value.toInt();
                break;
        }

        _webSocketHandler->sendCommand("mediaAction", obj);
    });

    _server = new QHttpServer(this);

    // WebSocket upgrades are handled by the HTTP server itself (Qt 6.8+), so the
    // WebSocket shares the HTTP port — no separate QWebSocketServer / port needed.
    // Accept upgrades only on /ws, and only for a valid session (the browser sends
    // the same-origin sessionID cookie on the upgrade request).
    _server->addWebSocketUpgradeVerifier(this, [this](const QHttpServerRequest &request) {
        // The frontend dials ws://host/ws behind a proxy but ws://host:port
        // (root path) for a direct connection, so accept upgrades on any path
        // and rely on the session check for authorization.
        QString sessionID = getCookie(request, "sessionID");
        if (!isSessionValid(sessionID))
            return QHttpServerWebSocketUpgradeResponse::deny();
        // Queue the session so we can associate it with the socket once it's
        // connected (the upgrade callback and the connection callback are
        // separate and the socket isn't available here yet).
        m_pendingWebSocketSessions.append(sessionID);
        return QHttpServerWebSocketUpgradeResponse::accept();
    });
    connect(_server, &QAbstractHttpServer::newWebSocketConnection, this, [this]() {
        auto ws = _server->nextPendingWebSocketConnection();
        if (ws && _webSocketHandler) {
            QWebSocket* raw = ws.release();
            raw->setParent(_webSocketHandler);
            QString sessionID;
            if (!m_pendingWebSocketSessions.isEmpty())
                sessionID = m_pendingWebSocketSessions.takeFirst();
            _webSocketHandler->handleNewWebSocket(raw, sessionID);
        }
    });

    // config.port = SettingsHandler::getHTTPPort();
    // // config.maxRequestSize =
    // config.requestTimeout = 20;
    // if(LogHandler::getUserDebug())
    //     config.verbosity = HttpServerConfig::Verbose::All;
    // config.maxMultipartSize = 512 * 1024 * 1024;


//    config.errorDocumentMap[HttpStatus::NotFound] = "data/404_2.html";
//    config.errorDocumentMap[HttpStatus::InternalServerError] = "data/404_2.html";
//    config.errorDocumentMap[HttpStatus::BadGateway] = "data/404_2.html";

    QString extensions;
    extensions += SettingsHandler::getVideoExtensions().join("|");
    extensions += "|";
    extensions += SettingsHandler::getAudioExtensions().join("|");
    _server->route("/", QHttpServerRequest::Method::Get,  this, &HttpHandler::handleRoot);
    _server->route("/ping", QHttpServerRequest::Method::Get, this, [this](const QHttpServerRequest &request, QHttpServerResponder &responder) {
        responder.write(QHttpServerResponse::StatusCode::Ok);
    });
    _server->route("/auth", QHttpServerRequest::Method::Post, this, &HttpHandler::handleAuth);
    _server->route("/settings", QHttpServerRequest::Method::Get, this, &HttpHandler::handleSettings);
    _server->route("/exported", QHttpServerRequest::Method::Get, this, &HttpHandler::handleExportedList);
    _server->route("^/media/(.*\\.(("+extensions+")$))?[.]*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleVideoStream);
    // Duration of a media item, for the transcode fallback's timeline and heat
    // map. The transcode stream carries no duration of its own (a fragmented
    // MP4 piped to the browser cannot seek back to patch its mvhd - see
    // Transcoder::probeDuration), so the player asks here instead. The path is
    // validated against the media library by the handler, as for /transcode.
    _server->route("^/transcodeduration/.*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleTranscodeDuration);
    // Live transcode fallback (see handleTranscodeStream). Same extension
    // set as /media so only real media paths reach the ffmpeg spawn.
    _server->route("^/transcode/(.*\\.(("+extensions+")$))?[.]*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleTranscodeStream);
    _server->route("^/media/(.*\\.(("+SettingsHandler::getSubtitleExtensions().join("|")+")$))?[.]*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleSubtitle);
    _server->route("^/exported/(.*\\.((json)$))?[.]*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleDownloadExported);
    _server->route("^/media$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleMediaList);
    _server->route("^/thumb/.*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleThumbFile);
    _server->route("^/funscript/(.*\\.((funscript)$))?[.]*$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleFunscriptFile);
    _server->route("^/deotest$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleDeo);
    _server->route("^/channels$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleChannels);
    _server->route("^/availableSerialPorts$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleAvailableSerialPorts);
    _server->route("^/mediaActions$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleMediaActions);
    _server->route("^/tcodeCommands$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleTCodeCommands);
    _server->route("^/logout$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleLogout);
    _server->route("^/activeSessions$", QHttpServerRequest::Method::Get, this, &HttpHandler::handleActiveSessions);
    _server->route("^/settings$", QHttpServerRequest::Method::Post, this, &HttpHandler::handleSettingsUpdate);
    _server->route("^/mediaItemMetadata$", QHttpServerRequest::Method::Post,  this, &HttpHandler::handleMediaItemMetadataUpdate);
    _server->route("^/tcodeCommands$", QHttpServerRequest::Method::Post,  this, &HttpHandler::handleTCodeCommandsUpdate);
    _server->route("^/channels$", QHttpServerRequest::Method::Post, this, &HttpHandler::handleChannelsUpdate);
    _server->route("^/xtpweb$",QHttpServerRequest::Method::Post, this, &HttpHandler::handleWebTimeUpdate);
    _server->route("^/heresphere$", QHttpServerRequest::Method::Post, this, &HttpHandler::handleHereSphere);
    _server->route("^/expireSession$", QHttpServerRequest::Method::Post, this, &HttpHandler::handleExpireSession);
    _server->route("^/exported$", QHttpServerRequest::Method::Post, this, &HttpHandler::handleDeleteExported);

    _server->route("/<arg>", QHttpServerRequest::Method::Get,  this, &HttpHandler::handleFile);

    // Event-loop heartbeat. The transcode stream pushes chunks from ffmpeg's
    // readyRead on this thread, some sync paths block it (waitForFinished), and
    // QHttpServerResponder exposes no backpressure at all - a transcode that
    // outruns the browser buffers without limit in the socket layer. If this
    // loop ever stalls, every HTTP client sees late, bursty traffic (the
    // player's 1s state POST, the sync ticks), so measure it instead of
    // guessing: warn on any lag over a quarter second, and report resident
    // memory every ten seconds so unbounded buffering shows up early.
    {
        QTimer* heartbeat = new QTimer(this);
        auto lastTick = std::make_shared<qint64>(QDateTime::currentMSecsSinceEpoch());
        auto ticks = std::make_shared<int>(0);
        connect(heartbeat, &QTimer::timeout, this, [heartbeat, lastTick, ticks]() {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const qint64 lag = now - *lastTick - 1000;
            *lastTick = now;
            if(lag > 250)
                LogHandler::Warn("HttpHandler: event loop stalled for " + QString::number(lag) + " ms");
            if(++(*ticks) % 10 == 0) {
#ifndef Q_OS_WIN
                LogHandler::Debug("HttpHandler: loop healthy, resident memory " + QString::number(residentMemoryMiB()) + " MiB");
#endif
            }
        });
        heartbeat->start(1000);
    }
}
bool HttpHandler::listen()
{
    // if(!_server->listen(QHostAddress::Any, SettingsHandler::getHTTPPort())) {
    //     emit error("Error listening on port "+ QString::number(SettingsHandler::getHTTPPort()));
    //     return false;
    // }

    auto tcpserver = std::make_unique<QTcpServer>();
    if (!tcpserver->listen(QHostAddress::Any, SettingsHandler::getHTTPPort()) || !_server->bind(tcpserver.get())) {
        LogHandler::Warn(QCoreApplication::translate("QHttpServer",
                                                     "Http Server failed to listen on a port."));
        return false;
    }

    tcpserver.release();
    return true;
}

HttpHandler::~HttpHandler()
{

}


void  HttpHandler::handleRoot(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    auto root = SettingsHandler::getHttpServerRoot();
    QString newHost = "http://" + request.headers().value("Host", "") + "/";
    {
        QMutexLocker locker(&m_mediaListMutex);
        if(newHost != m_hostAddress) {
            m_hostAddress = newHost;
            m_mediaListDirty = true;
        }
    }
    // Always serve the single SPA entry point. Authentication is enforced on
    // the data/API endpoints, not on which HTML document is served. The app
    // (legacy or Angular) decides whether to show its login screen.
    QString indexPath = root + "/index.html";
    LogHandler::Debug(tr("Sending root: ") +indexPath);
    if(!QFileInfo::exists(indexPath))
    {
        LogHandler::Debug("file does not exist: "+indexPath);
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
    }
    else
    {
        sendFile(responder, indexPath);
    }
}

QHttpServerResponse HttpHandler::handleFile(const QUrl &url, const QHttpServerRequest &request)
{
    auto root = SettingsHandler::getHttpServerRoot();
    auto path = request.url().path();
    // Static web assets are served to everyone (authed or not) so the SPA can
    // load and render its login screen. All data/API endpoints are separate
    // handlers that enforce authentication themselves, so serving the app's
    // static files exposes nothing sensitive.
    if(path.contains("favicon.ico"))
    {
        return sendFile(root+"/favicon.ico");
    }
    QString localPath;
    if(path.startsWith("/:"))
    {
        localPath = path.remove(0,1);
    }
    else
    {
        localPath = root + path;
    }
    if(QFile::exists(localPath))
    {
        return sendFile(localPath);
    }
    else
        return QHttpServerResponse(QHttpServerResponse::StatusCode::BadRequest);
}

void HttpHandler::handleAuth(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    auto body = request.body();
    auto response = QHttpServerResponse::StatusCode::Ok;
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error(tr("XTP Web json response error: ")+error.errorString());
        LogHandler::Error(tr("data: ")+body);
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return;
    }
    else
    {
        if(SettingsHandler::hashedWebPass() == doc["hashedPass"].toString()) {
            QString sessionID = QUuid::createUuid().toString(QUuid::StringFormat::WithoutBraces);

            if(!m_sessionPolice.isActive()) {
                connect(&m_sessionPolice, &QTimer::timeout, this, [this]()
                {
                    QStringList expiredIDs;
                    foreach(QString sessionID, m_authenticated.keys())
                    {
                        // "Remember me" sessions persist; only idle non-remember
                        // sessions expire after the timeout.
                        if (m_rememberMeSessions.contains(sessionID))
                            continue;
                        if(m_authenticated.value(sessionID).addSecs(m_sessionTimeoutInSecs) < QDateTime::currentDateTime())
                        {
                            expiredIDs << sessionID;
                        }
                    }
                    foreach (QString sessionID, expiredIDs)
                    {
                        m_authenticated.remove(sessionID);
                        m_rememberMeSessions.remove(sessionID);
                        // Proactively log the client out (it clears its cookie and
                        // reloads to the login view) instead of waiting for a 401.
                        if (_webSocketHandler)
                            _webSocketHandler->expireSessionClients(sessionID);
                    }
                });
                // Check just past the session timeout (a few seconds after a
                // session is due to expire) so the timeout is honored to within a
                // few seconds. The interval scales with the timeout, so it stays
                // correct if m_sessionTimeoutInSecs changes. (start() takes ms.)
                m_sessionPolice.start((m_sessionTimeoutInSecs + 5) * 1000);
            }

//            root["sessionID"] = sessionID;
            QDateTime dateTime;
            QDateTime createDate = QDateTime::currentDateTime();
            bool remember = doc["remember"].toBool(false);
            QNetworkCookie cookie("sessionID", sessionID.toUtf8());
            cookie.setPath("/");
            // "Remember me" -> persistent cookie (30 days). Otherwise a session
            // cookie that dies when the browser closes.
            if (remember)
                cookie.setExpirationDate(createDate.addDays(30));
            QString lastSessionID = getCookie(request, "sessionID");
            if(!lastSessionID.isEmpty())
            {
                m_authenticated.remove(lastSessionID);
                m_rememberMeSessions.remove(lastSessionID);
            }
            // responder.->setCookie(cookie);
            // request.response->setStatus(QHttpServerResponse::StatusCode::Ok);
            // request.response->compressBody();
            QHttpHeaders headers;
            headers.append(QHttpHeaders::WellKnownHeader::SetCookie, cookie.toRawForm());

            if (remember)
                m_rememberMeSessions.insert(sessionID);
            m_authenticated.insert(sessionID, createDate);
            responder.write(headers, QHttpServerResponse::StatusCode::Ok);
            return;
        } else {
            response = QHttpServerResponse::StatusCode::Unauthorized;
        }
    }
    responder.write(response);
}

void HttpHandler::handleActiveSessions(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    QJsonArray activeSessions;
    foreach(QString sessionID, m_authenticated.keys())
    {
        QJsonObject session;
        session["id"] = sessionID;
        session["lastAccessed"] = m_authenticated.value(sessionID).toString();
        session["expire"] = m_authenticated.value(sessionID).addSecs(m_sessionTimeoutInSecs).toString();
        session["current"] = sessionID == getCookie(request, "sessionID");
        activeSessions.append(session);
    }
    QHttpHeaders headers;
    responder.write(QJsonDocument(activeSessions), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleExpireSession(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(request.query().hasQueryItem("sessionID")) {
        LogHandler::Debug("Auth from query.");
        QString sessionID = getCookie(request, "sessionID");
        if(m_authenticated.contains(sessionID))
        {
            m_authenticated.remove(sessionID);
            m_rememberMeSessions.remove(sessionID);
        }
        else {
            responder.write(QHttpServerResponse::StatusCode::BadRequest);
            return;
        }
    }
    else {
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return;
    }
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleLogout(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    QString sessionID = getCookie(request, "sessionID");
    m_authenticated.remove(sessionID);
    m_rememberMeSessions.remove(sessionID);
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleWebTimeUpdate(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    auto body = request.body();
    //LogHandler::Debug("HTTP time sync update: "+QString(body));
    emit xtpWebPacketReceive(body);
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleAvailableSerialPorts(const QHttpServerRequest &request, QHttpServerResponder &responder) {
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    QJsonArray root;
    //root = Sett
    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::NotImplemented);
    // responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleMediaActions(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    MediaActions actions;
    QJsonObject root;
    foreach(QString action, actions.Values.keys())
    {
        // TODO Why is this like this?
        // Should it be "root[action] = action.Values[action]" at least?
        // What good does an object with its own key as the value?
        root[action] = action;
    }
    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleTCodeCommands(const QHttpServerRequest &req, QHttpServerResponder &responder)
{
    if(!isAuthenticated(req)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    QJsonObject root;
    QList<TCodeCommand> commands = SettingsHandler::getCustomTCodeCommands();
    QJsonArray commandsArray;
    foreach (TCodeCommand command, commands)
    {
        commandsArray.append(command.toJson());
    }
    root["commands"] = commandsArray;
    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleSettings(const QHttpServerRequest &request, QHttpServerResponder &responder) {
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
// Use enum?
    QJsonObject root;
#if defined(Q_OS_WIN)
    root["OS"] = "WIN32";
#elif defined(Q_OS_MAC)
    root["OS"] = "MAC";
#elif defined(Q_OS_ANDROID)
    root["OS"] = "ANDROID";
#elif defined(Q_OS_LINUX)
    root["OS"] = "LINUX";
#endif
    root["xteVersion"] = SettingsHandler::XTEVersion;
    root["xteBuildTimeStamp"] = SettingsHandler::XTEBuildTimeStamp;
    root["xteCommit"] = SettingsHandler::XTECommit;
    root["xteCommitDate"] = SettingsHandler::XTECommitDate;

    root["webSocketServerPort"] = _webSocketHandler->getServerPort();

    QJsonObject connectionSettingsJson;
    QJsonObject connectionInputSettingsJson;
    QJsonObject connectionOutputSettingsJson;
    connectionInputSettingsJson["selectedDevice"] = SettingsHandler::getSelectedInputDevice();
    connectionInputSettingsJson["gamePadEnabled"] = SettingsHandler::getGamepadEnabled();
    connectionInputSettingsJson["deoAddress"] = SettingsHandler::getDeoAddress();
    connectionInputSettingsJson["deoPort"] = SettingsHandler::getDeoPort();
    connectionSettingsJson["input"] = connectionInputSettingsJson;

    connectionOutputSettingsJson["selectedDevice"] = SettingsHandler::getSelectedOutputDevice();
    connectionOutputSettingsJson["networkAddress"] = SettingsHandler::getServerAddress();
    connectionOutputSettingsJson["networkPort"] = SettingsHandler::getServerPort();
    connectionOutputSettingsJson["networkProtocol"] = (int)SettingsHandler::getSelectedNetworkProtocol();

    connectionOutputSettingsJson["serialPort"] = SettingsHandler::getSerialPort();
    connectionSettingsJson["output"] = connectionOutputSettingsJson;

    root["connection"] = connectionSettingsJson;
    root["hasLaunchPass"] = !SettingsHandler::GetHashedPass().isEmpty();
    root["hasWebPass"] = !SettingsHandler::hashedWebPass().isEmpty();

    QJsonArray tags;
    QStringList allTags = SettingsHandler::getTags();
    foreach (QString tag, allTags) {
        tags.append(tag);
    }
    root["allTags"] = tags;

    QJsonArray userTagsArray;
    QStringList userTags = SettingsHandler::getUserTags();
    foreach (QString tag, userTags) {
        userTagsArray.append(tag);
    }
    root["userTags"] = userTagsArray;

    QJsonArray smartTagsArray;
    QStringList smartTags = SettingsHandler::getUserSmartTags();
    foreach (QString tag, smartTags) {
        smartTagsArray.append(tag);
    }
    root["smartTags"] = smartTagsArray;

    // root["scheduleLibraryLoadEnabled"] = SettingsHandler::scheduleLibraryLoadEnabled();
    // root["scheduleLibraryLoadTime"] = SettingsHandler::scheduleLibraryLoadTime().toString("hh:mm");
    // root["scheduleLibraryLoadFullProcess"] = SettingsHandler::scheduleLibraryLoadFullProcess();
    // root["processMetadataOnStart"] = SettingsHandler::processMetadataOnStart();
    QJsonArray settingsArray;
    foreach (SettingMap map, XSettingsMap::SettingsList) {
        QJsonObject settingsObj = map.tojson();
        QJsonObject value;
        SettingsHandler::getSetting(map.key, value);
        settingsObj["value"] = value[map.key];
        // For the hardware-decode combo: normalize the value (legacy bool ->
        // string), expose the available options, and the live status (preference
        // + compiled-in backends + effective AV1 mode) so the WebUI can show the
        // true state next to the control.
        if (map.key == SettingKeys::useHardwareDecoding)
        {
            QString hardwareDecodePreference = SettingsHandler::hardwareDecodePreference();
            settingsObj["value"] = hardwareDecodePreference;
            QJsonArray options;
            foreach (const QString& opt, SettingsHandler::hardwareDecodeOptions())
            {
                QJsonObject option;
                option["key"] = opt;
                option["value"] = opt;
                options.append(option);
            }
            settingsObj["options"] = options;
            settingsObj["status"] = SettingsHandler::hardwareDecodeStatus(hardwareDecodePreference);
        }
        if (map.key == SettingKeys::mediaThumbObjectFit)
        {
            // The stored value is the front end agnostic MediaThumbObjectFit
            // enum; the options carry its int values and the web front end
            // translates them to CSS object-fit.
            struct FitOption { MediaThumbObjectFit fit; const char* label; };
            const FitOption fits[] = {
                {MediaThumbObjectFit::Cover, "Cover"},
                {MediaThumbObjectFit::ScaleDown, "Scale down"},
                {MediaThumbObjectFit::Contain, "Contain"},
                {MediaThumbObjectFit::Smart, "Smart"},
            };
            QJsonArray options;
            for (const auto& fit : fits)
            {
                QJsonObject option;
                option["key"] = fit.label;
                option["value"] = QString::number(static_cast<int>(fit.fit));
                options.append(option);
            }
            settingsObj["options"] = options;
        }
        settingsArray.append(settingsObj);
    }
    root["settings"] = settingsArray;

    // root["APPIMAGE1"] = QProcessEnvironment::systemEnvironment().value(QStringLiteral("APPIMAGE"));
    // root["APPIMAGE2"] = QString(qgetenv("APPIMAGE"));
    QJsonArray args;
    foreach (auto arg, qApp->arguments()) {
        args.append(arg);
    }
    root["args"] = args;
    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleSettingsUpdate(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    auto body = request.body();
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error("data: "+body);
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return;
    }
    else
    {
        QJsonObject connection = doc["connection"].toObject();
        QJsonObject input = connection["input"].toObject();
        inputDeviceConnectionChange(input);
        QJsonObject output = connection["output"].toObject();
        outputDeviceConnectionChange(output);

        // ConnectionInterface selectedInputDevice = (ConnectionInterface)input["selectedDevice"].toInt();
        // QString deoAddress = input["deoAddress"].toString();
        // QString deoPort = input["deoPort"].toString();
        // if(deoAddress != SettingsHandler::getDeoAddress() || deoPort != SettingsHandler::getDeoPort())
        // {
        //     SettingsHandler::setDeoAddress(deoAddress);
        //     SettingsHandler::setDeoPort(deoPort);
        //     if(selectedInputDevice == ConnectionInterface::HereSphere)
        //         emit connectInputDevice(ConnectionInterface::HereSphere, true);
        // }
        // ConnectionInterface selectedOutputDevice = (ConnectionInterface)output["selectedDevice"].toInt();
        // QString networkAddress = output["networkAddress"].toString();
        // QString networkPort = output["networkPort"].toString();
        // NetworkProtocol networkProtocol = static_cast<NetworkProtocol>(output["networkProtocol"].toInt());
        // if(!networkAddress.isEmpty() && (networkAddress != SettingsHandler::getServerAddress()
        //                                   || networkPort != SettingsHandler::getServerPort()
        //                                   || networkProtocol != SettingsHandler::getSelectedNetworkProtocol()))
        // {
        //     SettingsHandler::setServerAddress(networkAddress);
        //     SettingsHandler::setServerPort(networkPort);
        //     SettingsHandler::setSelectedNetworkProtocol(networkProtocol);
        //     if(selectedOutputDevice == ConnectionInterface::Network)
        //         emit connectOutputDevice(ConnectionInterface::Network, true);
        // }
        // QString serialPort = output["serialPort"].toString();
        // if(!serialPort.isEmpty() && serialPort != SettingsHandler::getSerialPort())
        // {
        //     SettingsHandler::setSerialPort(serialPort);
        //     if(selectedOutputDevice == ConnectionInterface::Serial)
        //         emit connectOutputDevice(ConnectionInterface::Serial, true);
        // }
        if(!doc["tagsToRemove"].isNull())
        {
            QJsonArray tagsToRemove = doc["tagsToRemove"].toArray();
            foreach (auto tag, tagsToRemove) {
                QString tagString = tag.toString();
                SettingsHandler::removeUserTag(tagString);
            }
        }
        if(!doc["tagsToAdd"].isNull())
        {
            QJsonArray tagsToAdd = doc["tagsToAdd"].toArray();
            foreach (auto tag, tagsToAdd) {
                QString tagString = tag.toString();
                SettingsHandler::addUserTag(tagString);
            }
        }
        if(!doc["smartTagsToAdd"].isNull())
        {
            QJsonArray smartTagsToAdd = doc["smartTagsToAdd"].toArray();
            foreach (auto tag, smartTagsToAdd) {
                QString tagString = tag.toString();
                SettingsHandler::addUserSmartTag(tagString);
            }
        }
        if(!doc["smartTagsToRemove"].isNull())
        {
            QJsonArray smartTagsToRemove = doc["smartTagsToRemove"].toArray();
            foreach (auto tag, smartTagsToRemove) {
                QString tagString = tag.toString();
                SettingsHandler::removeUserSmartTag(tagString);
            }
        }
        SettingsHandler::Save();
    }
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleMediaItemMetadataUpdate(const QHttpServerRequest &request, QHttpServerResponder &responder)
{

    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    if(_mediaLibraryHandler->metadataProcessing()) {
        _webSocketHandler->sendUserWarning(tr("Please wait for metadata process to complete!"));
        responder.write(QHttpServerResponse::StatusCode::Processing);
    }

    auto body = request.body();
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error(tr("Error reading request body: ") + body + tr(" error: ")+ error.errorString());
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return ;
    }
    auto metadata = LibraryListItemMetaData258::fromJson(doc.object());
    auto libraryItem = _mediaLibraryHandler->findItemByNameNoExtension(metadata.key);
    if(libraryItem)
    {
        libraryItem->metadata = metadata;
        SettingsHandler::updateLibraryListItemMetaData(*libraryItem);
        emit updateMetadata(libraryItem->metadata);
        invalidateMediaListCache();
    } else {
        SettingsHandler::setForceMetaDataFullProcess(true);
        responder.write(createError(tr("Invalid metadata item please process metadata<br> In System tab under settings.")), QHttpServerResponse::StatusCode::Conflict);
        return ;
    }

    SettingsHandler::Save();
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleTCodeCommandsUpdate(const QHttpServerRequest &req, QHttpServerResponder &responder)
{
    if(!isAuthenticated(req)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    auto body = req.body();
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error(tr("Error reading request body: ") + body + tr(" error: ")+ error.errorString());
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return ;
    }
    QJsonArray commandsJson = doc.array();
    QList<TCodeCommand> commands;
    foreach (QJsonValueConstRef obj, commandsJson)
    {
        commands.append(TCodeCommand::fromJson(obj.toObject()));
    }
    SettingsHandler::setCustomTCodeCommands(commands);
    SettingsHandler::Save();
    responder.write(QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleChannels(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
    }
    QJsonObject root;
//    QJsonObject allChannelProfiles;
//    auto profiles = TCodeChannelLookup::getChannelProfiles();
//    QJsonArray allChannelProfileNames;
//    foreach(auto profileName, profiles)
//    {
//        allChannelProfileNames.append(profileName);
//        auto channels = TCodeChannelLookup::getChannels(profileName);
//        QJsonObject availableChannelsJson;
//        foreach(auto channelName, channels)
//        {
//            auto channel = TCodeChannelLookup::getChannel(channelName);
//            if(channel->Type != AxisType::HalfOscillate && channel->Type != AxisType::None)
//            {
//                availableChannelsJson[channelName] = ChannelModel33::toJson(*channel);
//            }
//        }
//        allChannelProfiles[profileName] = availableChannelsJson;
//    }
//    root["selectedProfile"] = TCodeChannelLookup::getSelectedChannelProfile();
//    root["allChannelProfiles"] = allChannelProfiles;
//    root["allChannelProfileNames"] = allChannelProfileNames;

    root["availableChannels"] = createSelectedChannels();
    root["multiplierEnabled"] = SettingsHandler::getMultiplierEnabled();
    root["selectedChannelProfile"] = TCodeChannelLookup::getSelectedChannelProfile();
    QJsonArray allChannelProfileNames;
    foreach (auto profile, TCodeChannelLookup::getChannelProfiles()) {
        allChannelProfileNames.append(profile);
    }
    root["allChannelProfileNames"] = allChannelProfileNames;
    QHttpHeaders headers;
    headers.append("HereSphere-JSON-Version", QString("1"));
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

void HttpHandler::handleChannelsUpdate(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    auto body = request.body();
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error("XTP Web json response error (handleChannelsUpdate): "+error.errorString());
        LogHandler::Error("data: "+body);
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return;
    }

    QJsonObject availableChannels = doc["availableChannels"].toObject();
    auto channels = TCodeChannelLookup::getChannels();
    foreach(auto channelName, channels)
    {
        auto channel = TCodeChannelLookup::getChannel(channelName);
        if(channel->Type == ChannelType::HalfOscillate || channel->Type == ChannelType::None)
            continue;
        auto value = availableChannels[channelName].toObject();
        ChannelModel33 channelModel = ChannelModel33::fromJson(value);
        SettingsHandler::setAxis(channelName, channelModel);
    }

    SettingsHandler::setMultiplierEnabled(doc["multiplierEnabled"].toBool());
    SettingsHandler::Save();
    responder.write(QHttpServerResponse::StatusCode::Ok);
}
//QHttpServerResponse HttpHandler::handleDeviceConnected(const QHttpServerRequest &request, QHttpServerResponder &responder)
//{
//    QJsonObject root;
////    root["status"] = _tcodeDeviceStatus.status;
////    root["deviceType"] = _tcodeDeviceStatus.deviceType;
////    root["message"] = _tcodeDeviceStatus.message;
//    request.response->setStatus(QHttpServerResponse::StatusCode::Ok, QJsonDocument(root));
//    return HttpPromise::resolve(data);
//}
//QHttpServerResponse HttpHandler::handleConnectDevice(const QHttpServerRequest &request, QHttpServerResponder &responder)
//{
//    emit connectTCodeDevice();
//    request.response->setStatus(QHttpServerResponse::StatusCode::Ok);
//    return HttpPromise::resolve(data);
//}

//QHttpServerResponse HttpHandler::handleTCodeIn(const QHttpServerRequest &request, QHttpServerResponder &responder)
//{
//    request.response->setStatus(QHttpServerResponse::StatusCode::Ok);
//    QString tcodeData(request.request->body());
//    if(!tcodeData.isEmpty())
//        emit tcode(tcodeData);
//    else
//        request.response->setStatus(QHttpServerResponse::StatusCode::BadRequest);
//    return HttpPromise::resolve(data);
//}

void HttpHandler::handleMediaList(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    LogHandler::Debug("Start building media list");

    const QString ifNoneMatch = QString(request.headers().value("If-None-Match").constData());

    QMutexLocker locker(&m_mediaListMutex);
    if(m_mediaListDirty)
        rebuildMediaListCache();

    const QString etag = QString("\"v%1\"").arg(m_mediaListVersion);

    QHttpHeaders headers;
    headers.append("ETag", etag);
    headers.append(QHttpHeaders::WellKnownHeader::CacheControl, "no-cache");
    headers.append("HereSphere-JSON-Version", QString("1"));

    // Client already has this exact version -> nothing changed, no body.
    if(!ifNoneMatch.isEmpty() && ifNoneMatch == etag) {
        QHttpServerResponse notModified(QHttpServerResponse::StatusCode::NotModified);
        notModified.setHeaders(headers);
        responder.sendResponse(notModified);
        return;
    }
    LogHandler::Debug("Respond writing media list");
    responder.write(m_mediaListCache, headers, QHttpServerResponse::StatusCode::Ok);
    LogHandler::Debug("Finish building media list");
}

// Expensive: serializes the whole library. Runs lazily at most once per real
// change (see m_mediaListDirty). Caller must hold m_mediaListMutex.
void HttpHandler::rebuildMediaListCache()
{
    LogHandler::Debug("Start rebuildMediaListCache");
    QJsonArray media;
    auto libraryCache = _mediaLibraryHandler->getLibraryCache();
    libraryCache->lockForRead();
    for(int i=0; i< libraryCache->length(); i++)
    {
        auto item = libraryCache->at(i);
        if(item.type == LibraryListItemType::PlaylistInternal || item.type == LibraryListItemType::FunscriptType)
            continue;
        media.append(createMediaObject(item, m_hostAddress));
    }
    libraryCache->unlock();
    m_mediaListCache = QJsonDocument(media);
    m_mediaListVersion++;
    m_mediaListDirty = false;
    LogHandler::Debug("Exit rebuildMediaListCache");
}

// Cheap: O(1) dirty-mark. Called from every path that mutates the library or
// any setting embedded in the media objects. The cache is rebuilt lazily on the
// next /media request, so bursts of changes coalesce into a single rebuild.
void HttpHandler::invalidateMediaListCache()
{
    QMutexLocker locker(&m_mediaListMutex);
    m_mediaListDirty = true;
}

qint64 HttpHandler::thumbFileVersion(const QString &thumbFile)
{
    // Cache-bust version for a thumb file: its mtime (ms) with the file size
    // as a tie-breaker, so a regenerated thumb always gets a new <img> URL
    // (and a new proxy cache key) even on filesystems with coarse mtime
    // resolution. 0 = no version (e.g. "://..." resource thumbs).
    QFileInfo info(thumbFile);
    if(!info.exists())
        return 0;
    return info.lastModified().toMSecsSinceEpoch() * 1000 + (info.size() % 1000);
}

QJsonObject HttpHandler::createMediaObject(const LibraryListItem27& item, QString hostAddress)
{
    //VideoFormat videoFormat;
    QJsonObject object;
    object["id"] = item.ID;
    object["type"] = (int)item.type;
    object["name"] = item.nameNoExtension;
    QString displayText = (item.metadata.isSFMA && item.metadata.isMFS ? "(SFMA/MFS) " : item.metadata.isSFMA ? "(SFMA) " : item.metadata.isMFS ? "(MFS) " : "") + item.nameNoExtension;
    object["displayName"] = displayText;
    QString relativePath = item.path;
    relativePath = relativePath.replace(item.libraryPath +"/", "");
    object["path"] = hostAddress + "media/" + QString(QUrl::toPercentEncoding(relativePath));
    object["relativePath"] = "/" + QString(QUrl::toPercentEncoding(relativePath));
    if(!item.metadata.subtitle.isEmpty())
    {
        QString relativeSubtitlePath = item.metadata.subtitle;
        relativeSubtitlePath = relativeSubtitlePath.replace(item.libraryPath +"/", "");
        object["subtitle"] = hostAddress + "media/" + QString(QUrl::toPercentEncoding(relativeSubtitlePath));
        object["subtitleRelative"] = "/" + QString(QUrl::toPercentEncoding(relativeSubtitlePath));
    }
    object["script"] = item.script;
    QString scriptNoExtensionRelativePath = item.pathNoExtension;
    scriptNoExtensionRelativePath = scriptNoExtensionRelativePath.replace(item.libraryPath, "");
    object["scriptNoExtensionRelativePath"] = "funscript/" + QString(QUrl::toPercentEncoding(scriptNoExtensionRelativePath));
    QString thumbFile = item.thumbFile;
    thumbFile = thumbFile.replace(SettingsHandler::getSelectedThumbsDir(), "");
    thumbFile = thumbFile.replace(item.libraryPath, "");
    QString relativeThumb = thumbFile;
    object["thumb"] = hostAddress + "thumb/" + QString(QUrl::toPercentEncoding(relativeThumb));
    object["relativeThumb"] = QString(QUrl::toPercentEncoding(relativeThumb));
    object["thumbSize"] = SettingsHandler::getThumbSize();
    object["duration"] = QJsonValue::fromVariant(item.duration);
    object["modifiedDate"] = item.modifiedDate.toString(Qt::DateFormat::ISODate);
    object["isMFS"] = item.metadata.isMFS;
    object["tooltip"] = item.metadata.toolTip;
    object["hasScript"] = !item.script.isEmpty() || !item.zipFile.isEmpty();
    object["thumbState"] = (int)item.thumbState;
    object["thumbFileLoading"] = LOADING_IMAGE;
    object["thumbFileLoadingCurrent"] = LOADING_CURRENT_IMAGE;
    object["thumbFileError"] = ERROR_IMAGE;
    object["thumbFileUnknown"] = UNKNOWN_IMAGE;
    object["thumbFileExists"] = item.thumbFileExists;
    object["loaded"] = false;
    object["playing"] = false;
    object["managedThumb"] = item.managedThumb;
    object["animatedThumb"] = item.animatedThumb;
    // Persistent cache-bust version for the thumb <img> src (see
    // thumbFileVersion). The client falls back to a session-only Date.now()
    // when this is absent, which is lost on a full page refresh and lets
    // proxies (e.g. nginx) serve a stale thumb under the unversioned URL.
    qint64 thumbVersion = thumbFileVersion(item.thumbFile);
    if(thumbVersion > 0)
        object["thumbVersion"] = thumbVersion;
    // Metadata

    QJsonObject metadata = LibraryListItemMetaData258::toJson(item.metadata);
    // auto altScripts = _mediaLibraryHandler->filterAlternateFunscriptsForMediaItem(item.metadata.scripts);
    // QJsonArray altScriptsArray;
    // foreach (ScriptInfo info, altScripts) {
    //     altScriptsArray.append(ScriptInfo::toJson(info));
    // }
    // metadata["altScripts"] = altScriptsArray;
    object["metaData"] = metadata;

    return object;
}


void HttpHandler::handleHereSphere(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    QString hostAddress = "http://" + request.headers().value("Host", "") + "/";
    QJsonObject root;
    QJsonObject banner;
    root["access"] = 1;
    banner["image"] = "";
    banner["alpha"] = "";
    banner["link"] = "";
    root["banner"] = banner;
    QJsonObject library;
    library["name"] = "XTP Library";
    QJsonArray list;

    auto libraryCache = _mediaLibraryHandler->getLibraryCache();
    libraryCache->lockForRead();
    for(int i=0; i< libraryCache->length(); i++)
    {
        QJsonObject object;
        auto item = libraryCache->at(i);
        if(item.type == LibraryListItemType::PlaylistInternal || item.type == LibraryListItemType::FunscriptType)
            continue;
        list.append(createHeresphereObject(item, hostAddress));
    }
    libraryCache->unlock();

    root["library"] = list;
    QHttpHeaders headers;
    headers.append("HereSphere-JSON-Version", QString("1"));
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}
QJsonObject HttpHandler::createHeresphereObject(const LibraryListItem27& item, QString hostAddress)
{
    QJsonObject root;
    // QJsonArray encodings;
    // QJsonObject encodingsObj;
    // QJsonArray videoSources;
    // QJsonObject videoSource;
    QString path = item.path;
    QString relativePath = path.replace(item.libraryPath, "");
//    videoSource["resolution"] = 1080;
//    videoSource["url"] = hostAddress + "video" + QString(QUrl::toPercentEncoding(relativePath));
//    videoSources.append(videoSource);
//    //encodingsObj["name"] = "h264";
//    encodingsObj["videoSources"] = videoSources;
//    encodings.append(encodingsObj);
//    root["encodings"] = encodings;

    root["HereSphere-JSON-Version"] = 1;
    root["access"] = 1;
    root["title"] = item.nameNoExtension;
    root["dateAdded"] = item.modifiedDate.toString("YYYY-MM-DD");
    root["duration"] = (double)item.duration;
    root["url"] = hostAddress + "video/" + relativePath;
    QString relativeThumb = item.thumbFile.isEmpty() ? "://images/icons/error.png" : QString(item.thumbFile).replace(SettingsHandler::getSelectedThumbsDir(), "");
    root["thumbnailImage"] = hostAddress + "thumb/" + relativeThumb;
    //root["id"] = item.nameNoExtension;
    root["projection"] = _mediaLibraryHandler->getScreenType(item.path);
    //fisheye" - 180 degrees fisheye mesh, mkx200, "mkx200" - 200 degrees fisheye mesh
    root["stereo"] = _mediaLibraryHandler->getStereoMode(item.path);
//    root["skipIntro"] = 0;
    return root;
}
QJsonObject HttpHandler::createSelectedChannels() 
{
    QJsonObject availableChannelsJson;
    auto channels = TCodeChannelLookup::getChannels();
    foreach(auto channelName, channels)
    {
        auto channel = TCodeChannelLookup::getChannel(channelName);
        if(channel->Type != ChannelType::None)
        {
            availableChannelsJson[channelName] = ChannelModel33::toJson(*channel);
        }
    }
    return availableChannelsJson;
}

QJsonDocument HttpHandler::createError(QString message)
{
    QJsonDocument doc;
    QJsonObject error;
    error["message"] = message;
    doc.setObject(error);
    return doc;
}

void HttpHandler::handleDeo(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    QString hostAddress = "http://" + request.headers().value("Host", "") + "/";
    QJsonObject root;
    QJsonArray scenes;
    QJsonObject library;
    QJsonArray list;

    auto libraryCache = _mediaLibraryHandler->getLibraryCache();
    libraryCache->lockForRead();
    for(int i=0; i< libraryCache->length(); i++)
    {
        QJsonObject object;
        auto item = libraryCache->at(i);
        if(item.type == LibraryListItemType::PlaylistInternal || item.type == LibraryListItemType::FunscriptType)
            continue;
        list.append(createDeoObject(item, hostAddress));
    }
    libraryCache->unlock();

    library["libraryData"] = list;
    scenes.append(library);
    root["scenes"] = scenes;

    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}
QJsonObject HttpHandler::createDeoObject(const LibraryListItem27& item, QString hostAddress)
{
    QJsonObject root;
    // QJsonArray encodings;
    // QJsonObject encodingsObj;
    // QJsonArray videoSources;
    // QJsonObject videoSource;
    QString relativePath = QString(item.path).replace(item.libraryPath, "");
//    videoSource["resolution"] = 1080;
//    videoSource["url"] = hostAddress + "video" + QString(QUrl::toPercentEncoding(relativePath));
//    videoSources.append(videoSource);
//    //encodingsObj["name"] = "h264";
//    encodingsObj["videoSources"] = videoSources;
//    encodings.append(encodingsObj);
//    root["encodings"] = encodings;

    root["title"] = item.nameNoExtension;
    root["video_url"] = hostAddress + "video/" + relativePath;
    //root["id"] = item.nameNoExtension;
    root["videoLength"] = (int)(item.duration / 1000);
    root["is3d"] = true;
    root["screenType"] = _mediaLibraryHandler->getScreenType(item.path);
    //fisheye" - 180 degrees fisheye mesh, mkx200, "mkx200" - 200 degrees fisheye mesh
    root["stereoMode"] = _mediaLibraryHandler->getStereoMode(item.path);
//    root["skipIntro"] = 0;
    QString relativeThumb = item.thumbFile.isEmpty() ? "://images/icons/error.png" : QString(item.thumbFile).replace(SettingsHandler::getSelectedThumbsDir(), "");
    root["thumbnailUrl"] = hostAddress + "thumb/" + relativeThumb;
    return root;
}

void HttpHandler::handleFunscriptFile(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }
    auto status = QHttpServerResponse::StatusCode::Ok;

    QString parameter = getURL(request);

    QString funscriptName = parameter.remove("/funscript/");
    if(funscriptName.contains("../"))
    {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
    }
//    QString filePath = SettingsHandler::getSelectedLibrary() + funscriptName;
//    if(!QFile(filePath).exists())
//    {
//        request.response->setStatus(QHttpServerResponse::StatusCode::NotFound);
//        return HttpPromise::resolve(data);
//    }
//    request.response->sendFile(filePath, "text/json", "", -1, Z_DEFAULT_COMPRESSION);
//    request.response->setStatus(QHttpServerResponse::StatusCode::Ok);
    // QHttpHeaders headers;
    // responder.write(funscriptName.data(), headers, QHttpServerResponse::StatusCode::Ok);
    responder.write(QHttpServerResponse::StatusCode::NotImplemented);
}
QHttpServerResponse HttpHandler::handleThumbFile(const QHttpServerRequest &request)
{
    if(!isAuthenticated(request)) {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::Unauthorized);
    }

    QString parameter = getURL(request);
    QString thumbName = parameter.remove("/thumb/");
    if(thumbName.contains("../"))
    {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::Forbidden);
    }

    // A static (first frame) version of animated thumbs (GIF/WebP) is requested
    // with a "/static" path suffix - in the path, not the query, so proxies
    // that strip the query string still cache it under a distinct key. The
    // legacy "?static=1" query is honored too.
    const bool staticPath = thumbName.endsWith("/static");
    if(staticPath)
        thumbName.chop(7);
    const QUrlQuery query(request.url().query());
    const bool staticFrame = staticPath || (query.hasQueryItem("static") && query.queryItemValue("static") == "1");

    // A leading all-digit segment is the client's cache-bust version (the thumb
    // file's mtime). It is a cache key only and is never validated - the server
    // serves the current file. >= 12 digits so numeric directory names can't
    // collide (server versions are 16 digits, Date.now() fallbacks 13).
    if(!thumbName.startsWith(":"))
    {
        int slash = thumbName.indexOf('/');
        if(slash >= 12)
        {
            bool allDigits = true;
            for(int i = 0; i < slash; i++)
            {
                if(!thumbName[i].isDigit())
                {
                    allDigits = false;
                    break;
                }
            }
            if(allDigits)
                thumbName.remove(0, slash + 1);
        }
    }

    QString thumbToSend;
    if(thumbName.startsWith(":"))
        thumbToSend = thumbName;
    else {
        LibraryListItem27* libraryItem = _mediaLibraryHandler->findItemByPartialThumbPath(thumbName);
        if(libraryItem) {
            thumbToSend = libraryItem->thumbFile;
        }
        else
        {
            return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
        }
    }
//    QString thumbDirFile = SettingsHandler::getSelectedThumbsDir() + thumbName;
//    QString libraryThumbDirFile = SettingsHandler::getSelectedLibrary() + "/" + thumbName;
//    if(thumbName.startsWith(":") || (thumbName.startsWith(SettingsHandler::getSelectedLibrary()) && QFileInfo::exists(thumbName)) ||
//            (thumbName.startsWith(SettingsHandler::getVRLibrary()) && QFileInfo::exists(thumbName)))
//    {
//        // System resource thumbs
//        thumbToSend = thumbName;
//    }
//    else if(QFileInfo::exists(libraryThumbDirFile))
//    {
//        // VR media thumbs
//        thumbToSend = libraryThumbDirFile;
//    }
//    else if(QFileInfo::exists(thumbDirFile))
//    {
//        // Global thumb directory thumbs.
//        thumbToSend = thumbDirFile;
//    }
    int quality = SettingsHandler::getHttpThumbQuality();
    if(staticFrame)
    {
        // Re-encode the first frame so the web front-end can show animated
        // thumbs un-animated until hover. If the image can't be decoded,
        // fall back to the original (animated) file - never a broken image.
        QByteArray bytes = ImageFactory::staticFirstFrameJpeg(thumbToSend, quality > -1 ? quality : 90);
        if(!bytes.isEmpty())
        {
            // Note: QHttpServerResponse(bytes) sets Content-Length itself;
            // appending it here too produces a duplicate header which makes
            // reverse proxies (e.g. the Angular dev-server proxy) reject the
            // response with a 502 Bad Gateway.
            QHttpHeaders headers;
            headers.append(QHttpHeaders::WellKnownHeader::ContentType, "image/jpeg");
            auto response = QHttpServerResponse(bytes);
            response.setHeaders(headers);
            return response;
        }
        LogHandler::Warn("Static first-frame encode failed, serving original animated thumb: " + thumbToSend);
        return sendFile(thumbToSend);
    }
    if(quality > -1)
    {
        QPixmap pixmap = ImageFactory::resizeCache(thumbToSend, thumbToSend, {500, 500});
        QByteArray bytes;
        QBuffer buffer(&bytes);
        if(!buffer.open(QIODevice::ReadWrite) || pixmap.isNull()) {
            return QHttpServerResponse(QHttpServerResponse::StatusCode::InternalServerError);
        }
        if(!pixmap.save(&buffer, "JPG", quality)) {
            return QHttpServerResponse(QHttpServerResponse::StatusCode::InternalServerError);
        }
        // auto newObj = new QBuffer(&bytes);
        LogHandler::Debug("Image resized: "+QString::number(bytes.length()));
        // newObj->open(QIODevice::ReadOnly);
        // request.response->sendFile(newObj, "image/webp", "", -1, Z_DEFAULT_COMPRESSION);
        QHttpHeaders headers;
        // QString mimeType = mimeDatabase.mimeTypeForFile(thumbToSend, QMimeDatabase::MatchExtension).name();
        headers.append(QHttpHeaders::WellKnownHeader::ContentType, "image/jpeg");
        // Content-Length is set automatically by QHttpServerResponse(bytes);
        // appending it manually duplicates the header and breaks proxies (502).
        // responder.write(newObj, headers, QHttpServerResponse::StatusCode::Ok);
        auto response = QHttpServerResponse(bytes);
        response.setHeaders(headers);
        buffer.close();
        // newObj->close();
        // delete newObj;
        return response;
    }
    else {
        return sendFile(thumbToSend);
    }
    // responder.write(QHttpServerResponse::StatusCode::Ok);
}

QHttpServerResponse HttpHandler::handleSubtitle(const QHttpServerRequest &request)
{
    if(!isAuthenticated(request)) {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::Forbidden);
    }
    QString parameter = getURL(request);
    //QString parameter = getURL(request);
    QString apiStr("/media/");
    QString subtitleFileName = parameter.replace(parameter.indexOf(apiStr), apiStr.size(), "");
    LibraryListItem27* libraryItem = _mediaLibraryHandler->findItemByPartialSubtitle(subtitleFileName);
    if(!libraryItem || libraryItem->metadata.subtitle.isEmpty() || !QFileInfo::exists(libraryItem->metadata.subtitle))
    {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
    }

    QHttpHeaders headers;
    QFile fileInfo(libraryItem->metadata.subtitle);
    headers.append(QHttpHeaders::WellKnownHeader::ContentDisposition, "attachment");
    headers.append("filename", fileInfo.fileName());
    QString mimeType = mimeDatabase.mimeTypeForFile(libraryItem->metadata.subtitle, QMimeDatabase::MatchExtension).name();
    headers.append(QHttpHeaders::WellKnownHeader::ContentType, mimeType);
    headers.append(QHttpHeaders::WellKnownHeader::ContentLength, QString::number(fileInfo.size()));
    return sendFile(libraryItem->metadata.subtitle, headers);
}

void HttpHandler::handleExportedList(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }

    QString settingsBackupDir = SettingsHandler::getSettingsBackupDirectory();
    if(settingsBackupDir.isEmpty())
    {
        QJsonObject obj;
        obj["message"] = tr("Export directory is empty.<br>Enter a valid directory<br>thats writable<br>before exporting");
        responder.write(QJsonDocument(obj), QHttpServerResponse::StatusCode::PreconditionFailed);
        return;
    }
    QDir dir(settingsBackupDir);
    if(!dir.exists())
    {
        QJsonObject obj;
        obj["message"] = tr("Specified directory: ")+ settingsBackupDir + tr(" does not exist");
        responder.write(QJsonDocument(obj), QHttpServerResponse::StatusCode::PreconditionFailed);
        return;
    }
    // dir.setSorting(QDir::SortFlag::DirsFirst | QDir::SortFlag::Time);
    QStringList mediaTypes("*.json");
    QDirIterator backupDir(settingsBackupDir, mediaTypes, QDir::Files);

    QJsonArray root;
    while (backupDir.hasNext())
    {
        QFileInfo fileInfo(backupDir.next());
        QJsonObject obj;
        obj["name"] = fileInfo.fileName();
        obj["date"] = fileInfo.birthTime().toString(Qt::DateFormat::ISODate);
        root << obj;
    }
    QHttpHeaders headers;
    responder.write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
}

QHttpServerResponse HttpHandler::handleDownloadExported(const QHttpServerRequest &request)
{
    if(!isAuthenticated(request)) {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::Forbidden);
    }

    QString settingsBackupDir = SettingsHandler::getSettingsBackupDirectory();
    QDir dir(settingsBackupDir);
    if(!dir.exists())
    {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
    }

    QString parameter = getURL(request);
    //QString parameter = getURL(request);
    QString apiStr("/exported/");
    QString fileName = parameter.replace(parameter.indexOf(apiStr), apiStr.size(), "");

    QFileInfo fileInfo(settingsBackupDir + QDir::separator() + fileName);
    if(!fileInfo.exists())
    {
        return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
    }
    QString filePath = fileInfo.absoluteFilePath();
    QString downloadFilename = fileInfo.fileName();
    QHttpHeaders headers;
    headers.append(QHttpHeaders::WellKnownHeader::ContentDisposition, "attachment");
    headers.append("filename", downloadFilename);
    QString mimeType = mimeDatabase.mimeTypeForFile(filePath, QMimeDatabase::MatchExtension).name();
    headers.append(QHttpHeaders::WellKnownHeader::ContentType, mimeType);
    headers.append(QHttpHeaders::WellKnownHeader::ContentLength, QString::number(fileInfo.size()));
    return sendFile(filePath, headers);
}

void HttpHandler::handleDeleteExported(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }

    QString settingsBackupDir = SettingsHandler::getSettingsBackupDirectory();
    QDir dir(settingsBackupDir);
    if(!dir.exists())
    {
        responder.write(QHttpServerResponse::StatusCode::NotFound);
        return;
    }


    auto body = request.body();
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (doc.isEmpty())
    {
        LogHandler::Error("Error reading request body: " + body + " error: "+ error.errorString());
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return ;
    }

    QString fileName = doc["filename"].toString();

    if(fileName.isEmpty())
    {
        LogHandler::Error("File name was empty");
        responder.write(QHttpServerResponse::StatusCode::BadRequest);
        return;
    }
    QFile file (settingsBackupDir + QDir::separator() + fileName);
    if(!file.exists())
    {
        responder.write(QHttpServerResponse::StatusCode::NotFound);
        return;
    }
    if(!fileName.startsWith(SettingsHandler::getExportFileNamePrefix()))
    {
        LogHandler::Error("File name to delete did not start with "+SettingsHandler::getExportFileNamePrefix()+" as required: " + fileName);
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }
    if(!file.remove())
    {
        LogHandler::Error("Error deleting file: " + fileName + " error: "+ file.errorString());
        responder.write(QHttpServerResponse::StatusCode::InternalServerError);
        return;
    }

    responder.write(QHttpServerResponse::StatusCode::Ok);
}

QFuture<QHttpServerResponse> HttpHandler::handleVideoStream(const QHttpServerRequest &request)
{
    QString match = getURL(request);
    QHttpHeaders requestHeaders = request.headers();

    QFuture<QHttpServerResponse> future = QtConcurrent::run([this](QString match, QHttpHeaders requestHeaders)
    {
        try
        {
            QElapsedTimer timer;
            LogHandler::Debug("Enter Video stream");
            timer.start();
            QString parameter = match;
            QString apiStr("/media/");
            QString mediaName = parameter.replace(parameter.indexOf(apiStr), apiStr.size(), "");
            if(mediaName.contains("../"))
            {
                return QHttpServerResponse(QHttpServerResponse::StatusCode::Forbidden);
            }
            LibraryListItem27* libraryItem = _mediaLibraryHandler->findItemByPartialMediaPath(mediaName);
            if(!libraryItem) {
                LogHandler::Error(QString("Media item not found (%1)").arg(mediaName));
                return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
            }
            QString filename = libraryItem->path;
            QFile file(filename);
            if (!file.open(QIODevice::ReadOnly))
            {
                LogHandler::Error(QString("Unable to open file to be sent (%1): %2").arg(filename).arg(file.errorString()));
                return QHttpServerResponse(QHttpServerResponse::StatusCode::Forbidden);
            }
            qint64 fileSize = file.size();

            QString range = QString(requestHeaders.value(QHttpHeaders::WellKnownHeader::Range).toByteArray());
            LogHandler::Debug("Requested range: "+range);
            qint64 startByte = 0;
            qint64 endByte = 0;
            bool hasRange = false;
            QStringList rangeKeyValue = range.split('=');
            if(rangeKeyValue.length() > 1)
            {
                QStringList rangeEnds = rangeKeyValue[1].split('-');
                if(rangeEnds.length() > 0 && !rangeEnds[0].isEmpty())
                {
                    startByte = rangeEnds[0].toLongLong();
                    hasRange = true;
                    if(rangeEnds.length() > 1 && !rangeEnds[1].isEmpty())
                        endByte = rangeEnds[1].toLongLong();
                }
            }
            LogHandler::Debug("startByte: "+ QString::number(startByte));
            LogHandler::Debug("endByte: "+ QString::number(endByte));

            qint64 chunkSize = SettingsHandler::getHTTPChunkSize();
            if(hasRange && endByte > 0)
            {
                // Closed range from client (bytes=N-M): honor it, but never in
                // one shot. A full-file closed range (bytes=0-<size-1>, which
                // preloaders and some browsers send) would otherwise read the
                // entire file into a single QByteArray - multi-GB sources fail
                // that read outright ("Short read: expected N bytes, got 0" ->
                // 500). Cap the response at the configured chunk size; a short
                // 206 is legal and the client fetches the remainder with
                // follow-up range requests, exactly like the open-ended path.
                endByte = qMin(endByte, fileSize - 1);
                const qint64 maxEnd = startByte + chunkSize - 1;
                if (endByte > maxEnd)
                    endByte = maxEnd;
                chunkSize = endByte - startByte + 1;
            }
            else if(hasRange)
            {
                // Open-ended range (bytes=N-): serve a chunk from startByte.
                // The browser will issue follow-up range requests as it needs
                // more buffered data (standard HTTP video streaming behavior).
                endByte = qMin(startByte + chunkSize - 1, fileSize - 1);
                chunkSize = endByte - startByte + 1;
            }
            else
            {
                // No Range header: serve the first chunk. The browser's
                // <video> element will then use range requests for subsequent data.
                endByte = qMin(startByte + chunkSize - 1, fileSize - 1);
                chunkSize = endByte - startByte + 1;
            }

            if (startByte >= fileSize){
                LogHandler::Debug("RequestRangeNotSatisfiable: startByte: "+ QString::number(startByte));
                LogHandler::Debug("RequestRangeNotSatisfiable: fileSize: "+ QString::number(fileSize));
                file.close();
                return QHttpServerResponse(QHttpServerResponse::StatusCode::RequestRangeNotSatisfiable);
            }
            LogHandler::Debug("chunkSize: "+ QString::number(chunkSize));
            QString requestBytes = "bytes " + QString::number(startByte) + "-" + QString::number(endByte) + "/" + QString::number(fileSize);
            LogHandler::Debug("Request bytes: "+requestBytes);
            if(startByte > 0 && !file.seek(startByte))
            {
                LogHandler::Error(QString("Unable to seek to byte %1 in %2").arg(startByte).arg(filename));
                file.close();
                return QHttpServerResponse(QHttpServerResponse::StatusCode::InternalServerError);
            }
            LogHandler::Debug("Video stream read start: "+ QString::number(timer.elapsed()));
            QByteArray byteArray = file.read(chunkSize);
            file.close();
            LogHandler::Debug("Video stream read end: "+ QString::number(timer.elapsed()));
            if(byteArray.size() != chunkSize)
            {
                LogHandler::Error(QString("Short read: expected %1 bytes, got %2 from %3").arg(chunkSize).arg(byteArray.size()).arg(filename));
                return QHttpServerResponse(QHttpServerResponse::StatusCode::InternalServerError);
            }
            QHttpHeaders headers;
            headers.append(QHttpHeaders::WellKnownHeader::AcceptRanges, "bytes");
            headers.append(QHttpHeaders::WellKnownHeader::ContentRange, requestBytes);
            QString mimeType = mimeDatabase.mimeTypeForFile(filename, QMimeDatabase::MatchExtension).name();
            headers.append(QHttpHeaders::WellKnownHeader::ContentType, mimeType);
            auto response = QHttpServerResponse(byteArray, QHttpServerResponse::StatusCode::PartialContent);
            response.setHeaders(headers);
            LogHandler::Debug("Video stream send chunk finish: "+ QString::number(timer.elapsed()));
            return response;
        }
        catch (...)
        {
            return QHttpServerResponse(QHttpServerResponse::StatusCode::InternalServerError);
        }
    }, match, requestHeaders);
    return future;
}

void HttpHandler::handleTranscodeStream(const QHttpServerRequest &request, QHttpServerResponder &&responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }

    if(!SettingsHandler::getWebTranscoding()) {
        responder.write(QHttpServerResponse::StatusCode::NotImplemented);
        return;
    }

    if(!Transcoder::isAvailable()) {
        LogHandler::Error("Transcode requested but no ffmpeg binary was found (XTPlayer codec pack not installed?).");
        responder.write(QHttpServerResponse::StatusCode::NotImplemented);
        return;
    }

    QString parameter = getURL(request);
    QString apiStr("/transcode/");
    QString mediaName = parameter.replace(parameter.indexOf(apiStr), apiStr.size(), "");
    if(mediaName.contains("../"))
    {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }
    LibraryListItem27* libraryItem = _mediaLibraryHandler->findItemByPartialMediaPath(mediaName);
    if(!libraryItem) {
        LogHandler::Error(QString("Transcode: media item not found (%1)").arg(mediaName));
        responder.write(QHttpServerResponse::StatusCode::NotFound);
        return;
    }
    QString filename = libraryItem->path;
    if(!QFile::exists(filename)) {
        LogHandler::Error(QString("Transcode: file does not exist (%1)").arg(filename));
        responder.write(QHttpServerResponse::StatusCode::NotFound);
        return;
    }

    // Seeking: the transcode pipe is forward-only (chunked, no HTTP Range,
    // always streamed from the start of the file), so the player cannot seek
    // by setting video.currentTime - Chromium turns that into a runaway
    // playhead. Instead it restarts the stream at the requested position
    // (?start=<seconds>, see VideoService.restartTranscodeAt); -ss before -i
    // seeks the demuxer (see Transcoder::buildTranscodeArgs). A missing,
    // malformed, non-positive or non-finite value simply transcodes from the
    // start, as before.
    double startSeconds = 0.0;
    if(request.query().hasQueryItem("start")) {
        bool ok = false;
        const double parsed = request.query().queryItemValue("start").toDouble(&ok);
        if(ok && qIsFinite(parsed) && parsed > 0.0) {
            startSeconds = parsed;
        }
    }
    if(startSeconds > 0.0) {
        // Seek restarts are the interesting case: log them so a player that
        // restarts at the wrong position can be told apart (in the server log)
        // from one that never sent the parameter at all.
        LogHandler::Debug("Transcode: seeking to " + QString::number(startSeconds) + "s: " + filename);
    }

    // The encoded data is streamed from the ffmpeg child process long after this
    // handler returns, so the (move-only) responder has to outlive the call.
    // Hand it to a shared_ptr that the process callbacks capture.
    auto res = std::make_shared<QHttpServerResponder>(std::move(responder));

    // The chunked response headers are held back until the first encoded byte
    // arrives: a GPU pipeline that cannot start on this host (driver missing,
    // device unreachable, codec NVDEC does not cover) dies before producing a
    // single byte, and only while the response is still a plain status line can
    // it be retried with the software pipeline as if nothing had happened.
    struct StreamContext {
        QHttpHeaders headers;
        bool headersSent = false;
        bool gotData = false;
        bool softwareRetried = false;
        std::function<void(Transcoder::GpuBackend)> start;
        // Delivery telemetry for the live stream: the server log otherwise says
        // nothing about a running transcode, so a choppy playback session cannot
        // be correlated with what the server was actually sending.
        QElapsedTimer elapsed;
        qint64 bytesSent = 0;
        qint64 chunks = 0;
        qint64 lastLogMs = 0;
    };
    auto ctx = std::make_shared<StreamContext>();
    ctx->headers.append(QHttpHeaders::WellKnownHeader::ContentType, "video/mp4");
    ctx->headers.append(QHttpHeaders::WellKnownHeader::CacheControl, "no-store");
    ctx->start = [res, ctx, filename, startSeconds, this](Transcoder::GpuBackend backend) {
        LogHandler::Debug(QString("Transcode stream start: %1 (backend %2, from %3s)")
            .arg(filename)
            .arg(backend == Transcoder::GpuBackend::Nvidia ? QStringLiteral("NVDEC+NVENC")
                 : backend == Transcoder::GpuBackend::Vaapi ? QStringLiteral("VAAPI")
                 : backend == Transcoder::GpuBackend::VideoToolbox ? QStringLiteral("VideoToolbox")
                 : backend == Transcoder::GpuBackend::VideoToolboxScaled ? QStringLiteral("VideoToolbox+scaled")
                                                                         : QStringLiteral("software"))
            .arg(startSeconds));
        ctx->elapsed.start();
        Transcoder::startTranscode(filename, this,
            [res, ctx, filename](QByteArray data) {
                if(res->isResponseCanceled())
                    return;
                if(!ctx->headersSent) {
                    res->writeBeginChunked(ctx->headers, QHttpServerResponse::StatusCode::Ok);
                    ctx->headersSent = true;
                }
                ctx->gotData = true;
                ctx->bytesSent += data.size();
                ++ctx->chunks;
                if (ctx->chunks == 1) {
                    // First-byte latency: how long the browser waited for the
                    // first encoded fragment. A multi-second value here is why a
                    // player gives up on a slow transcode before it ever plays.
                    LogHandler::Debug(QString("Transcode first byte after %1 ms: %2")
                        .arg(ctx->elapsed.elapsed()).arg(filename));
                }
                // Every 5 s of stream: how much has gone out and at what rate.
                // A rate that collapses mid-playback means the server side
                // starved; a steady rate with choppy video means the browser
                // side (decode/buffer) is the problem.
                const qint64 nowMs = ctx->elapsed.elapsed();
                if (nowMs - ctx->lastLogMs >= 5000) {
                    ctx->lastLogMs = nowMs;
                    const double mib = double(ctx->bytesSent) / (1024.0 * 1024.0);
                    const double secs = double(nowMs) / 1000.0;
                    LogHandler::Debug(QString("Transcode stream: %1 MiB in %2 s (%3 MiB/s, %4 chunks)")
                        .arg(mib, 0, 'f', 1).arg(secs, 0, 'f', 1).arg(mib / secs, 0, 'f', 2).arg(ctx->chunks));
                }
                res->writeChunk(data);
            },
            [res, ctx, filename, backend](int exitCode, QProcess::ExitStatus status) {
                if(res->isResponseCanceled())
                    return;
                LogHandler::Debug(QString("Transcode stream finished: exit %1 (%2), %3 MiB in %4 chunks over %5 s")
                    .arg(exitCode)
                    .arg(status == QProcess::NormalExit ? QStringLiteral("normal exit") : QStringLiteral("crashed"))
                    .arg(double(ctx->bytesSent) / (1024.0 * 1024.0), 0, 'f', 1)
                    .arg(ctx->chunks)
                    .arg(double(ctx->elapsed.elapsed()) / 1000.0, 0, 'f', 1));
                if(!ctx->gotData) {
                    if(backend != Transcoder::GpuBackend::None && !ctx->softwareRetried) {
                        LogHandler::Warn(QString("Transcode of %1 produced no data on the GPU pipeline; retrying in software.").arg(filename));
                        ctx->softwareRetried = true;
                        ctx->start(Transcoder::GpuBackend::None);
                        return;
                    }
                    if(!ctx->headersSent) {
                        LogHandler::Error(QString("Transcode of %1 produced no data.").arg(filename));
                        res->write(QHttpServerResponse::StatusCode::InternalServerError);
                    } else {
                        // Qt's writeEndChunked() runs its argument through
                        // writeChunk(), which warns on empty data ("Chunk must
                        // have length > 0") before writing the terminator -
                        // the warning is cosmetic, the response ends correctly.
                        res->writeEndChunked(QByteArray());
                    }
                    return;
                }
                if(status != QProcess::NormalExit || exitCode != 0)
                    LogHandler::Warn(QString("Transcode of %1 ended with exit code %2").arg(filename).arg(exitCode));
                res->writeEndChunked(QByteArray());
            },
            [res]() {
                return res->isResponseCanceled();
            },
            startSeconds, backend);
    };
    // The probe shells out to ffmpeg and must not run on the server thread:
    // on the first stream request of a process it would stall every other
    // request - including this one - for as long as the probe takes, while
    // the browser waits for the first byte. Probe on a pool thread and start
    // the stream from the queued call below; the response has not sent its
    // headers yet, so deferring the first byte is invisible to the client.
    // Later requests read the cached answer and start immediately.
    // The fast path also needs the source resolution cached: effectiveBackend
    // probes it for the VideoToolbox zero-copy routing, and on a cache miss
    // that shells out to ffmpeg - which must stay off the server thread, same
    // as the GPU probe. probeInfoCached() is a stat-only check.
    // Check the enableHardwareEncoding setting: if disabled, force software transcoding.
    // This gives users control over whether to use GPU hardware encoding or fall back
    // to software (libx264). Note: if webTranscoding is disabled, the WebUI won't
    // request transcoding at all, so this check is never reached in that case.
    const bool hardwareEncodingEnabled = SettingsHandler::getSetting(SettingKeys::enableHardwareEncoding).toBool();
    if (!hardwareEncodingEnabled) {
        LogHandler::Debug("Transcode: enableHardwareEncoding setting is disabled, using software pipeline");
        ctx->start(Transcoder::GpuBackend::None);
        return;
    }
    if (Transcoder::gpuProbeDone() && Transcoder::probeInfoCached(filename)) {
        ctx->start(Transcoder::effectiveBackend(filename, Transcoder::gpuBackend()));
    } else {
        (void)QtConcurrent::run([this, ctx, filename]() {
            const Transcoder::GpuBackend backend = Transcoder::effectiveBackend(filename, Transcoder::gpuBackend());
            QMetaObject::invokeMethod(this, [ctx, backend]() {
                ctx->start(backend);
            }, Qt::QueuedConnection);
        });
    }
}


// Duration of a media item, for the web player's timeline and heat map while it
// is playing a server transcode. The transcode is a fragmented MP4 streamed to
// a pipe, which cannot carry its own duration (see Transcoder::probeDuration),
// so the player asks here instead of trusting video.duration.
void HttpHandler::handleTranscodeDuration(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    if(!isAuthenticated(request)) {
        responder.write(QHttpServerResponse::StatusCode::Unauthorized);
        return;
    }

    QString parameter = getURL(request);
    QString apiStr("/transcodeduration/");
    QString mediaName = parameter.replace(parameter.indexOf(apiStr), apiStr.size(), "");
    if(mediaName.contains("../"))
    {
        responder.write(QHttpServerResponse::StatusCode::Forbidden);
        return;
    }
    LibraryListItem27* libraryItem = _mediaLibraryHandler->findItemByPartialMediaPath(mediaName);
    if(!libraryItem) {
        LogHandler::Error(QString("Transcode duration: media item not found (%1)").arg(mediaName));
        responder.write(QHttpServerResponse::StatusCode::NotFound);
        return;
    }

    // Transcoder::probeDuration shells out to ffmpeg and BLOCKS until it exits
    // (typically 50-150ms, but up to the 15s finish timeout on a hung or
    // unreadable mount). QHttpServer runs handlers on its own thread, so
    // probing here would stall every other request - including the transcode
    // stream that is feeding the very video this duration is needed for. Probe
    // on a pool thread and hand the answer back to this thread to write, the
    // same way handleTranscodeStream keeps the ffmpeg work off the server
    // thread. The responder is move-only, so it travels in a shared_ptr.
    auto res = std::make_shared<QHttpServerResponder>(std::move(responder));
    const QString path = libraryItem->path;
    // (void): the QFuture is deliberately dropped - nothing waits on the probe,
    // the answer arrives through the queued call below.
    (void)QtConcurrent::run([this, res, path]() {
        const double seconds = Transcoder::probeDuration(path);
        // Write from the server's own thread: the responder belongs to it. If
        // this handler is destroyed first (server shutdown) Qt drops the queued
        // call and the request is simply never answered.
        QMetaObject::invokeMethod(this, [res, seconds]() {
            // The client may have given up while the probe ran (navigated away,
            // or stopped waiting). Writing to a canceled responder is pointless -
            // skip it, as handleTranscodeStream does.
            if (res->isResponseCanceled())
                return;
            QJsonObject root;
            // 0.0 when the duration cannot be determined; the player then leaves
            // the timeline as-is rather than showing a wrong number.
            root["duration"] = seconds;
            QHttpHeaders headers;
            headers.append(QHttpHeaders::WellKnownHeader::CacheControl, "no-store");
            res->write(QJsonDocument(root), headers, QHttpServerResponse::StatusCode::Ok);
        }, Qt::QueuedConnection);
    });
}


void HttpHandler::sendWebSocketTextMessage(QString command, QString message)
{
    if(_webSocketHandler)
        _webSocketHandler->sendCommand(command, message);
}

void HttpHandler::stopAllMedia()
{
    sendWebSocketTextMessage("stopAllMedia");
}

void HttpHandler::onSetLibraryLoaded()
{
    _libraryLoaded = true;
    invalidateMediaListCache();
    if(_webSocketHandler)
        _webSocketHandler->sendCommand("mediaLoaded");
}
void HttpHandler::onSetLibraryLoading()
{
    _libraryLoaded = false;
    invalidateMediaListCache();
    if(_webSocketHandler)
        _webSocketHandler->sendCommand("mediaLoading");
}

void HttpHandler::onLibraryLoadingStatusChange(QString message) {
    _libraryLoadingStatus = message;
    if(_webSocketHandler)
        _webSocketHandler->sendCommand("mediaLoadingStatus", message);
}

bool HttpHandler::isAuthenticated(const QHttpServerRequest &request)
{
    LogHandler::Debug("Auth from cookie.");
    return isSessionValid(getCookie(request, "sessionID"));
}

bool HttpHandler::isSessionValid(const QString &sessionID)
{
    // No web password configured -> authentication is disabled.
    if(SettingsHandler::hashedWebPass().isEmpty()) {
        return true;
    }
    if(sessionID.isEmpty())
        return false;
    bool isAuthed = m_authenticated.contains(sessionID);
    if(!isAuthed) {
        LogHandler::Debug("Auth from cookie failed");
    } else {
        // Keep date last accessed.
        m_authenticated[sessionID] = QDateTime::currentDateTime();
    }
    return isAuthed;
}

void HttpHandler::touchSession(const QString &sessionID)
{
    // WebSocket activity counts as session activity, so a live socket keeps the
    // session from expiring (the 1hr sliding window) without any HTTP request.
    if(!sessionID.isEmpty() && m_authenticated.contains(sessionID))
        m_authenticated[sessionID] = QDateTime::currentDateTime();
}

QString HttpHandler::getURL(const QHttpServerRequest &request)
{
    auto match = request.url();;//.state["match"].value<QRegularExpressionMatch>();
    return match.path();
}

QString HttpHandler::getCookie(const QHttpServerRequest &request, const QString& name)
{
    auto headers = request.headers();
    auto cookieHeader = headers.wellKnownHeaderName(QHttpHeaders::WellKnownHeader::Cookie);
    auto header = request.headers().value(cookieHeader);
    QString cookie = QString(header.constData());
    if(cookie.contains("="))
    {
        auto arr = cookie.split("=");
        for (int i=0; i<arr.length(); i++) {
            if(arr[i] == name) {
                return arr[i+1];
            }
        }
    }
    return cookie;
}

void HttpHandler::sendFile(QHttpServerResponder &responder, const QString &path)
{
    QHttpHeaders headers;
    sendFile(responder, headers, path);
}

void HttpHandler::sendFile(QHttpServerResponder &responder, QHttpHeaders& headers, const QString &path)
{
    QFile fileInfo(path);
    // headers.append("filename", fileInfo.fileName());
    // QString mimeType = mimeDatabase.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();
    // if(mimeType.contains("empty")) {
    //     LogHandler::Debug("");
    // }
    // headers.append("Content-Type", mimeType);
    // // responder.write(fileInfo.readAll(), headers, QHttpServerResponse::StatusCode::Ok);
    QHttpServerResponse response = QHttpServerResponse::fromFile(path);
    // response.headers().append("filename", fileInfo.fileName());
    response.headers().append(QHttpHeaders::WellKnownHeader::ContentLength, QString::number(fileInfo.size()));
    responder.sendResponse(response);
    // if(response.mimeType() == "application/x-empty") {
    //     LogHandler::Debug("");
    // }

}

// void HttpHandler::sendFile(const QByteArray &data, const QByteArray &mimeType)
// {
//     // const QByteArray mimeType = QMimeDatabase().mimeTypeForFileNameAndData(fileName, data).name().toLocal8Bit();
//     return QHttpServerResponse(mimeType, data);
// }

// void HttpHandler::sendFile(const QIODevice &device)
// {

// }

QHttpServerResponse HttpHandler::sendFile(const QString &path)
{
    LogHandler::Debug("HttpHandler::sendFile: "+ path);
    QHttpHeaders headers;
    return sendFile(path, headers);
}

QHttpServerResponse HttpHandler::sendFile(const QString &path, QHttpHeaders &headers)
{
    QFile fileInfo(path);
    // headers.append("filename", fileInfo.fileName());
    // QString mimeType = mimeDatabase.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();
    // if(mimeType.contains("empty")) {
    //     LogHandler::Debug("");
    // }
    // headers.append("Content-Type", mimeType);
    auto response = QHttpServerResponse::fromFile(path);
    // response.headers().append("filename", fileInfo.fileName());
    return response;
}

void HttpHandler::inputDeviceConnectionChange(QJsonObject input)
{
    ConnectionInterface selectedInputDevice = static_cast<ConnectionInterface>(input["selectedDevice"].toInt(0));
    QString deoAddress = input["deoAddress"].toString();
    QString deoPort = input["deoPort"].toString();
    if(deoAddress != SettingsHandler::getDeoAddress() || deoPort != SettingsHandler::getDeoPort())
    {
        SettingsHandler::setDeoAddress(deoAddress);
        SettingsHandler::setDeoPort(deoPort);
        if(selectedInputDevice == ConnectionInterface::HereSphere)
            emit connectInputDevice(ConnectionInterface::HereSphere, true);
    }
}

void HttpHandler::outputDeviceConnectionChange(QJsonObject output)
{
    ConnectionInterface selectedOutputDevice = static_cast<ConnectionInterface>(output["selectedDevice"].toInt(0));
    QString networkAddress = output["networkAddress"].toString();
    QString networkPort = output["networkPort"].toString();
    NetworkProtocol networkProtocol = static_cast<NetworkProtocol>(output["networkProtocol"].toInt());
    if(!networkAddress.isEmpty() && (networkAddress != SettingsHandler::getServerAddress()
                                      || networkPort != SettingsHandler::getServerPort()
                                      || networkProtocol != SettingsHandler::getSelectedNetworkProtocol()))
    {
        SettingsHandler::setServerAddress(networkAddress);
        SettingsHandler::setServerPort(networkPort);
        SettingsHandler::setSelectedNetworkProtocol(networkProtocol);
        if(selectedOutputDevice == ConnectionInterface::Network)
            emit connectOutputDevice(ConnectionInterface::Network, true);
    }
    QString serialPort = output["serialPort"].toString();
    if(!serialPort.isEmpty() && serialPort != SettingsHandler::getSerialPort())
    {
        SettingsHandler::setSerialPort(serialPort);
        if(selectedOutputDevice == ConnectionInterface::Serial)
            emit connectOutputDevice(ConnectionInterface::Serial, true);
    }
}

void HttpHandler::on_webSocketClient_Connected(QWebSocket* client)
{
    if(_webSocketHandler) {
        QString command = _libraryLoaded ? "mediaLoaded" : "mediaLoading";
        client->sendTextMessage("{ \"command\": \""+command+"\"}");
        client->sendTextMessage("{ \"command\": \"mediaLoadingStatus\", \"message\": \""+_libraryLoadingStatus+"\"}");
        // A running external player session: send the new client the current
        // position immediately (with the playing item's id) so it adopts the
        // session instead of showing an empty player. Without this the client
        // would wait for the next ~10 Hz position update from the external
        // player. The id is empty when nothing is playing, in which case there
        // is nothing to adopt and no message is sent.
        QString id = XMediaStateHandler::getPlayingID();
        if(!id.isEmpty()) {
            QJsonObject obj;
            obj["time"] = m_externalPlayerTime;
            obj["duration"] = 0;
            obj["playing"] = false;
            obj["playbackSpeed"] = 1.0;
            obj["id"] = id;
            _webSocketHandler->sendCommand("externalMediaPosition", obj, client);
        }
    }
}

void HttpHandler::on_DeviceConnection_StateChange(ConnectionChangedSignal status)
{
    if(_webSocketHandler)
        _webSocketHandler->sendDeviceConnectionStatus(status);
}

void HttpHandler::onSettingChange(QString settingName, QVariant value)
{
    _webSocketHandler->onSettingChange(settingName, value);
}

void HttpHandler::itemUpdated(const LibraryListItem27 *item, const QVector<int>& roles)
{
    if(!item)
        return;
    QString roleslist;
    foreach (int role, roles) {
        roleslist += QString::number(role);
        if(roles.indexOf(role) < roles.length() - 1)
            roleslist +=",";
    }
    QJsonDocument doc(createMediaObject(*item, m_hostAddress));
    _mediaLibraryHandler->getLibraryCache()->unlock();
    QString itemJson = QString(doc.toJson(QJsonDocument::Compact));
    _webSocketHandler->sendUpdateItem(itemJson, roleslist);
}
