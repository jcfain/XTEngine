#include "xtengine.h"

#include "lib/handler/xmediastatehandler.h"
#include "lib/struct/ScriptInfo.h"
#include "lib/lookup/SettingMap.h"
#include "lib/struct/LibraryListItem.h"
#include "lib/struct/ChannelModel.h"
#include "lib/struct/LibraryListItemMetaData.h"

XTEngine::XTEngine(QString appName, QObject* parent) : QObject(parent)
{
    QCoreApplication::setOrganizationName("cUrbSide prOd");
    QCoreApplication::setApplicationName(appName.isEmpty() ? "XTEngine" : appName);
    QCoreApplication::setApplicationVersion(SettingsHandler::XTEVersion);

    qRegisterMetaType<QItemSelection>();
    // qRegisterMetaTypeStreamOperators<QList<QString>>("QList<QString>");
    // qRegisterMetaTypeStreamOperators<ChannelModel>("ChannelModel");
    qRegisterMetaType<ChannelDimension>("ChannelDimension");
    qRegisterMetaType<ChannelType>("ChannelType");
    qRegisterMetaType<ChannelTimeType>("ChannelTimeType");
    qRegisterMetaType<FunscriptAction>("FunscriptAction");
    // qRegisterMetaTypeStreamOperators<ChannelName>("ChannelName");
    // qRegisterMetaTypeStreamOperators<DecoderModel>("DecoderModel");
    // qRegisterMetaTypeStreamOperators<XMediaStatus>("XMediaStatus");
    // qRegisterMetaTypeStreamOperators<LibraryListItem>("LibraryListItem");
    //qRegisterMetaType<LibraryListItem>();
    // qRegisterMetaTypeStreamOperators<QMap<QString, QList<LibraryListItem>>>("QMap<QString, QList<LibraryListItem>>");
    // qRegisterMetaTypeStreamOperators<QList<LibraryListItem>>("QList<LibraryListItem>");
    qRegisterMetaType<LibraryListItem27>();
    // qRegisterMetaTypeStreamOperators<LibraryListItem27>("LibraryListItem27");
    // qRegisterMetaTypeStreamOperators<QMap<QString, QList<LibraryListItem27>>>("QMap<QString, QList<LibraryListItem27>>");
    // qRegisterMetaTypeStreamOperators<QList<LibraryListItem27>>("QList<LibraryListItem27>");
    // qRegisterMetaTypeStreamOperators<TCodeVersion>("TCodeVersion");
    // qRegisterMetaTypeStreamOperators<LibraryListItemMetaData>("LibraryListItemMetaData");
    qRegisterMetaType<LibraryListItemMetaData>("LibraryListItemMetaData");
    qRegisterMetaType<LibraryListItemMetaData258>("LibraryListItemMetaData258");
    // qRegisterMetaTypeStreamOperators<Bookmark>("Bookmark");
    qRegisterMetaType<QVector<int> >("QVector<int>");
    qRegisterMetaType<QList<LibraryListItem>>("QList<LibraryListItem>");
    qRegisterMetaType<QList<DecoderModel>>("DecoderModel");
    qRegisterMetaType<QList<ChannelModel>>("ChannelModel");

    qRegisterMetaType<ScriptInfo>("ScriptInfo");
    qRegisterMetaType<QList<ScriptInfo>>("QList<ScriptInfo>");

    XSettingsMap::init();
    SettingsHandler::init(this);
    SettingsHandler::Load();
    _tcodeFactory = new TCodeFactory(0.0, 1.0, this);
    _connectionHandler = new ConnectionHandler(this);
    _tcodeHandler = new TCodeHandler(this);
    connect(_tcodeHandler, &TCodeHandler::delayTCode, _connectionHandler, &ConnectionHandler::delayTCode);
    _syncHandler = new SyncHandler(_tcodeHandler, this);
    _settingsActionHandler = new SettingsActionHandler(_syncHandler, this);
    connect(_settingsActionHandler, &SettingsActionHandler::actionExecuted, this, [this](QString action, QString actionExecuted) {
        if (action == actions.SkipToMoneyShot)
        {
            skipToMoneyShot();
        }
        else if (action == actions.SkipToAction)
        {
            skipToNextAction();
        }
    });
    _mediaLibraryHandler = new MediaLibraryHandler(this);
    XMediaStateHandler::setMediaLibraryHandler(_mediaLibraryHandler);

    m_scheduler = new Scheduler(_mediaLibraryHandler, this);
    if(SettingsHandler::scheduleLibraryLoadEnabled())
        m_scheduler->startLibraryLoadSchedule();
    // connect(_mediaLibraryHandler, &MediaLibraryHandler::libraryLoading, this, [this](){
    //     emit stopAllMedia();
    // });
    m_heatmap = new HeatMap(this);
    connect(m_heatmap, &HeatMap::maxHeat, this, [](qint64 maxHeatAt) {
        if(maxHeatAt > 0) {
            auto item = XMediaStateHandler::getPlaying();
            if(item)
                SettingsHandler::instance()->setMoneyShot(*item, maxHeatAt, false);
        }
    });


    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this]() {
        LogHandler::Info("XTEngine about to quit");
        SettingsHandler::Save();
        _syncHandler->stopAll();
    });
    connect(this, &XTEngine::destroyed, this, []() {
        LogHandler::Debug("XTEngine destroyed");
    });
}

XTEngine::~XTEngine()
{
    // Drain all background workers (thumb / metadata / loading / cleanup)
    // BEFORE the QObject children are destroyed. The QSettings child is created
    // first (in SettingsHandler::init) and therefore destroyed last, but the
    // thumb/metadata workers run on the global thread pool and can outlive this
    // object. Without this, a worker racing shutdown calls
    // SettingsHandler::updateLibraryListItemMetaData -> storeMediaMetaDatas ->
    // QSettings::setValue on an already-destroyed QSettings and segfaults.
    //
    // Order matters:
    //   1. Arm the SettingsHandler shutdown flag so any in-flight worker that is
    //      about to write to settings bails out immediately (safety net).
    //   2. Block until every worker has fully exited, guaranteeing none of them
    //      is mid-write when the QSettings child is torn down below.
    SettingsHandler::shutdown();
    if(_mediaLibraryHandler)
        _mediaLibraryHandler->stopAllSubProcesses();
}

void XTEngine::init()
{
    if(SettingsHandler::getEnableHttpServer())
    {
        _httpHandler = new HttpHandler(_mediaLibraryHandler, this);
        connect(_httpHandler, &HttpHandler::tcode, _connectionHandler, &ConnectionHandler::sendTCode);
        connect(_httpHandler, &HttpHandler::xtpWebPacketReceive, _connectionHandler, &ConnectionHandler::inputMessageSend);
        connect(_httpHandler, &HttpHandler::restartService, SettingsHandler::instance(), &SettingsHandler::Restart);
        connect(_httpHandler, &HttpHandler::skipToMoneyShot, this, &XTEngine::skipToMoneyShot);
        connect(_httpHandler, &HttpHandler::skipToNextAction, this, &XTEngine::skipToNextAction);
        connect(_httpHandler, &HttpHandler::cleanupThumbs, _mediaLibraryHandler, &MediaLibraryHandler::cleanGlobalThumbDirectory);
        connect(_httpHandler, &HttpHandler::connectInputDevice, this, [this](ConnectionInterface deviceName, bool checked) {
            if(deviceName == ConnectionInterface::Gamepad) {
                SettingsHandler::setGamepadEnabled(checked);
                if(checked)
                    _connectionHandler->initInputConnection(ConnectionInterface::Gamepad);
                else
                    _connectionHandler->disposeInputConnection(ConnectionInterface::Gamepad);
            } else {
                _connectionHandler->initInputConnection(deviceName);
            }
        });
        connect(_httpHandler, &HttpHandler::connectOutputDevice, _connectionHandler, &ConnectionHandler::initOutputConnection);
        connect(this, &XTEngine::stopAllMedia, _httpHandler, &HttpHandler::stopAllMedia);
        connect(_connectionHandler, &ConnectionHandler::connectionChange, _httpHandler, &HttpHandler::on_DeviceConnection_StateChange);
        connect(_httpHandler, &HttpHandler::settingChange, qOverload<QString, QVariant>(SettingsHandler::changeSetting));
        connect(syncHandler(), &SyncHandler::channelPositionChange, _httpHandler, &HttpHandler::channelPositionChange);
        connect(syncHandler(), &SyncHandler::togglePaused, _httpHandler, &HttpHandler::scriptTogglePaused);
        connect(m_heatmap, &HeatMap::svgGenerated, _httpHandler, &HttpHandler::heatmapGenerated);
        connect(_httpHandler, &HttpHandler::mediaAction, settingsActionHandler(), &SettingsActionHandler::media_action);
        connect(settingsActionHandler(), &SettingsActionHandler::actionExecuted, httpHandler(), &HttpHandler::actionExecuted);
        connect(_httpHandler, &HttpHandler::swapScript, _syncHandler, QOverload<const ScriptInfo&>::of(&SyncHandler::swap));
        connect(_httpHandler, &HttpHandler::updateMetadata, _syncHandler, &SyncHandler::updateMetadata);
        connect(SettingsHandler::instance(), &SettingsHandler::settingChange, _httpHandler, &HttpHandler::onSettingChange);

        connect(_httpHandler, &HttpHandler::setMoneyShot, this, [this](QString itemID, qint64 pos) {
            if(pos > 0) {
                auto item = mediaLibraryHandler()->findItemByID(itemID);
                if(item)
                    SettingsHandler::instance()->setMoneyShot(*item, pos, false);
            }
        });


        connect(_httpHandler, &HttpHandler::clean1024, this, [this]() {
            _mediaLibraryHandler->startMetadata1024Cleanup();
        });
        _httpHandler->listen();
    }

    connect(SettingsHandler::instance(), &SettingsHandler::settingChange, this, [this](QString key, QVariant value) {
        if(key == SettingKeys::scheduleLibraryLoadTime)
        {
            QTime newTime = QTime::fromString(value.toString());
            if(newTime.isValid())
                m_scheduler->runTimeChange(newTime);
        }
        else if(key == SettingKeys::scheduleLibraryLoadEnabled)
        {
            scheduleLibraryLoadEnableChange(value.toBool());
        }
        else if(key == SettingKeys::globalOffset)
        {
            FunscriptHandler::setGlobalOffset(value.toInt());
        }
        else if(key == SettingKeys::globalOffsetWeb)
        {
            FunscriptHandler::setGlobalOffsetWeb(value.toInt());
        }
    });
    
    connect(_connectionHandler, &ConnectionHandler::inputMessageReceived, _syncHandler, [this](InputConnectionPacket packet) {
        if(!_mediaLibraryHandler->isLoadingMediaPaths())
            _syncHandler->searchForFunscript(packet);
        else
            LogHandler::Warn("Waiting for media paths to load to search for funscripts....");
    });
    connect(_connectionHandler, &ConnectionHandler::inputMessageReceived, this, [](InputConnectionPacket packet) {
        XMediaStateHandler::updateDuration(packet.path, packet.currentTime, packet.duration);
    });
    connect(_connectionHandler, &ConnectionHandler::inputMessageReceived, this, [this](InputConnectionPacket packet) {
        // The web heat map can be waiting on the media duration (the
        // funscript loaded before the player reported it) - let the heat map
        // know once a duration is available.
        if(packet.duration > 0) {
            auto playingItem = XMediaStateHandler::getPlaying();
            if(playingItem && playingItem->duration == 0)
                playingItem->duration = packet.duration;
            m_heatmap->durationReported(packet.path, packet.duration);
        }
    });
    connect(_connectionHandler, &ConnectionHandler::inputMessageReceived, this, [this](InputConnectionPacket packet) {
        // Forward the external player's (HereSphere/DeoVR) playback position
        // to the web client so the external player UI can show a position
        // indicator on the heat map. Sync packets arrive much faster than a
        // position line needs, so throttle to ~10 Hz.
        if(!_httpHandler)
            return;
        if(packet.duration <= 0)
            return;
        if(m_externalMediaPositionTimer.isValid() && m_externalMediaPositionTimer.elapsed() < 100)
            return;
        m_externalMediaPositionTimer.start();
        // The playing item's id rides along with the position so a web client
        // that opens while a session is running can adopt it from this stream
        // (see ExternalPlayerComponent). Empty when nothing is playing.
        _httpHandler->externalMediaPosition(packet.currentTime, packet.duration, packet.playing, packet.playbackSpeed, XMediaStateHandler::getPlayingID());
    });
    connect(_connectionHandler, &ConnectionHandler::action, _settingsActionHandler, &SettingsActionHandler::media_action);
    connect(_connectionHandler, &ConnectionHandler::inputConnectionChange, this, [this](ConnectionChangedSignal event) {
        auto selectedInputDevice = _connectionHandler->getSelectedInputConnection();
        if(event.type == ConnectionDirection::Input && (!selectedInputDevice || selectedInputDevice->name() == event.connectionName))
        {
            _syncHandler->on_input_device_change(selectedInputDevice);
            if(event.status == ConnectionStatus::Connected)
            {
               _syncHandler->stopAll();
            }
        }
    });
    connect(_connectionHandler, &ConnectionHandler::outputConnectionChange, this, [this](ConnectionChangedSignal event) {
        auto selectedOutputDevice = _connectionHandler->getSelectedOutputConnection();
        if(event.type == ConnectionDirection::Output && (!selectedOutputDevice || selectedOutputDevice->name() == event.connectionName))
        {
            _syncHandler->on_output_device_change(selectedOutputDevice);
            if(event.status == ConnectionStatus::Connected)
            {
                _connectionHandler->sendTCode(_tcodeHandler->getAllHome());
            }
        }
    });

    connect(_syncHandler, &SyncHandler::sendTCode, _connectionHandler, &ConnectionHandler::sendTCode);
    connect(_syncHandler, &SyncHandler::funscriptLoaded, this, [this](QString funscriptPath) {
        // Generate first load moneyshot based off heatmap if not already set.
        auto funscript = _syncHandler->getFunscript();
        if(funscript)
        {
            auto playingItem = XMediaStateHandler::getPlaying();
            if(playingItem && playingItem->metadata.moneyShotMillis > 0)
                return;
            m_heatmap->getMaxHeatAsync(funscript->actions);
        }
    });
    connect(_syncHandler, &SyncHandler::funscriptLoaded, this, [this](QString funscriptPath) {
        // Generate the funscript heat map SVG for the web client. The media
        // duration can arrive after the funscript loads (the player reports
        // it in sync packets) - requestSvg() holds the actions pending until
        // the duration is known (see the inputMessageReceived connection).
        auto funscript = _syncHandler->getFunscript();
        if(!funscript) {
            LogHandler::Debug("Heatmap: funscriptLoaded but no funscript loaded - skipping svg");
            return;
        }
        auto playingItem = XMediaStateHandler::getPlaying();
        QString mediaPath = playingItem ? playingItem->path : QString();
        qint64 duration = playingItem ? (qint64)playingItem->duration : 0;
        LogHandler::Debug(QString("Heatmap: funscriptLoaded - playing: %1, duration: %2, actions: %3")
            .arg(mediaPath).arg(duration).arg(funscript->actions.size()));
        m_heatmap->requestSvg(mediaPath, funscript->actions, duration);
    });
    connect(_syncHandler, &SyncHandler::funscriptSearchResult, this, &XTEngine::onFunscriptSearchResult);


    // connect(XMediaStateHandler::instance(), &XMediaStateHandler::playing, _syncHandler, &SyncHandler::updateMetadata);

    connect(_settingsActionHandler, &SettingsActionHandler::tcode_action, this, [this](QString tcode) {
        if(tcode == "DHOME") {
            tcode = _tcodeHandler->getAllHome();
        }
        _connectionHandler->sendTCode(tcode);
    });
    _connectionHandler->init();

    _mediaLibraryHandler->loadLibraryAsync();
}

void XTEngine::scheduleLibraryLoadEnableChange(bool enabled)
{
    enabled ?
        m_scheduler->startLibraryLoadSchedule() :
        m_scheduler->stopLibraryLoadSchedule();
}

void XTEngine::onFunscriptSearchResult(QString mediaPath, QString funscriptPath, qint64 mediaDuration)
{
    bool error = false;
    if(funscriptPath.isEmpty())
    {
        LogHandler::Warn("Funscript path was empty when starting sync");
        // error = true;
    }
    if(mediaPath.isEmpty())
    {
        LogHandler::Warn("Media path was empty when starting sync");
        error = true;
    }
    if(_mediaLibraryHandler->isLoadingMediaPaths())
    {
        LogHandler::Warn("Please wait for library paths has been loaded before starting sync...");
        error = true;
    }
    if(error)
        return;
    LogHandler::Debug("Starting sync: "+funscriptPath);
    auto fileName = QUrl(mediaPath).fileName();
    auto itemRef = _mediaLibraryHandler->findItemByName(fileName);
    if(!itemRef) {
        LogHandler::Error("No external item found in media library. Setting up temporary item for: "+mediaPath);
        _mediaLibraryHandler->setupTempExternalItem(mediaPath, funscriptPath, mediaDuration);
        itemRef = _mediaLibraryHandler->findItemByName(fileName);
        XMediaStateHandler::setPlaying(itemRef);
    } else {
        XMediaStateHandler::setPlaying(itemRef);
    }
    _syncHandler->syncInputDeviceFunscript(*itemRef);
}

void XTEngine::skipToNextAction()
{
    if(SettingsHandler::getEnableHttpServer() && _syncHandler->isPlayingVR())
    {
        qint64 nextActionMillis = _syncHandler->getFunscriptNext();

        if(nextActionMillis > 1500)
        {
            _httpHandler->sendWebSocketTextMessage("skipToNextAction", QString::number((nextActionMillis / 1000) - 1, 'f', 1));
        }
    }
}

void XTEngine::skipToMoneyShot()
{
    _syncHandler->skipToMoneyShot();
    if(SettingsHandler::getEnableHttpServer())
        _httpHandler->sendWebSocketTextMessage("skipToMoneyShot");
}

//void XTEngine::processVRMetaData(QString videoPath, QString funscriptPath, qint64 duration)
//{
//    QFileInfo videoFile(videoPath);
//    QString fileNameTemp = videoFile.fileName();
//    QString videoPathTemp = videoFile.fileName();
//    QString mediaExtension = "*" + fileNameTemp.remove(0, fileNameTemp.length() - (fileNameTemp.length() - fileNameTemp.lastIndexOf('.')));
//    QString scriptNoExtension = videoPathTemp.remove(videoPathTemp.lastIndexOf('.'), videoPathTemp.length() - 1);
//    QString zipFile;
//    if(funscriptPath.endsWith(".zip"))
//        zipFile = funscriptPath;
//    LibraryListItem27 vrItem ;
//    vrItem.type = LibraryListItemType::VR;
//    vrItem.path = videoPath; // path
//    vrItem.name = videoFile.fileName(); // name
//    vrItem.nameNoExtension = scriptNoExtension; //nameNoExtension
//    vrItem.script = funscriptPath; // script
//    vrItem.scriptNoExtension = scriptNoExtension;
//    vrItem.mediaExtension = mediaExtension;
//    vrItem.zipFile = zipFile;
//    vrItem.modifiedDate = videoFile.birthTime().isValid() ? videoFile.birthTime().date() : videoFile.created().date();
//    vrItem.duration = (unsigned)duration;
//    _mediaLibraryHandler->setLiveProperties(vrItem);

//    auto itemRef = _mediaLibraryHandler->findItemByName(QUrl(videoPath).fileName());
//    XMediaStateHandler::setPlaying(itemRef ? LibraryListItem27(itemRef) : vrItem);
//    auto libraryListItemMetaData = SettingsHandler::getLibraryListItemMetaData(XMediaStateHandler::getPlaying().path);
//    SettingsHandler::setLiveOffset(libraryListItemMetaData.offset);
//}
