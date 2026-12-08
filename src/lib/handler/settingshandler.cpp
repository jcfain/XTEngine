#include "settingshandler.h"

#include "../tool/file-util.h"
#include "../tool/migration.h"
#include "../tool/mediaformat.h"

// Forward declaration: defined below, used in Load().
static QString normalizeHardwareDecodeValue(const QVariant& v);


QString SettingsHandler::buildTimeStampFromMacros(const char* date, const char* time)
{
    static const QHash<QString, int> monthMap = {
        {"Jan", 1}, {"Feb", 2}, {"Mar", 3}, {"Apr", 4}, {"May", 5}, {"Jun", 6},
        {"Jul", 7}, {"Aug", 8}, {"Sep", 9}, {"Oct", 10}, {"Nov", 11}, {"Dec", 12}
    };
    // SkipEmptyParts: single-digit days are space-padded ("Nov  5 2026"),
    // which would otherwise yield an empty token.
    const QStringList parts = QString::fromLatin1(date).split(' ', Qt::SkipEmptyParts);
    if (parts.size() != 3)
        return QString();
    const int month = monthMap.value(parts[0], 1);
    const int day = parts[1].toInt();
    return QString("%1-%2-%3T%4")
        .arg(parts[2])
        .arg(month, 2, 10, QChar('0'))
        .arg(day, 2, 10, QChar('0'))
        .arg(QString::fromLatin1(time));
}

const int SettingsHandler::XTEVersionMajor = VERSION_MAJOR;
const int SettingsHandler::XTEVersionMinor = VERSION_MINOR;
const int SettingsHandler::XTEVersionRevision = VERSION_REVISION;
const QString SettingsHandler::XTEVersionPhase = STRINGIFY(VERSION_PHASE);
const QString SettingsHandler::XTEVersion = VERSION_STRING;
const QString SettingsHandler::XTEBuildTimeStamp = buildTimeStampFromMacros(__DATE__, __TIME__);
const QString SettingsHandler::XTEVersionTimeStamp = QString(XTEVersion +" %1").arg(XTEBuildTimeStamp);
// XTE_COMMIT / XTE_COMMIT_DATE are stamped by CI with the exact git commit the
// engine was built from (SHA + author date), so the WebUI can show which commit
// is running. Local/dev builds leave them unset -> "unknown".
#ifndef XTE_COMMIT
#define XTE_COMMIT "unknown"
#endif
#ifndef XTE_COMMIT_DATE
#define XTE_COMMIT_DATE "unknown"
#endif
const QString SettingsHandler::XTECommit = QString::fromUtf8(XTE_COMMIT);
const QString SettingsHandler::XTECommitDate = QString::fromUtf8(XTE_COMMIT_DATE);

SettingsHandler::SettingsHandler(){
    m_settingsChangedNotificationDebounce.setSingleShot(true);
}
SettingsHandler::~SettingsHandler()
{
    if(m_syncFuture.isRunning())
        m_syncFuture.waitForFinished();
}

void SettingsHandler::init(QObject* parent)
{
    QString appPath = QString(qgetenv("APPIMAGE"));
    if(!appPath.isEmpty())
    {
        m_isAppImage = true;
        LogHandler::Debug("Is appimage "+appPath);
        _applicationDirPath = QFileInfo(appPath).absolutePath();
        m_appimageMountDir = QString(qgetenv("APPDIR"));;
        LogHandler::Debug("AppImage mount point "+m_appimageMountDir);
    }
    else
    {
        _applicationDirPath = QCoreApplication::applicationDirPath();
    }
    LogHandler::Debug("Application path: "+_applicationDirPath);
    _appdataLocation = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(_appdataLocation.isEmpty())
        _appdataLocation = _applicationDirPath;
    QDir dir(_appdataLocation);
    if (!dir.exists())
        dir.mkpath(_appdataLocation);
    if(!settings)
    {
        if(QFile::exists(_applicationDirPath + "/settings.json"))
        {
            m_isPortable = true;
            LogHandler::Debug("Found local json. Loading settings from it: "+_applicationDirPath + "/settings.json");
            settings = new QSettings(_applicationDirPath + "/settings.json", JSONSettingsFormatter::JsonFormat, parent);
        }
        else if(QFile::exists(_applicationDirPath + "/settings.ini"))
        {
            m_isPortable = true;
            LogHandler::Debug("Found local ini. Loading settings from it: "+_applicationDirPath + "/settings.ini");
            settings = new QSettings(_applicationDirPath + "/settings.ini", QSettings::Format::IniFormat, parent);
        }
        else
        {
            LogHandler::Debug("Local file not found. Loading settings native location");
            settings = new QSettings(ORGANIZATION_NAME, APPLICATION_NAME, parent);
        }
    }
    if(!mediaLibrarySettings)
    {
        mediaLibrarySettings = new MediaLibrarySettings(parent);
        connect(mediaLibrarySettings, &MediaLibrarySettings::settingsChangedEvent, settings, &SettingsHandler::settingsChangedEvent);
    }
    m_initialized = true;
}

void SettingsHandler::Load(QSettings* settingsToLoadFrom)
{
    QMutexLocker locker(&mutex);
    if(!m_initialized)
    {
        LogHandler::Error("Settings Load called without initialization! Call init before load.");
        init();
    }
    if(!settingsToLoadFrom)
    {
        settingsToLoadFrom = settings;
    }
    int settingsVersionMajor = settingsToLoadFrom->value("versionMajor").toInt();
    int settingsVersionMinor = settingsToLoadFrom->value("versionMinor").toInt();
    int settingsVersionRevision = settingsToLoadFrom->value("versionRevision").toInt();
    QString settingsVersionPhase = settingsToLoadFrom->value("versionPhase", "").toString();
    m_firstLoad = versionEqual(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 0, 0, "");
    if(m_firstLoad)
    {
        // Check migration to new versioning scheme introduced in 0.6.1
        Migration::MigrateTo61(settingsToLoadFrom, settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase);
        m_firstLoad = versionEqual(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 0, 0, "");
    }
    if(!m_firstLoad)
    {
        bool settingsExported = false;
        //if(settingsVersion < 0.592f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 92, "b"))
        {
            // versionString is required by QuickExport executed below.
            // Go ahead and set this so backups can occur if needed
            Migration::MigrateTo592(settingsToLoadFrom);
        }
        // The legacy "version" float was the pre-0.6.1 versioning scheme. Version
        // comparisons now use versionMajor/Minor/Revision/Phase, but the float was
        // never removed during migration, so it lingers in old settings files and
        // disagrees with the new fields (e.g. float 0.6 alongside 0.6.8b). That
        // inconsistency made the startup version warnings re-fire across the
        // recursive Load() passes during migration. MigrateTo592 (above) was the
        // last consumer of the float, so it is safe to drop the orphaned key now
        // that the new fields are valid.
        if(settingsToLoadFrom->contains("version"))
        {
            settingsToLoadFrom->remove("version");
        }
        QString exportDirectory = settingsToLoadFrom->value(SettingKeys::settingsBackupDirectory, _applicationDirPath).toString();
        //if(settingsVersion < XTEVersionNum)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase))
        {
            // QFile file(settingsToLoadFrom->fileName());
            // QFileInfo fileInfo(settingsToLoadFrom->fileName());
            QString versionString = settingsToLoadFrom->value("versionString", "").toString();
            if(!settingsExported)
                settingsExported = ExportQuick(exportDirectory, settingsToLoadFrom->format(), settingsToLoadFrom);
            // Copying the file did not work on windows registry
            //settingsExported = file.copy(exportDirectory + QDir::separator() + getExportFileName(versionString) + "." + fileInfo.completeSuffix());
            XMessage xmessage = {tr("Application updated from ")+versionString+tr(" to version ")+ XTEVersion, XLogLevel::Information};
            addStartupMessage(xmessage, settingsToLoadFrom);
            LogHandler::Info(xmessage.message);
        }
        //if(settingsVersion < 0.4f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 0, "b"))
        {
            locker.unlock();
            // QFile file(settingsToLoadFrom->fileName());
            // QFileInfo fileInfo(settingsToLoadFrom->fileName());
            // QString versionString = settingsToLoadFrom->value("versionString", "").toString();
            if(!settingsExported)
                settingsExported = ExportQuick(exportDirectory, settingsToLoadFrom->format(), settingsToLoadFrom);
            // Copying the file did not work on windows registry
            // settingsExported = file.copy(exportDirectory + QDir::separator() + getExportFileName(versionString) + "." + fileInfo.completeSuffix());
            QString messageString = tr("Versions less than 0.4b is no longer supported migrating data. Things may go wrong.\nA backup will be created in ")+ _applicationDirPath + tr(" but this is not full proof. I am sorry if you lose data :( This was not an easy task.\nIf you wish to keep your settings from the old version, run v0.4b before this version.\nOtherwise, it may be better to reset settings to default before using.");
            XMessage message = {messageString, XLogLevel::Warning};
            addStartupMessage(message, settingsToLoadFrom);
            LogHandler::Warn(messageString);
            locker.relock();
        }
        //else if(settingsVersion > XTEVersionNum)
        else if(versionGreater(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase))
        {
            locker.unlock();
            // QFile file(settingsToLoadFrom->fileName());
            // QFileInfo fileInfo(settingsToLoadFrom->fileName());
            QString versionString = settingsToLoadFrom->value("versionString", "").toString();
            if(!settingsExported)
                settingsExported = ExportQuick(exportDirectory, settingsToLoadFrom->format(), settingsToLoadFrom);
            // Copying the file did not work on windows registry
            // settingsExported = file.copy(exportDirectory + QDir::separator() + getExportFileName(versionString) + "." + fileInfo.completeSuffix());
            QString messageString = tr("This version ")+ XTEVersion + tr(" is less than the last used version ")+versionString+tr(".\nThis can cause issues. A backup will be created in ")+ _applicationDirPath;
            XMessage message = {messageString, XLogLevel::Warning};
            addStartupMessage(message, settingsToLoadFrom);
            LogHandler::Warn(messageString);
            locker.relock();
        }
    }

    // if(XTEVersionNum > currentVersion)
    // {
    //     emit instance()->messageSendWait(
    //         "This appears to be an older version of XTP. If you continue you may overwrite settings of the newer version of XTP. Coninue?",
    //         XLogLevel::Warning,
    //         [currentVersion]() {

    //         });
    //     return; // TODO: how to get a response?
    // }

    TCodeChannelLookup::load(settingsToLoadFrom, m_firstLoad);

    if (m_firstLoad)
    {
        locker.unlock();
        SetMapDefaults();
        SetSystemTagDefaults();
        locker.relock();
    }

#if !defined(Q_OS_LINUX)
    bool useSystemMediaBackend = getSetting(SettingKeys::useSystemMediaBackend, settingsToLoadFrom).toBool();
#else
    bool useSystemMediaBackend = false;
#endif

    // Default (FFmpeg) backend; the per-OS branches below shadow it when the
    // system media backend is enabled (on Linux that branch is dead code -
    // useSystemMediaBackend is forced false - but the final log line still
    // references this variable, so it must stay).
    const char* backend = "ffmpeg";
    if(useSystemMediaBackend)
    {
        // https://doc.qt.io/qt-6/qtmultimedia-index.html#changing-backends
#if defined(Q_OS_WIN)
        const char* backend = "windows";
        LogHandler::Info("Load Settings: OS is Windows");
        putenv(const_cast<char *>("QT_MEDIA_BACKEND=windows"));
#elif defined(Q_OS_LINUX)
        // Gstreamer isnt included in the appimage/flatpak build
        // const char* backend = "gstreamer";
        // LogHandler::Info("Load Settings: OS is Linux");
        // setenv("QT_MEDIA_BACKEND", backend, 1);
#else // defined(Q_OS_MAC) MAC_OS, IOS or ANDROID
        LogHandler::Info("Load Settings: OS is Other");
        const char* backend = "darwin";
        setenv("QT_MEDIA_BACKEND", backend, 1);
#endif
        LogHandler::Info("Using media backend: "+QString(backend));
    }
    else
    {
        // FFmpeg backend (Qt default): report codec availability so
        // unsupported-codec situations (e.g. AV1) are visible in the log.
        LogHandler::Info("Using media backend: ffmpeg");

        const CodecProbeResult probe = MediaFormat::probeFFmpegCodecs();
        if(probe.ffmpegAvailable)
        {
            QStringList codecList;
            for (auto it = probe.codecs.constBegin(); it != probe.codecs.constEnd(); ++it)
                codecList << (it.value() ? it.key() : it.key() + "(NO)");
            LogHandler::Info("FFmpeg " + probe.ffmpegVersion + " from " + probe.libraryPath
                             + " - decoders: " + codecList.join(", "));
            if(!probe.codecs.value("AV1", false))
                LogHandler::Warn("AV1 decoding is not available in the FFmpeg backend. "
                                 "AV1 videos will play audio only. Enable 'Use the media backend of the OS' "
                                 "in Settings to decode AV1 with the system decoder instead.");
        }
        else
        {
            LogHandler::Warn("FFmpeg library not found - the FFmpeg media backend may not be available.");
        }

        // Control hardware-accelerated decoding. Qt's FFmpeg backend auto-selects
        // a GPU hwaccel (e.g. CUDA) and, when the GPU lacks support (common for
        // AV1), the decode fails hard instead of falling back to the software
        // decoder. Default is OFF so AV1 reliably uses the bundled dav1d decoder.
        // The env var is read once (statically cached) by the plugin, so a
        // restart is required for changes to take effect.
        const QString hwPref = normalizeHardwareDecodeValue(getSetting(SettingKeys::useHardwareDecoding, settingsToLoadFrom));
        if (hwPref == "disabled")
        {
            // Empty list -> no HW acceleration -> software decoders (dav1d for AV1).
            // qputenv/qunsetenv: portable (setenv/unsetenv are POSIX and not
            // declared by MinGW); qputenv(name, "") sets an empty value, same
            // as setenv(name, "", 1).
            qputenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "");
            LogHandler::Info("FFmpeg hardware decoding preference: disabled (software decoders)");
        }
        else if (hwPref == "auto")
        {
            // Unset -> Qt auto-detects available HW backends.
            qunsetenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES");
            LogHandler::Info("FFmpeg hardware decoding preference: auto (auto-detect GPU backends)");
        }
        else
        {
            // Force a specific backend (comma-separated list of device names).
            qputenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES", hwPref.toUtf8());
            LogHandler::Info("FFmpeg hardware decoding preference: forced backend '" + hwPref + "'");
        }

        // Report the TRUE hardware-decode state. The preference alone is
        // misleading: a checked box on a GPU without AV1 HW still ends up in
        // software. So also show the backends FFmpeg is compiled with and the
        // effective mode for AV1.
        if(probe.hwAccel.isEmpty())
        {
            LogHandler::Info("FFmpeg HW backends compiled in: none (all video decodes in software)");
        }
        else
        {
            QStringList parts;
            bool av1Hw = false;
            for (const HwAccelBackend& b : probe.hwAccel)
            {
                if (b.av1) av1Hw = true;
                parts << QString("%1[AV1:%2 H264:%3 HEVC:%4]")
                    .arg(b.name, b.av1 ? "y" : "n", b.h264 ? "y" : "n", b.hevc ? "y" : "n");
            }
            LogHandler::Info("FFmpeg HW backends compiled in: " + parts.join(", "));
            if (hwPref == "disabled")
                LogHandler::Info("AV1 decode: software (dav1d) - hardware decoding disabled by preference");
            else if (hwPref == "auto")
            {
                if (av1Hw)
                    LogHandler::Info("AV1 decode: hardware (auto-detect) - backend depends on the GPU; "
                                     "if the GPU lacks AV1 support the decode will fail (no software fallback)");
                else
                    LogHandler::Info("AV1 decode: software (dav1d) - no compiled-in backend supports AV1 HW");
            }
            else
                LogHandler::Info("AV1 decode: forced backend '" + hwPref + "' (falls back to software if the GPU/codec lacks support)");
        }
    }
    // Unsure about this...
    //setenv("QT_ENABLE_EXPERIMENTAL_CODECS", "1", 1);
    mediaLibrarySettings->Load(settingsToLoadFrom);


    //if(settingsVersion < 0.593f)
    if(!m_firstLoad && versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 93, "b"))
    {
        Migration::RenameChannelDamperToSpeed(settingsToLoadFrom);
    }
    QJsonObject availableChannelJson = settingsToLoadFrom->value("availableChannels").toJsonObject();
    _funscriptLoaded.clear();
    foreach(auto profile, availableChannelJson.keys())
    {
        TCodeChannelLookup::setupChannelsProfile(profile, QMap<QString, ChannelModel33>());
        foreach(auto tcodeChannelName, availableChannelJson.value(profile).toObject().keys())
        {
            TCodeChannelLookup::addChannel(tcodeChannelName, ChannelModel33::fromVariant(availableChannelJson.value(profile).toObject().value(tcodeChannelName)), profile);
            _funscriptLoaded.insert(tcodeChannelName, false);
        }
    }

    _selectedThumbsDir = settingsToLoadFrom->value("selectedThumbsDir").toString();
    _useMediaDirForThumbs = settingsToLoadFrom->value("useMediaDirForThumbs").toBool();
    _hideWelcomeScreen = settingsToLoadFrom->value("hideWelcomeScreen").toBool();
    _selectedOutputConnection = settingsToLoadFrom->value("selectedDevice").toInt();
    _selectedNetworkDeviceType = (NetworkProtocol)settingsToLoadFrom->value("selectedNetworkDeviceType").toInt();
    playerVolume = settingsToLoadFrom->value("playerVolume").toInt();
    serialPort = settingsToLoadFrom->value("serialPort").toString();
    serverAddress = settingsToLoadFrom->value("serverAddress", "tcode.local").toString();
    serverPort = settingsToLoadFrom->value("serverPort", "8000").toString();
    deoAddress = settingsToLoadFrom->value("deoAddress", "127.0.0.1").toString();
    deoPort = settingsToLoadFrom->value("deoPort", "23554").toString();
    deoEnabled = settingsToLoadFrom->value("deoEnabled").toBool();

    whirligigAddress = settingsToLoadFrom->value("whirligigAddress", "127.0.0.1").toString();
    whirligigPort = settingsToLoadFrom->value("whirligigPort", "2000").toString();
    whirligigEnabled = settingsToLoadFrom->value("whirligigEnabled").toBool();

    _xtpWebSyncEnabled = settingsToLoadFrom->value("xtpWebSyncEnabled").toBool();

    libraryView = settingsToLoadFrom->value("libraryView").toInt();
    _librarySortMode = settingsToLoadFrom->value("selectedLibrarySortMode").toInt();
    thumbSize = settingsToLoadFrom->value("thumbSize", 150).toInt();
    thumbSizeList = settingsToLoadFrom->value("thumbSizeList", 50).toInt();
    deoDnlaFunscriptLookup = settingsToLoadFrom->value("deoDnlaFunscriptLookup").toHash();

    _gamePadEnabled = settingsToLoadFrom->value("gamePadEnabled").toBool();
    _multiplierEnabled = settingsToLoadFrom->value("multiplierEnabled").toBool();
    _liveMultiplierEnabled = _multiplierEnabled;

    QVariantMap gamepadButtonMap = settingsToLoadFrom->value("gamepadButtonMap").toMap();
    _gamepadButtonMap.clear();
    foreach(auto button, gamepadButtonMap.keys())
    {
        _gamepadButtonMap.insert(button, gamepadButtonMap[button].toStringList());
    }
    QVariantMap keyboardKeyMap = settingsToLoadFrom->value("keyboardKeyMap").toMap();
    _keyboardKeyMap.clear();
    foreach(auto key, keyboardKeyMap.keys())
    {
        _keyboardKeyMap.insert(key, keyboardKeyMap[key].toStringList());
    }
    QVariantMap tcodeCommandMap = settingsToLoadFrom->value("tcodeCommandMap").toMap();
    m_tcodeCommandMap.clear();
    foreach(auto key, tcodeCommandMap.keys())
    {
        m_tcodeCommandMap.insert(key, tcodeCommandMap[key].toStringList());
    }

    // QVariantList tcodeCommands = settingsToLoadFrom->value("tcodeCommands").toList();
    // m_tcodeCommands.clear();
    // foreach(auto value, tcodeCommands)
    // {
    //     auto command = TCodeCommand::fromVariant(value);
    //     m_tcodeCommands.insert(command.id, command);
    // }

    _gamepadSpeed = settingsToLoadFrom->value("gamepadSpeed", 1000).toInt();
    _gamepadSpeed = _gamepadSpeed == 0 ? 1000 : _gamepadSpeed;
    _liveGamepadSpeed = _gamepadSpeed;

    _gamepadSpeedStep = settingsToLoadFrom->value("gamepadSpeedStep", 500).toInt();
    _xRangeStep = settingsToLoadFrom->value("xRangeStep", 50).toInt();
    disableSpeechToText = settingsToLoadFrom->value("disableSpeechToText").toBool();
    _disableVRScriptSelect = settingsToLoadFrom->value("disableVRScriptSelect", true).toBool();
    _disableNoScriptFound = settingsToLoadFrom->value("disableNoScriptFound").toBool();

    _skipToMoneyShotPlaysFunscript = settingsToLoadFrom->value("skipToMoneyShotPlaysFunscript").toBool();
    _skipToMoneyShotFunscript = settingsToLoadFrom->value("skipToMoneyShotFunscript").toString();
    _skipToMoneyShotSkipsVideo = settingsToLoadFrom->value("skipToMoneyShotSkipsVideo").toBool();
    _skipToMoneyShotStandAloneLoop = settingsToLoadFrom->value("skipToMoneyShotStandAloneLoop").toBool();

    _hideStandAloneFunscriptsInLibrary = settingsToLoadFrom->value("hideStandAloneFunscriptsInLibrary").toBool();
    _showVRInLibraryView = settingsToLoadFrom->value("showVRInLibraryView").toBool();
    _skipPlayingSTandAloneFunscriptsInLibrary = settingsToLoadFrom->value("skipPlayingSTandAloneFunscriptsInLibrary").toBool();

    _enableHttpServer = settingsToLoadFrom->value("enableHttpServer").toBool();
    _httpServerRoot = settingsToLoadFrom->value("httpServerRoot").toString();
    if(_httpServerRoot.isEmpty() || !QDir(_httpServerRoot).exists())
    {
        setHttpServerRootDefault();
    }
    _httpPort = settingsToLoadFrom->value("httpPort", 80).toInt();
    _webSocketPort = settingsToLoadFrom->value("webSocketPort").toInt();
    _httpThumbQuality = settingsToLoadFrom->value("httpThumbQuality", -1).toInt();

    _funscriptOffsetStep = settingsToLoadFrom->value("funscriptOffsetStep", 100).toInt();
    _funscriptModifierStep = settingsToLoadFrom->value("funscriptModifierStep", 5).toInt();

    _channelPulseAmount = settingsToLoadFrom->value("channelPulseAmount").toInt();
    _channelPulseEnabled = settingsToLoadFrom->value("channelPulseEnabled").toBool();
    _channelPulseFrequency = settingsToLoadFrom->value("channelPulseFrequency").toInt();

    QList<QVariant> decoderPriorityvarient = settingsToLoadFrom->value("decoderPriority").toList();
    decoderPriority.clear();
    foreach(auto varient, decoderPriorityvarient)
    {
        decoderPriority.append(DecoderModel::fromVariant(varient));
    }

    _selectedVideoRenderer = (XVideoRenderer)settingsToLoadFrom->value("selectedVideoRenderer").toInt();


    QVariantMap playlists = settingsToLoadFrom->value("playlists").toMap();
    _playlists.clear();
    foreach(auto playlist, playlists.keys())
    {
        QVariant variant = QVariant::fromValue(playlists.value(playlist));
        if (!variant.canConvert<QVariantList>())
            continue;

        QSequentialIterable playlistArray = variant.value<QSequentialIterable>();

        QList<LibraryListItem27> items;
        int idTracker = 1;
        foreach(const QVariant& item, playlistArray)
        {
            if(!item.isValid())
                continue;
            auto itemTyped = LibraryListItem27::fromVariant(item);
            itemTyped.ID = QString::number(idTracker);
            items.append(itemTyped);
            idTracker++;
        }
        _playlists.insert(playlist, items);
    }

    _hashedPass = settingsToLoadFrom->value("userData").toString();
    _hashedWebPass = settingsToLoadFrom->value("userWebData").toString();

    QList<QVariant> customTCodeCommandsVariant = settingsToLoadFrom->value("customTCodeCommands").toList();
    m_customTCodeCommands.clear();
    foreach(auto varient, customTCodeCommandsVariant)
    {
        m_customTCodeCommands.append(TCodeCommand::fromJson(varient.toJsonObject()));
    }
    foreach(auto command, m_customTCodeCommands)
    {
        MediaActions::AddOtherAction(command.command, "TCode command: " + command.name, ActionType::TCODE);
    }


    QStringList tags = settingsToLoadFrom->value("tags").toStringList();
    foreach (auto tag, tags) {
        m_xTags.appendTag(tag);
    }
    QStringList smartTags = settingsToLoadFrom->value("smartTags").toStringList();
    foreach (auto tag, smartTags) {
        m_xTags.appendSmartTag(tag);
    }

    // m_scheduleLibraryLoadEnabled = settingsToLoadFrom->value(SettingKeys::scheduleLibraryLoadEnabled, false).toBool();
    // m_scheduleLibraryLoadTime = settingsToLoadFrom->value(SettingKeys::scheduleLibraryLoadTime, QTime(2,0)).toTime();
    // m_scheduleLibraryLoadFullProcess = settingsToLoadFrom->value(SettingKeys::scheduleLibraryLoadFullProcess, true).toBool();

    _libraryListItemMetaDatas.clear();
    QVariantHash libraryListItemMetaDatas = settingsToLoadFrom->value("libraryListItemMetaDatas").toHash();
    foreach(auto key, libraryListItemMetaDatas.keys())
    {
        _libraryListItemMetaDatas.insert(key, LibraryListItemMetaData258::fromVariant(libraryListItemMetaDatas[key]));
    }

    if(!m_firstLoad)
    {
        bool migrated = false;
        // if(settingsVersion < 0.41f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 10, "b"))
        {
            locker.unlock();
            auto library = settingsToLoadFrom->value("selectedLibrary").toString();
            mediaLibrarySettings->add(LibraryType::MAIN, library);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.414f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 14, "b"))
        {
            locker.unlock();
            Migration::MigrateTo42(settingsToLoadFrom);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.426f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 26, "b"))
        {
            locker.unlock();
            _hashedPass = nullptr;
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.451f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 51, "b"))
        {
            locker.unlock();
            SetTCodeCommandMapDefaults();
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.454f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 54, "b"))
        {
            locker.unlock();
            SetSystemTagDefaults();
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.459f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 59, "b"))
        {
            locker.unlock();
            Migration::MigrateTo46(settingsToLoadFrom, _libraryListItemMetaDatas);
            setForceMetaDataFullProcess(true);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.465f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 65, "b"))
        {
            locker.unlock();
            m_xTags.appendTag(XTags::ALTSCRIPT);
            setForceMetaDataFullProcess(true);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.469f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 69, "b"))
        {
            locker.unlock();
            bool disableHeartBeat = settingsToLoadFrom->value("disableHeartBeat", false).toBool();
            setDisableHeartBeat(disableHeartBeat);
            bool disableTCodeValidation = settingsToLoadFrom->value("disableSerialTCodeValidation").toBool();
            setDisableTCodeValidation(disableTCodeValidation);
            Save();// No need to load as these are under the new settings system.
            locker.relock();
            migrated = true;
        }
        //if(settingsVersion < 0.47f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 70, "b"))
        {
            locker.unlock();
            setForceMetaDataFullProcess(true);
            Save();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.471f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 4, 71, "b"))
        {
            locker.unlock();
            qint64 httpChunkSize = settingsToLoadFrom->value("httpChunkSize", 26214400).toLongLong();
            setHTTPChunkSize(httpChunkSize);
            settingsToLoadFrom->remove("httpChunkSize");
            Save();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.53f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 30, "b"))
        {
            locker.unlock();
            Migration::MigrateTo52(settingsToLoadFrom);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.54f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 40, "b"))
        {
            locker.unlock();
            setForceMetaDataFullProcess(true);
            m_xTags.appendTag(XTags::SFMA);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.56f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 60, "b"))
        {
            locker.unlock();
            mediaLibrarySettings->clear(LibraryType::FUNSCRIPT);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.57f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 70, "b"))
        {
            locker.unlock();
            setForceMetaDataFullProcess(true);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.59f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 90, "b"))
        {
            locker.unlock();
            int offSet = settingsToLoadFrom->value("offSet").toInt();
            settingsToLoadFrom->remove("offSet");
            setGlobalOffSet(offSet);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.591f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 91, "b"))
        {
            locker.unlock();
            float viewedThreshold = settingsToLoadFrom->value("viewedThreshold", 0.9f).toFloat();
            settingsToLoadFrom->remove("viewedThreshold");
            setViewedThreshold(viewedThreshold * 100);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.592f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 92, "b"))
        {
            locker.unlock();
            // Add new versionString into settings. This will happen in save if the current version is greater thanthe settings version.
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.595f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 5, 95, "b"))
        {
            locker.unlock();
            Migration::MigrateTo595(settingsToLoadFrom, m_customTCodeCommands);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 6, 2, "b"))
        {
            locker.unlock();
            Migration::MigrateTo62(settingsToLoadFrom);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 6, 3, "b"))
        {
            locker.unlock();
            Migration::MigrateTo63(settingsToLoadFrom, m_xTags);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 6, 10, "b"))
        {
            locker.unlock();
            Migration::MigrateTo610(settingsToLoadFrom);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        //if(settingsVersion < 0.611f)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase, 0, 6, 11, "b"))
        {
            locker.unlock();
            // Script metadata (version, inverted, funscript metadata) is now parsed
            // into the ScriptInfo objects, so force a full metadata process to fill it.
            setForceMetaDataFullProcess(true);
            Save();
            Load();
            migrated = true;
            locker.relock();
        }
        if(!migrated && versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase))
        {
            locker.unlock();
            Save();
            Load();
            locker.relock();
        }

    }
    settingsChangedEvent(false);
}

void SettingsHandler::Save(QSettings* settingsToSaveTo)
{
    QMutexLocker locker(&mutex);
    if (_saveOnExit)
    {
        LogHandler::Debug("Saving XTE settings");
        if(!settingsToSaveTo)
            settingsToSaveTo = settings;

        int settingsVersionMajor = settingsToSaveTo->value("versionMajor").toInt();
        int settingsVersionMinor = settingsToSaveTo->value("versionMinor").toInt();
        int settingsVersionRevision = settingsToSaveTo->value("versionRevision").toInt();
        QString settingsVersionPhase = settingsToSaveTo->value("versionPhase", "").toString();

        // if(XTEVersionNum > settingsVersion)
        if(versionLess(settingsVersionMajor, settingsVersionMinor, settingsVersionRevision, settingsVersionPhase))
        {
            settingsToSaveTo->setValue("versionMajor", XTEVersionMajor);
            settingsToSaveTo->setValue("versionMinor", XTEVersionMinor);
            settingsToSaveTo->setValue("versionRevision", XTEVersionRevision);
            settingsToSaveTo->setValue("versionPhase", XTEVersionPhase);
            settingsToSaveTo->setValue("versionString", VERSION_STRING);
        }

        mediaLibrarySettings->Save(settingsToSaveTo);

        //TODO: move to TCodeChannelLookup
        settingsToSaveTo->setValue("selectedTCodeVersion", ((int)TCodeChannelLookup::getSelectedTCodeVersion()));
        settingsToSaveTo->setValue("selectedChannelProfile", TCodeChannelLookup::getSelectedChannelProfile());

        settingsToSaveTo->setValue("playerVolume", playerVolume);

        settingsToSaveTo->setValue("hideWelcomeScreen", ((int)_hideWelcomeScreen));
        settingsToSaveTo->setValue("selectedThumbsDir", _selectedThumbsDir);
        settingsToSaveTo->setValue("useMediaDirForThumbs", _useMediaDirForThumbs);
        settingsToSaveTo->setValue("selectedDevice", _selectedOutputConnection);
        settingsToSaveTo->setValue("selectedNetworkDeviceType", (int)_selectedNetworkDeviceType);
        settingsToSaveTo->setValue("serialPort", serialPort);
        settingsToSaveTo->setValue("serverAddress", serverAddress);
        settingsToSaveTo->setValue("serverPort", serverPort);
        settingsToSaveTo->setValue("deoAddress", deoAddress);
        settingsToSaveTo->setValue("deoPort", deoPort);
        settingsToSaveTo->setValue("deoEnabled", deoEnabled);
        settingsToSaveTo->setValue("whirligigAddress", whirligigAddress);
        settingsToSaveTo->setValue("whirligigPort", whirligigPort);
        settingsToSaveTo->setValue("whirligigEnabled", whirligigEnabled);
        settingsToSaveTo->setValue("xtpWebSyncEnabled", _xtpWebSyncEnabled);


        settingsToSaveTo->setValue("libraryView", libraryView);
        settingsToSaveTo->setValue("selectedLibrarySortMode", _librarySortMode);

        settingsToSaveTo->setValue("thumbSize", thumbSize);
        settingsToSaveTo->setValue("thumbSizeList", thumbSizeList);

        settingsToSaveTo->setValue("deoDnlaFunscriptLookup", deoDnlaFunscriptLookup);

        settingsToSaveTo->setValue("gamePadEnabled", _gamePadEnabled);
        settingsToSaveTo->setValue("multiplierEnabled", _multiplierEnabled);

        QList<QVariant> decoderVarient;
        foreach(auto decoder, decoderPriority)
        {
            decoderVarient.append(DecoderModel::toVariant(decoder));
        }
        settingsToSaveTo->setValue("decoderPriority", decoderVarient);

        settingsToSaveTo->setValue("selectedVideoRenderer", (int)_selectedVideoRenderer);

        SaveChannelMap(settingsToSaveTo);

        QVariantMap gamepadMap;
        foreach(auto button, _gamepadButtonMap.keys())
        {
            gamepadMap.insert(button, QVariant::fromValue(_gamepadButtonMap[button]));
        }
        settingsToSaveTo->setValue("gamepadButtonMap", gamepadMap);

        QVariantMap keyboardKeyMap;
        foreach(auto key, _keyboardKeyMap.keys())
        {
            keyboardKeyMap.insert(key, QVariant::fromValue(_keyboardKeyMap[key]));
        }
        settingsToSaveTo->setValue("keyboardKeyMap", keyboardKeyMap);

        // QVariantList tcodeCommands;
        // foreach (auto value, m_tcodeCommands) {
        //     tcodeCommands.append(TCodeCommand::toVariant(value));
        // }
        settings->remove("tcodeCommands");

        SaveTCodeCommandMap(settingsToSaveTo);
        //SaveTCodeCommands(settingsToSaveTo);

        settingsToSaveTo->setValue("gamepadSpeed", _gamepadSpeed);
        settingsToSaveTo->setValue("gamepadSpeedStep", _gamepadSpeedStep);
        settingsToSaveTo->setValue("xRangeStep", _xRangeStep);
        ;

        settingsToSaveTo->setValue("disableSpeechToText", disableSpeechToText);
        settingsToSaveTo->setValue("disableVRScriptSelect", _disableVRScriptSelect);
        settingsToSaveTo->setValue("disableNoScriptFound", _disableNoScriptFound);

        savePlaylists(settingsToSaveTo);

        settingsToSaveTo->setValue("userData", _hashedPass);
        settingsToSaveTo->setValue("userWebData", _hashedWebPass);

        storeMediaMetaDatas(settingsToSaveTo);

        settingsToSaveTo->setValue("skipToMoneyShotPlaysFunscript", _skipToMoneyShotPlaysFunscript);
        settingsToSaveTo->setValue("skipToMoneyShotFunscript", _skipToMoneyShotFunscript);
        settingsToSaveTo->setValue("skipToMoneyShotSkipsVideo", _skipToMoneyShotSkipsVideo);
        settingsToSaveTo->setValue("skipToMoneyShotStandAloneLoop", _skipToMoneyShotStandAloneLoop);

        settingsToSaveTo->setValue("hideStandAloneFunscriptsInLibrary", _hideStandAloneFunscriptsInLibrary);
        settingsToSaveTo->setValue("showVRInLibraryView", _showVRInLibraryView);
        settingsToSaveTo->setValue("skipPlayingSTandAloneFunscriptsInLibrary", _skipPlayingSTandAloneFunscriptsInLibrary);

        settingsToSaveTo->setValue("enableHttpServer", _enableHttpServer);
        // Only persist an explicitly-set custom root. The resolved default
        // is recomputed at load, so persisting it would pin this app
        // context's path (e.g. an old build tree) into settings that
        // outlive the context it was computed in.
        if(_httpServerRoot == computeHttpServerRootDefault())
            settingsToSaveTo->remove("httpServerRoot");
        else
            settingsToSaveTo->setValue("httpServerRoot", _httpServerRoot);
        settingsToSaveTo->setValue("httpPort", _httpPort);
        settingsToSaveTo->setValue("webSocketPort", _webSocketPort);
        settingsToSaveTo->setValue("httpThumbQuality", _httpThumbQuality);

        settingsToSaveTo->setValue("funscriptModifierStep", _funscriptModifierStep);
        settingsToSaveTo->setValue("funscriptOffsetStep", _funscriptOffsetStep);

        settingsToSaveTo->setValue("channelPulseAmount", _channelPulseAmount);
        settingsToSaveTo->setValue("channelPulseEnabled", _channelPulseEnabled);
        settingsToSaveTo->setValue("channelPulseFrequency", _channelPulseFrequency);

        QList<QVariant> tcodeCommandVariant;
        foreach(auto command, m_customTCodeCommands)
        {
            tcodeCommandVariant.append(command.toVariant());
        }
        settingsToSaveTo->setValue("customTCodeCommands", tcodeCommandVariant);

        // settingsToSaveTo->setValue(SettingKeys::scheduleLibraryLoadEnabled, m_scheduleLibraryLoadEnabled);
        // settingsToSaveTo->setValue(SettingKeys::scheduleLibraryLoadTime, m_scheduleLibraryLoadTime);
        // settingsToSaveTo->setValue(SettingKeys::scheduleLibraryLoadFullProcess, m_scheduleLibraryLoadFullProcess);

        QVariantList tagsList;
        foreach(auto tag, m_xTags.getUserTags())
        {
            tagsList.append(tag);
        }
        settingsToSaveTo->setValue("tags", tagsList);

        QVariantList smartTagsList;
        foreach(auto tag, m_xTags.getUserSmartags())
        {
            smartTagsList.append(tag);
        }
        settingsToSaveTo->setValue("smartTags", smartTagsList);

        Sync(settingsToSaveTo);

        settingsChangedEvent(false);
        LogHandler::Debug("Save complete");
    }

}

void SettingsHandler::Sync(QSettings* settingsToSaveTo)
{
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    m_syncFuture = QtConcurrent::run([settingsToSaveTo]() {
        QMutexLocker locker(&mutex);
        settingsToSaveTo->sync();
        LogHandler::Debug("Settings sync complete");
    });
}

void SettingsHandler::setSaveOnExit(bool enabled)
{
    _saveOnExit = enabled;
}

bool SettingsHandler::getFirstLoad()
{
    return m_firstLoad;
}

void SettingsHandler::setMoneyShot(LibraryListItem27& libraryListItem, qint64 currentPosition, bool userSet)
{
    if(!userSet && libraryListItem.metadata.moneyShotMillis > 0)
        return;
    libraryListItem.metadata.moneyShotMillis = currentPosition;
    SettingsHandler::updateLibraryListItemMetaData(libraryListItem);
}
void SettingsHandler::addBookmark(LibraryListItem27& libraryListItem, QString name, qint64 currentPosition)
{
    libraryListItem.metadata.bookmarks.append({name, currentPosition});
    SettingsHandler::updateLibraryListItemMetaData(libraryListItem);
}

void SettingsHandler::systemReady()
{
    QList<XMessage> startupMessages;
    QJsonArray startupMessagesObj = settings->value("startupMessages").toJsonArray();
    foreach (auto obj, startupMessagesObj)
    {
        startupMessages.append(XMessage::fromJson(obj.toObject()));
    }
    if (!startupMessages.isEmpty())
    {
        QStringList mesages;
        for (const XMessage& message : startupMessages)
        {
            mesages.append(message.message);
        }
        // TODO multiple messages arent supported at once in WebUI.
        emit instance()->messageSend(mesages.join("\n"), XLogLevel::Information);
        // Clear messages so the item doesnt show again.
        settings->setValue("startupMessages", QJsonArray());
        settings->sync();
    }
}

void SettingsHandler::addStartupMessage(XMessage message, QSettings* settingsToSaveTo)
{
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    QJsonArray startupMessagesObj = settingsToSaveTo->value("startupMessages").toJsonArray();
    // Load() is invoked recursively during migration (each step does Save(); Load();),
    // so a version/migration warning can be re-evaluated and re-queued once per pass.
    // If the stored version fields are inconsistent this previously produced the same
    // warning many times over. Deduplicate by message text + level so each warning is
    // only shown once at startup.
    for(const QJsonValue& existing : startupMessagesObj)
    {
        const QJsonObject existingObj = existing.toObject();
        if(existingObj.value("message").toString() == message.message
           && existingObj.value("loglevel").toInt() == (int)message.loglevel)
        {
            return;
        }
    }
    startupMessagesObj.append(message.toJson());
    settingsToSaveTo->setValue("startupMessages", startupMessagesObj);
    //settingsToSaveTo->sync();
}

bool SettingsHandler::versionEqual(int major, int minor, int rev, QString phase)
{
    return versionEqual(major, minor, rev, phase, VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION, XTEVersionPhase);
}

bool SettingsHandler::versionGreater(int major, int minor, int rev, QString phase)
{
    return versionGreater(major, minor, rev, phase, VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION, XTEVersionPhase);
}

bool SettingsHandler::versionLess(int major, int minor, int rev, QString phase)
{
    return versionLess(major, minor, rev, phase, VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION, XTEVersionPhase);
}

bool SettingsHandler::versionEqual(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2)
{
    return major1 == major2 && minor1 == minor2 && rev1 == rev2 && phase1 == phase2;
}

// Phase rank for versions with equal major/minor/revision:
// a (alpha) < b (beta) < rc (release candidate) < empty (release).
// The phase only decides when the numeric parts are equal, so e.g. 0.7.0rc is
// never considered less than 0.4.0b just because the phases differ.
static int versionPhaseRank(const QString& phase)
{
    if(phase == QLatin1String("a"))
        return 0;
    if(phase == QLatin1String("b"))
        return 1;
    if(phase == QLatin1String("rc"))
        return 2;
    return 3;
}

bool SettingsHandler::versionGreater(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2)
{
    if(major1 != major2)
        return major1 > major2;
    if(minor1 != minor2)
        return minor1 > minor2;
    if(rev1 != rev2)
        return rev1 > rev2;
    // Numeric parts are equal, so the phase decides.
    return versionPhaseRank(phase1) > versionPhaseRank(phase2);
}

bool SettingsHandler::versionLess(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2)
{
    if(major1 != major2)
        return major1 < major2;
    if(minor1 != minor2)
        return minor1 < minor2;
    if(rev1 != rev2)
        return rev1 < rev2;
    // Numeric parts are equal, so the phase decides.
    return versionPhaseRank(phase1) < versionPhaseRank(phase2);
}

QVariant SettingsHandler::getSetting(const QString& settingName)
{
    return getSetting(settingName, settings);
}

QVariant SettingsHandler::getSetting(const QString &settingName, const QSettings* getFrom)
{
    const SettingMap settingMap = XSettingsMap::SettingsMap.value(settingName);
    return getFrom->value(getSettingPath(settingMap), settingMap.defaultValue);
}

// Normalizes the raw stored hardware-decode value to a preference string.
// Handles the legacy boolean (true -> "auto", false -> "disabled") as well as
// the new string values, so old settings files keep working.
static QString normalizeHardwareDecodeValue(const QVariant& v)
{
    if (v.type() == QMetaType::Bool)
        return v.toBool() ? QStringLiteral("auto") : QStringLiteral("disabled");
    const QString s = v.toString();
    if (s == QLatin1String("true"))
        return QStringLiteral("auto");
    if (s == QLatin1String("false") || s.isEmpty())
        return QStringLiteral("disabled");
    return s;
}

QString SettingsHandler::hardwareDecodePreference()
{
    return normalizeHardwareDecodeValue(getSetting(SettingKeys::useHardwareDecoding));
}

QStringList SettingsHandler::hardwareDecodeOptions()
{
    // C++11 magic static: thread-safe one-time initialization. Both the UI thread
    // (SettingsDialog) and the HTTP server thread (/settings) can call this at
    // startup; a manual "probed" flag would race and corrupt the heap.
    static const CodecProbeResult probe = MediaFormat::probeFFmpegCodecs();
    QStringList options;
    options << "disabled" << "auto";
    if (probe.ffmpegAvailable)
    {
        for (const HwAccelBackend& b : probe.hwAccel)
            if (!options.contains(b.name))
                options << b.name;
    }
    return options;
}

QString SettingsHandler::hardwareDecodeStatus(const QString& pref)
{
    // C++11 magic static: thread-safe one-time initialization (see
    // hardwareDecodeOptions). The preference is re-read each call so the status
    // reflects the current setting (it takes effect after a restart).
    static const CodecProbeResult probe = MediaFormat::probeFFmpegCodecs();

    if (!probe.ffmpegAvailable)
        return "FFmpeg backend not available";

    QStringList parts;
    bool av1Hw = false;
    for (const HwAccelBackend& b : probe.hwAccel)
    {
        if (b.av1) av1Hw = true;
        parts << QString("%1[AV1:%2 H264:%3 HEVC:%4]")
            .arg(b.name, b.av1 ? "y" : "n", b.h264 ? "y" : "n", b.hevc ? "y" : "n");
    }
    const QString backends = parts.isEmpty() ? "none" : parts.join(", ");
    if (pref == "disabled")
        return "Software decoding only · backends: " + backends;
    if (pref == "auto")
        return QString(av1Hw ? "Hardware decoding (auto; backend depends on GPU)"
                             : "Software decoding (auto; no AV1-capable backend)")
               + " · backends: " + backends;
    // A specific backend was requested.
    bool compiledIn = false;
    for (const HwAccelBackend& b : probe.hwAccel)
        if (b.name == pref) compiledIn = true;
    return (compiledIn ? "Hardware decoding (forced: " + pref + ")"
                       : "Requested backend '" + pref + "' is not compiled in; will fall back")
           + " · backends: " + backends;
}

void SettingsHandler::getSetting(const QString& settingName, QJsonObject& json)
{
    const SettingMap settingMap = XSettingsMap::SettingsMap.value(settingName);
    QMetaType::Type valueType = static_cast<QMetaType::Type>(settingMap.defaultValue.metaType().id());
    switch(valueType)
    {
        case QMetaType::QDate:
        {
            json[settingName] = getSetting(settingName).toDate().toString("yyyy-MM-dd");
            break;
        }
        case QMetaType::QTime:
        {
            json[settingName] = getSetting(settingName).toTime().toString("HH:mm");
            break;
        }
        case QMetaType::QDateTime:
        {
            json[settingName] = getSetting(settingName).toDateTime().toString("yyyy-MM-ddTHH:mm:ssZ");
            break;
        }
        case QMetaType::LongLong:
        case QMetaType::ULongLong:
        {
            json[settingName] = QString::number(getSetting(settingName).toLongLong());
            break;
        }
        // Follow through on primitives
        case QMetaType::QString:
        {
            json[settingName] = getSetting(settingName).toString();
            break;
        }
        case QMetaType::Bool:
        {
            json[settingName] = getSetting(settingName).toBool();
            break;
        }
        case QMetaType::Int:
        case QMetaType::UInt:
        {
            json[settingName] = getSetting(settingName).toInt();
            break;
        }
        case QMetaType::Double:
        {
            json[settingName] = getSetting(settingName).toDouble();
            break;
        }
        case QMetaType::Float:
        {
            json[settingName] = getSetting(settingName).toFloat();
            break;
        }
        case QMetaType::QVariantMap:
        {
            // TODO check this
            json[settingName] = getSetting(settingName).toJsonObject();
            break;
        }
        case QMetaType::QVariantList:
        {
            // TODO check this
            json[settingName] = getSetting(settingName).toJsonArray();
            break;
        }
        case QMetaType::QStringList:
        {
            // TODO check this
            json[settingName] = getSetting(settingName).toJsonArray();
            break;
        }
#if BUILD_QT5
        // XTE doesnt uses the following at this time.
        case QVariant::Char:
        case QVariant::ByteArray:
        case QVariant::BitArray:
        case QVariant::UserType:
        case QVariant::Url:
        case QVariant::Locale:
        case QVariant::Rect:
        case QVariant::RectF:
        case QVariant::Size:
        case QVariant::SizeF:
        case QVariant::Line:
        case QVariant::LineF:
        case QVariant::Point:
        case QVariant::PointF:
        case QVariant::RegExp:
        case QVariant::RegularExpression:
        case QVariant::Hash:
        case QVariant::EasingCurve:
        case QVariant::Uuid:
        case QVariant::ModelIndex:
        case QVariant::PersistentModelIndex:
        case QVariant::LastCoreType:
        case QVariant::Font:
        case QVariant::Pixmap:
        case QVariant::Brush:
        case QVariant::Color:
        case QVariant::Palette:
        case QVariant::Image:
        case QVariant::Polygon:
        case QVariant::Region:
        case QVariant::Bitmap:
        case QVariant::Cursor:
        case QVariant::KeySequence:
        case QVariant::Pen:
        case QVariant::TextLength:
        case QVariant::TextFormat:
        case QVariant::Matrix:
        case QVariant::Transform:
        case QVariant::Matrix4x4:
        case QVariant::Vector2D:
        case QVariant::Vector3D:
        case QVariant::Vector4D:
        case QVariant::Quaternion:
        case QVariant::PolygonF:
        case QVariant::Icon:
        case QVariant::LastGuiType:
        case QVariant::SizePolicy:
        case QVariant::LastType:
            break;
#endif
        default:
            break;
    }
}

QString SettingsHandler::getSettingPath(const SettingMap &setting)
{
    return setting.group + "/" + setting.key;
}

QString SettingsHandler::getSettingPath(const QString &settingName)
{
    const SettingMap settingMap = XSettingsMap::SettingsMap.value(settingName);
    return getSettingPath(settingMap);
}

void SettingsHandler::changeSetting(QString settingName, QVariant value)
{
    changeSetting(settingName, value, false);
}

void SettingsHandler::changeSetting(QString settingName, QVariant value, bool needsRestart)
{
    QMutexLocker locker(&mutex);
    QVariant currentValue = settings->value(getSettingPath(settingName));
    if(currentValue == value)
        return;

    LogHandler::Debug("Enter changeSetting debounce");
    m_changedSettings.insert(settingName, value);
    QTimer::singleShot(100, instance(), [needsRestart] () {
        QMutexLocker locker(&mutex);
        auto keys = m_changedSettings.keys();
        foreach(auto key, keys) {
            bool hasChanged = false;
            QString settingName = key;
            QVariant value = m_changedSettings.value(key);
            const SettingMap settingMap = XSettingsMap::SettingsMap.value(settingName);
            QMetaType::Type defaultValueType = static_cast<QMetaType::Type>(settingMap.defaultValue.userType());
            QMetaType::Type valueType = static_cast<QMetaType::Type>(value.userType());
            QString settingPath = getSettingPath(settingMap);
            switch(defaultValueType)
            {
                case QMetaType::QDate:
                {
                    QDate realValue;
                    if(valueType == QMetaType::QString)
                        realValue = QDate::fromString(value.toString());
                    else
                        realValue = value.toDate();
                    if(realValue.isValid()) {
                        settings->setValue(settingPath, realValue);
                        hasChanged = true;
                    }
                    break;
                }
                case QMetaType::QTime:
                {
                    QTime realValue;
                    if(valueType == QMetaType::QString)
                        realValue = QTime::fromString(value.toString());
                    else
                        realValue = value.toTime();
                    if(realValue.isValid()) {
                        settings->setValue(settingPath, realValue);
                        hasChanged = true;
                    }
                    break;
                }
                case QMetaType::QDateTime:
                {
                    QDateTime realValue;
                    if(valueType == QMetaType::QString)
                        realValue = QDateTime::fromString(value.toString());
                    else
                        realValue = value.toDateTime();
                    if(realValue.isValid()) {
                        settings->setValue(settingPath, realValue);
                        hasChanged = true;
                    }
                    break;
                }
                case QMetaType::LongLong:
                case QMetaType::ULongLong:
                {
                    qint64 realValue = 0;
                    if(valueType == QMetaType::QString)
                        realValue = value.toString().toLongLong();
                    else
                        realValue = value.toLongLong();
                    settings->setValue(settingPath, realValue);
                    hasChanged = true;
                    break;
                }
                // Follow through on primitives
                case QMetaType::QString:
                // {
                //     settings->setValue(settingPath, value.toString());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::Bool:
                // {
                //     settings->setValue(settingPath, value.toBool());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::Int:
                // {
                //     settings->setValue(settingPath, value.toInt());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::UInt:
                // {
                //     settings->setValue(settingPath, value.toUInt());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::Double:
                // {
                //     settings->setValue(settingPath, value.toDouble());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::QVariantMap:
                // {
                //     settings->setValue(settingPath, value.toMap());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::QVariantList:
                // {
                //     settings->setValue(settingPath, value.toList());
                //     hasChanged = true;
                //     break;
                // }
                case QMetaType::QStringList:
                // {
                //     settings->setValue(settingPath, value.toStringList());
                //     hasChanged = true;
                //     break;
                // }
                {
                    settings->setValue(settingPath, value);
                    hasChanged = true;
                    break;
                }
#if BUILD_QT5
                // XTE doesnt uses the following at this time.
                case QMetaType::Char:
                case QMetaType::ByteArray:
                case QMetaType::BitArray:
                case QMetaType::UserType:
                case QMetaType::Url:
                case QMetaType::Locale:
                case QMetaType::Rect:
                case QMetaType::RectF:
                case QMetaType::Size:
                case QMetaType::SizeF:
                case QMetaType::Line:
                case QMetaType::LineF:
                case QMetaType::Point:
                case QMetaType::PointF:
                case QMetaType::RegExp:
                case QMetaType::RegularExpression:
                case QMetaType::Hash:
                case QMetaType::EasingCurve:
                case QMetaType::Uuid:
                case QMetaType::ModelIndex:
                case QMetaType::PersistentModelIndex:
                case QMetaType::LastCoreType:
                case QMetaType::Font:
                case QMetaType::Pixmap:
                case QMetaType::Brush:
                case QMetaType::Color:
                case QMetaType::Palette:
                case QMetaType::Image:
                case QMetaType::Polygon:
                case QMetaType::Region:
                case QMetaType::Bitmap:
                case QMetaType::Cursor:
                case QMetaType::KeySequence:
                case QMetaType::Pen:
                case QMetaType::TextLength:
                case QMetaType::TextFormat:
                case QMetaType::Matrix:
                case QMetaType::Transform:
                case QMetaType::Matrix4x4:
                case QMetaType::Vector2D:
                case QMetaType::Vector3D:
                case QMetaType::Vector4D:
                case QMetaType::Quaternion:
                case QMetaType::PolygonF:
                case QMetaType::Icon:
                case QMetaType::LastGuiType:
                case QMetaType::SizePolicy:
                case QMetaType::LastType:
                    break;
#endif
                default:
                    break;
            }

            if(hasChanged)
            {
                LogHandler::Debug("Setting changed: "+key);
                emit instance()->settingChange(key, m_changedSettings[key]);
                settingsChangedEvent(true);
                if(needsRestart)
                    emit instance()->restartRequired(true);
            }
        }
        m_changedSettings.clear();
   });
}

QSettings* SettingsHandler::getSettings() {
    return settings;
}

void SettingsHandler::copy(const QSettings* from, QSettings* into)
{
    auto keys = from->allKeys();
    foreach (auto key, keys)
    {
        // if(key == "libraryListItemMetaDatas")
        // {
        //     QVariantHash hash = from->value(key).toHash();
        //     foreach(auto hashkey, hash.keys())
        //     {
        //         LibraryListItemMetaData258 item = LibraryListItemMetaData258::fromVariant(hash[hashkey]);
        //         LogHandler::Debug("key: "+hashkey);
        //     }

        // }
        into->setValue(key, from->value(key));
    }
}

void SettingsHandler::SaveLinkedFunscripts(QSettings* settingsToSaveTo)
{
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    settingsToSaveTo->setValue("deoDnlaFunscriptLookup", deoDnlaFunscriptLookup);
    Sync(settingsToSaveTo);
}

void SettingsHandler::Clear()
{
    QMutexLocker locker(&mutex);
    _saveOnExit = false;
    settings->clear();
    settings->sync();
    if(!m_isPortable) {
#if defined(Q_OS_WIN)
        QSettings("HKEY_CURRENT_USER\\SOFTWARE\\" ORGANIZATION_NAME, QSettings::NativeFormat).remove("");
#elif defined(Q_OS_LINUX) || defined(Q_OS_MAC)
        QFile::remove(settings->fileName());
#endif
    }
    settingsChangedEvent(true);
}

void SettingsHandler::Quit(bool restart)
{
    if(restart) {
        Restart();
        return;
    }
    QStringList arguments = qApp->arguments().mid(1);
    QCoreApplication::quit();
}

void SettingsHandler::Restart()
{
    // Flatpak + systemd: when running as a user service (flatpak/xtplayer.service
    // sets XTP_SYSTEMD=1), a startDetached() child would orphan itself from
    // systemd's process tracking (the unit would show "exited" while the child
    // keeps running unmanaged). Exit instead: the unit's Restart=always
    // respawns us, keeping the service state consistent.
    if(qgetenv("XTP_SYSTEMD") == "1")
    {
        LogHandler::Debug("Restart requested under systemd - exiting for service respawn");
        QCoreApplication::quit();
        return;
    }

#if defined(Q_OS_WIN) || defined(Q_OS_MAC)
    // emit instance()->messageSend("Restarting: "+QCoreApplication::applicationFilePath(), XLogLevel::Information);
    QStringList arguments = qApp->arguments().mid(1);
    QCoreApplication::quit();
    QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments);
#elif defined(Q_OS_LINUX)
    //QString appPath = QProcessEnvironment::systemEnvironment().value(QStringLiteral("APPIMAGE"));
    QString appPath = QString(qgetenv("APPIMAGE"));
    if(appPath.isEmpty())
    {
        //emit instance()->messageSend("AppPath is empty: "+appPath, XLogLevel::Information);
        appPath = qApp->arguments().first();
    }
    //emit instance()->messageSend("Restarting: "+appPath, XLogLevel::Information);
    QStringList arguments = qApp->arguments().mid(1);
    QCoreApplication::quit();
    QProcess::startDetached(appPath, arguments);
#endif
}

bool SettingsHandler::Import(QString file, QSettings::Format format)
{
    if(file.isEmpty())
    {
        LogHandler::Error(tr("Settings Import: Invalid file: empty file path"));
        emit instance()->messageSend(tr("Settings Import: Invalid file: empty file path"), XLogLevel::Critical);
        emit instance()->settingsImported(tr("Settings Import: Invalid file: empty file path"), file, false);
        return false;
    }
    if(!QFileInfo::exists(file))
    {
        LogHandler::Error(tr("Settings Import: Invalid file: does not exist."));
        emit instance()->messageSend(tr("Settings Import: Invalid file: does not exist."), XLogLevel::Critical);
        emit instance()->settingsImported(tr("Settings Import: Invalid file: does not exist."), file, false);
        return false;
    }
    // TODO validate contents format?
    // if(!file.endsWith(extension))
    // {
    //     LogHandler::Error("Invalid file: only "+extension+" files are valid: '"+ targetFile +"'");
    //     return false;
    // }
    QSettings settingsImport(file, format);
    if(settingsImport.status() != QSettings::Status::NoError)
    {
        LogHandler::Error(tr("Settings Import: Status error: ")+ QString::number(settingsImport.status()));
        emit instance()->messageSend(tr("Settings Import: Status error: ")+ QString::number(settingsImport.status()), XLogLevel::Critical);
        emit instance()->settingsImported(tr("Settings Import: Status error: ")+ QString::number(settingsImport.status()), file, false);
        return false;
    }
    // float settingsVersion = settingsImport->value("version").toFloat(-1.0f);
    // if(settingsVersion < 0 || settingsVersion < XTEVersionNum)
    // {
    //     LogHandler::Error("Settings Import: Cannot import: "+ QString::number(settingsImport.status()));
    //     emit instance()->messageSend("Settings Import: Status error: "+ QString::number(settingsImport.status()), XLogLevel::Critical);
    //     emit instance()->settingsImported("Settings Import: Status error: "+ QString::number(settingsImport.status()), file, false);
    //     return false;
    // }
    settings->clear();
    copy(&settingsImport, settings);
    settings->sync();
    // The import updates the settings store on disk, but the in-memory state
    // variables (playerVolume, selectedDevice, ...) are NOT refreshed. Without
    // this, the exit-time Save() would write those stale values back over the
    // freshly-imported ones and revert the import. Suppress the save-on-exit so
    // the imported values persist. Applies to both desktop and WebUI imports.
    setSaveOnExit(false);
    emit instance()->settingsImported("Settings Imported", file, true);
    return true;
}

bool SettingsHandler::ImportQuick(QString file, QSettings::Format format)
{
    QString settingsBackupDirectory = getSetting(SettingKeys::settingsBackupDirectory).toString();

    if(settingsBackupDirectory.isEmpty())
    {
        LogHandler::Error(tr("Settings Import: Invalid backup directory: empty file path"));
        emit instance()->messageSend(tr("Settings Import: Invalid backup directory: empty file path"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Import: Invalid backup directory: empty file path"), settingsBackupDirectory, false);
        return false;
    }
    if(!QFile::exists(settingsBackupDirectory))
    {
        LogHandler::Error(tr("Settings Import: Invalid backup directory: does not exist"));
        emit instance()->messageSend(tr("Settings Import: Invalid backup directory: does not exist"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Import: Invalid backup directory: does not exist"), settingsBackupDirectory, false);
        return false;
    }
    QString restorepath = settingsBackupDirectory + QDir::separator() + file;
    return Import(restorepath, format);
}

bool SettingsHandler::Export(QString file, QSettings::Format format, QSettings* settingsToExport)
{
    if(!settingsToExport)
    {
        settingsToExport = settings;
    }
    if(file.isEmpty())
    {
        LogHandler::Error(tr("Settings Export: Invalid path: empty file file path"));
        emit instance()->messageSend(tr("Settings Export: Invalid path: empty file file path"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Export: Invalid path: empty file file path"), file, false);
        return false;
    }
    // auto fileInfo = QFileInfo(file);
    QFile fileTest(file);
    QFile::OpenMode mode;
    mode.setFlag(QFile::OpenModeFlag::WriteOnly);
    if(!fileTest.open(mode)) {
        LogHandler::Error(tr("Settings Export: Invalid path: not writable"));
        emit instance()->messageSend(tr("Settings Export: Invalid path: not writable"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Export: Invalid path: not writable"), file, false);
        return false;
    }
    fileTest.close();
    // // auto dirFilter = fileInfo.absoluteDir();
    // // if(!dirFilter.filter().testFlag(QDir::Filter::Writable))
    // // {
    // //     LogHandler::Error("Settings Export: Invalid path: not writable");
    // //     emit instance()->messageSend("Settings Export: Invalid path: not writable", XLogLevel::Critical);
    // //     return false;
    // // }
    // if(fileInfo.isDir()) {
    //     if(!file.endsWith(QDir::separator()))
    //     {
    //         file += QDir::separator();
    //     }
    //     file += "settings_export-"+XTEVersion + (format == QSettings::Format::IniFormat ? ".ini" : ".json");
    // }
    QSettings settingsExport(file, format);
    settingsExport.clear();
    // Commenting out because saving before the settings is loded overwrites whats in the file with the uninitialized values.
    // This only happens when exporting at the start of loading to retain an older versions values..
    // Save(settingsToExport);
    copy(settingsToExport, &settingsExport);
    settingsExport.sync();
    if(!QFileInfo::exists(file))
    {
        LogHandler::Error(tr("Settings Export: Exported file does not exist"));
        emit instance()->messageSend(tr("Settings Export: Exported file does not exist"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Export: Exported file does not exist"), file, false);
        return false;
    }
    emit instance()->settingsExported("Settings Exported", file, true);
    return true;
}

bool SettingsHandler::ExportQuick(QString file, QSettings::Format format, QSettings* settingsToExport)
{
    QString settingsBackupDirectory = file;
    if(file.isEmpty())
    {
        settingsBackupDirectory = getSetting(SettingKeys::settingsBackupDirectory).toString();
    }

    if(!settingsToExport)
    {
        settingsToExport = settings;
    }

    if(settingsBackupDirectory.isEmpty())
    {
        LogHandler::Error(tr("Settings Export: Invalid path: empty file path"));
        emit instance()->messageSend(tr("Settings Export: Invalid path: empty file path"), XLogLevel::Critical);
        emit instance()->settingsExported(tr("Settings Export: Invalid path: empty file path"), settingsBackupDirectory, false);
        return false;
    }
    QDir dir(settingsBackupDirectory);
    if(!dir.exists())
    {
        if(!dir.mkdir(settingsBackupDirectory))
        {
            LogHandler::Error(tr("Settings ExportQuick: Exported dir does not exist and could not be created"));
            emit instance()->messageSend(tr("Settings ExportQuick: Exported dir does not exist and could not be created"), XLogLevel::Critical);
            emit instance()->settingsExported(tr("Does not exist and could not create dir"), settingsBackupDirectory, false);
            return false;
        }
    }

    QString settingsVersion = settingsToExport->value("versionString").toString();

    QString ext = format == JSONSettingsFormatter::JsonFormat ? ".json" : ".ini";
    QString backuppath = settingsBackupDirectory + QDir::separator() + getExportFileName(settingsVersion) + ext;
    if(!Export(backuppath, format, settingsToExport)) {
        return false;
    }
    return true;
}

QString SettingsHandler::getExportFileName(QString version)
{
    return getExportFileNamePrefix() + "_" + version + "_" + QDateTime::currentDateTime().toString("MM-dd-yyyy_hh-mm-ss-zzz");
}

QString SettingsHandler::getExportFileNamePrefix()
{
    return m_exportFileNamePrefix;
}

void SettingsHandler::settingsChangedEvent(bool dirty)
{
    _settingsChanged = dirty;
    emit instance()->settingsChanged(dirty);
}
bool SettingsHandler::getSettingsChanged()
{
    return _settingsChanged;
}

void SettingsHandler::PersistSelectSettings()
{
    if(_playlists.count() > 0)
        savePlaylists();

    if(deoDnlaFunscriptLookup.count() > 0)
        settings->setValue("deoDnlaFunscriptLookup", deoDnlaFunscriptLookup);

    storeMediaMetaDatas();

    Sync();
}
void SettingsHandler::Default()
{
    Clear();
    settingsChangedEvent(true);
}

void SettingsHandler::SetMapDefaults()
{
    TCodeChannelLookup::setAllProfileDefaults();
    SaveChannelMap();
    SetGamepadMapDefaults();
    SetKeyboardKeyDefaults();
    SetTCodeCommandMapDefaults();
}
void SettingsHandler::SaveChannelMap(QSettings* settingsToSaveTo)
{
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    QVariantMap availableChannelVariant;
    QList<QString> availableChannelProfiles = TCodeChannelLookup::getChannelProfiles();
    foreach(auto channelProfileName, availableChannelProfiles) {
        QVariantMap availableChannelProfileVariant;
        auto channels = TCodeChannelLookup::getChannels(channelProfileName);
        foreach(auto channel, channels) {
            auto variant = ChannelModel33::toVariant(*TCodeChannelLookup::getChannel(channel, channelProfileName));
            availableChannelProfileVariant.insert(channel, variant);
        }
        if(!availableChannelVariant.contains(channelProfileName))
            availableChannelVariant.insert(channelProfileName, availableChannelProfileVariant);
    }
    settingsToSaveTo->setValue("availableChannels", availableChannelVariant);
}

void SettingsHandler::SaveTCodeCommandMap(QSettings *settingsToSaveTo)
{
    QVariantMap tcodeCommandMap;
    for(auto it = m_tcodeCommandMap.begin(); it != m_tcodeCommandMap.end(); it++)
    {
        // if(std::find_if(m_tcodeCommands.begin(), m_tcodeCommands.end(), [it](const TCodeCommand& command) {
        //         return command.command == it.key();
        // }) != m_tcodeCommands.end())
        // {
            tcodeCommandMap.insert(it.key(), QVariant::fromValue(it.value()));
        // }
    }
    settingsToSaveTo->setValue("tcodeCommandMap", tcodeCommandMap);
}

// void SettingsHandler::SaveTCodeCommands(QSettings *settingsToSaveTo)
// {
//     QVariantList tcodeCommands;
//     for( auto it = m_tcodeCommands.begin(); it != m_tcodeCommands.end(); it++)
//     {
//         tcodeCommands.append(TCodeCommand::toVariant(it.value()));
//     }
//     settingsToSaveTo->setValue("tcodeCommands", tcodeCommands);
// }

void SettingsHandler::shutdown()
{
    _shuttingDown = true;
}

void SettingsHandler::storeMediaMetaDatas(QSettings* settingsToSaveTo)
{
    // Shutdown guard: this is called from background workers (thumb/metadata
    // processes). If the engine is tearing down, the QSettings child may already
    // be destroyed, so writing here would segfault in QSettings::setValue.
    if(_shuttingDown)
        return;
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    QVariantHash libraryListItemMetaDatas;
    foreach(auto libraryListItemMetaData, _libraryListItemMetaDatas.keys())
    {
        libraryListItemMetaDatas.insert(libraryListItemMetaData, LibraryListItemMetaData258::toVariant(_libraryListItemMetaDatas[libraryListItemMetaData]));
    }
    settingsToSaveTo->setValue("libraryListItemMetaDatas", libraryListItemMetaDatas);
}

bool SettingsHandler::scheduleLibraryLoadFullProcess()
{
    return getSetting(SettingKeys::scheduleLibraryLoadFullProcess).toBool();
}

void SettingsHandler::setScheduleLibraryLoadFullProcess(bool value)
{
    changeSetting(SettingKeys::scheduleLibraryLoadFullProcess, value);
}

bool SettingsHandler::processMetadataOnStart()
{
    return getSetting(SettingKeys::processMetadataOnStart).toBool();
}

void SettingsHandler::setProcessMetadataOnStart(bool value)
{
    changeSetting(SettingKeys::processMetadataOnStart, value);
}

bool SettingsHandler::scheduleSettingsSync()
{
    return getSetting(SettingKeys::scheduleSettingsSync).toBool();
}

void SettingsHandler::setScheduleSettingsSync(bool value)
{
    changeSetting(SettingKeys::scheduleSettingsSync, value);
}

QTime SettingsHandler::scheduleLibraryLoadTime()
{
    return getSetting(SettingKeys::scheduleLibraryLoadTime).toTime();
}

void SettingsHandler::setScheduleLibraryLoadTime(QTime value)
{
    changeSetting(SettingKeys::scheduleLibraryLoadTime, value);
}

bool SettingsHandler::scheduleLibraryLoadEnabled()
{
    return getSetting(SettingKeys::scheduleLibraryLoadEnabled).toBool();
}

void SettingsHandler::setScheduleLibraryLoadEnabled(bool value)
{
    changeSetting(SettingKeys::scheduleLibraryLoadEnabled, value);
}

int SettingsHandler::getViewedThreshold()
{
    return getSetting(SettingKeys::viewedThreshold).toInt();
}

void SettingsHandler::setViewedThreshold(int value)
{
    changeSetting(SettingKeys::viewedThreshold, value);
}

XTags SettingsHandler::getXTags()
{
    return m_xTags;
}

QStringList SettingsHandler::getTags()
{
    return m_xTags.getTags();
}

QStringList SettingsHandler::getUserTags()
{
    return m_xTags.getUserTags();
}
bool SettingsHandler::removeUserTag(QString tag)
{
    if(tag.isEmpty())
        return false;
    if(m_xTags.isProtected(tag)) {
        emit instance()->messageSend(tr("Tag: '")+ tag + tr("' is protected and cannot be removed."), XLogLevel::Critical);
        return false;
    }
    m_xTags.removeTag(tag);
    if(!m_settingsChangedNotificationDebounce.isActive()) {
        m_settingsChangedNotificationDebounce.callOnTimeout(
            [] () {emit instance()->tagsChanged();}
            );
    }
    m_settingsChangedNotificationDebounce.start(500);
    return true;
}

void SettingsHandler::addUserTag(QString tag)
{
    if(tag.isEmpty())
        return;
    m_xTags.appendTag(tag);
    if(!m_settingsChangedNotificationDebounce.isActive()) {
        m_settingsChangedNotificationDebounce.callOnTimeout(
            [] () {emit instance()->tagsChanged();}
            );
    }
    m_settingsChangedNotificationDebounce.start(500);
}

bool SettingsHandler::hasTag(QString tag)
{
    return m_xTags.hasTag(tag);
}

bool SettingsHandler::removeUserSmartTag(QString tag)
{
    if(tag.isEmpty())
        return false;
    if(m_xTags.isProtected(tag)) {
        emit instance()->messageSend(tr("Smart Tag: '")+ tag + tr("' is protected and cannot be removed."), XLogLevel::Critical);
        return false;
    }
    m_xTags.removeSmartTag(tag);
    if(!m_settingsChangedNotificationDebounce.isActive()) {
        m_settingsChangedNotificationDebounce.callOnTimeout(
            [] () {emit instance()->tagsChanged();}
            );
    }
    m_settingsChangedNotificationDebounce.start(500);
    return true;
}

void SettingsHandler::addUserSmartTag(QString tag)
{
    m_xTags.appendSmartTag(tag);
    if(!m_settingsChangedNotificationDebounce.isActive()) {
        m_settingsChangedNotificationDebounce.callOnTimeout(
            [] () {emit instance()->tagsChanged();}
            );
    }
    m_settingsChangedNotificationDebounce.start(500);
}

bool SettingsHandler::hasSmartTag(QString tag)
{
    return m_xTags.hasSmartTag(tag);
}

QStringList SettingsHandler::getUserSmartTags()
{
    return m_xTags.getUserSmartags();
}

void SettingsHandler::SetGamepadMapDefaults()
{
    setupGamepadButtonMap();
    QVariantMap gamepadMap;
    foreach(auto button, _gamepadButtonMap.keys())
    {
        gamepadMap.insert(button, QVariant::fromValue(_gamepadButtonMap[button]));
    }
    settings->setValue("gamepadButtonMap", gamepadMap);
    settingsChangedEvent(true);
}

void SettingsHandler::SetKeyboardKeyDefaults() {
    setupKeyboardKeyMap();
    QVariantMap keyboardKeyMap;
    foreach(auto key, _keyboardKeyMap.keys())
    {
        keyboardKeyMap.insert(key, QVariant::fromValue(_keyboardKeyMap[key]));
    }
    settings->setValue("keyboardKeyMap", keyboardKeyMap);
    settingsChangedEvent(true);
}

// void SettingsHandler::SetTCodeCommandDefaults()
// {
//     setupTCodeCommands();
//     QVariantList tcodeCommands;
//     foreach (auto value, m_tcodeCommands) {
//         tcodeCommands.append(TCodeCommand::toVariant(value));
//     }
//     settings->setValue("tcodeCommands", tcodeCommands);
//     SetTCodeCommandMapDefaults();
// }

void SettingsHandler::SetTCodeCommandMapDefaults() {
    setupTCodeCommandMap();
    QVariantMap tcodeCommandMap;
    foreach(auto key, m_tcodeCommandMap.keys())
    {
        tcodeCommandMap.insert(key, QVariant::fromValue(m_tcodeCommandMap[key]));
    }
    settings->setValue("tcodeCommandMap", tcodeCommandMap);
    settingsChangedEvent(true);
}

void SettingsHandler::SetSmartTagDefaults()
{
    m_xTags.clearUserSmartTags();
    foreach (auto tag, m_xTags.getBuiltInSmartTags()) {
        m_xTags.appendSmartTag(tag);
    }
    emit instance()->tagsChanged();
}

void SettingsHandler::SetUserTagDefaults()
{
    m_xTags.clearUserTags();
    foreach (auto tag, m_xTags.getBuiltInTags()) {
        m_xTags.appendTag(tag);
    }
    emit instance()->tagsChanged();
}

void SettingsHandler::SetSystemTagDefaults()
{
    SetSmartTagDefaults();
    SetUserTagDefaults();
}

void SettingsHandler::setDisableHeartBeat(bool value)
{
    changeSetting(SettingKeys::disableUDPHeartBeat, value);
}

bool SettingsHandler::getDisableHeartBeat()
{
    return getSetting(SettingKeys::disableUDPHeartBeat).toBool();
}

void SettingsHandler::setUseDTRAndRTS(bool value)
{
    changeSetting(SettingKeys::useDTRAndRTS, value);
}

bool SettingsHandler::getUseDTRAndRTS()
{
    return getSetting(SettingKeys::useDTRAndRTS).toBool();
}

int SettingsHandler::getThumbExtractionTimeoutMS()
{
    int ms = getSetting(SettingKeys::thumbExtractionTimeout).toInt() * 1000;
    return ms > 0 ? ms : 5000;
}

int SettingsHandler::getThumbExtractionTimeout()
{
    return getSetting(SettingKeys::thumbExtractionTimeout).toInt();
}

void SettingsHandler::setThumbExtractionTimeout(int seconds)
{
    changeSetting(SettingKeys::thumbExtractionTimeout, seconds);
}

void SettingsHandler::changeSelectedTCodeVersion(TCodeVersion key)
{
    if(TCodeChannelLookup::getSelectedTCodeVersion() != key)
    {
        TCodeChannelLookup::changeSelectedTCodeVersion(key);
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getHideWelcomeScreen()
{
    return _hideWelcomeScreen;
}
void SettingsHandler::setHideWelcomeScreen(bool value)
{
    _hideWelcomeScreen = value;
    settingsChangedEvent(true);
}

int SettingsHandler::getTCodePadding()
{
    return TCodeChannelLookup::getSelectedTCodeVersion() >= TCodeVersion::v3 ? 4 : 3;
}

QString SettingsHandler::getSelectedThumbsDir()
{
    auto customThumbDirExists  = !_selectedThumbsDir.isEmpty() && QFileInfo::exists(_selectedThumbsDir);
    return (customThumbDirExists ? _selectedThumbsDir + "/" : _appdataLocation + "/thumbs/");
}

QString SettingsHandler::getManagedThumbPathNoExtension(const LibraryListItem27* item)
{
    return getSelectedThumbsDir() + item->nameNoExtension;
}

void SettingsHandler::setSelectedThumbsDir(QString thumbDir)
{
    QMutexLocker locker(&mutex);
   _selectedThumbsDir = thumbDir;
}

void SettingsHandler::setSelectedThumbsDirDefault()
{
    QMutexLocker locker(&mutex);
    _selectedThumbsDir = nullptr;
    settingsChangedEvent(true);
}
void SettingsHandler::setUseMediaDirForThumbs(bool value)
{
    QMutexLocker locker(&mutex);
    _useMediaDirForThumbs = value;
    settingsChangedEvent(true);
}
bool SettingsHandler::getUseMediaDirForThumbs()
{
    return _useMediaDirForThumbs;
}

ConnectionInterface SettingsHandler::getSelectedOutputDevice()
{
    QMutexLocker locker(&mutex);
    return (ConnectionInterface)_selectedOutputConnection;
}

void SettingsHandler::setSelectedOutputConnection(ConnectionInterface value)
{
    QMutexLocker locker(&mutex);
    _selectedOutputConnection = value;
    settingsChangedEvent(true);
}

ConnectionInterface SettingsHandler::getSelectedInputDevice()
{
    QMutexLocker locker(&mutex);
    if(deoEnabled)
        return ConnectionInterface::HereSphere;
    else if(whirligigEnabled)
        return ConnectionInterface::Whirligig;
    else if(_xtpWebSyncEnabled)
        return ConnectionInterface::XTPWeb;
    return ConnectionInterface::None;
}

void SettingsHandler::setSelectedInputConnection(ConnectionInterface value)
{
    deoEnabled = value == ConnectionInterface::HereSphere;
    whirligigEnabled = value == ConnectionInterface::Whirligig;
    _xtpWebSyncEnabled = value == ConnectionInterface::XTPWeb;
}

void SettingsHandler::setSelectedNetworkProtocol(NetworkProtocol value) {
    _selectedNetworkDeviceType = value;
    settingsChangedEvent(true);
}
NetworkProtocol SettingsHandler::getSelectedNetworkProtocol() {
    return _selectedNetworkDeviceType;
}

QList<TCodeCommand> SettingsHandler::getCustomTCodeCommands()
{
    return m_customTCodeCommands;
}

void SettingsHandler::setCustomTCodeCommands(const QList<TCodeCommand> &commands)
{
    m_customTCodeCommands.clear();
    foreach (const TCodeCommand& command, commands)
    {
        addCustomTCodeCommand(command);
    }
}

TCodeCommand* SettingsHandler::getCustomTCodeCommand(const QString& name)
{
    TCodeCommand* value = ArrayUtil::FindByValue<TCodeCommand>(m_customTCodeCommands, [name](const TCodeCommand& tcommand) {
        return tcommand.name == name;
    });
    if(!value)
        emit SettingsHandler::instance()->messageSend(tr("Command: ")+name + tr(" doesnt exist!"), XLogLevel::Critical);
    return value;
}

void SettingsHandler::addCustomTCodeCommand(const TCodeCommand& command)
{
    if(!m_customTCodeCommands.contains(command))
    {
        m_customTCodeCommands.append(command);
        settingsChangedEvent(true);
    }
    else
    {
        emit SettingsHandler::instance()->messageSend(tr("Command: ")+command.name + tr(" already exists!"), XLogLevel::Critical);
    }
}

void SettingsHandler::removeCustomTCodeCommand(const TCodeCommand& command)
{
    m_customTCodeCommands.removeAll(command);
    settingsChangedEvent(true);
}

void SettingsHandler::removeCustomTCodeCommand(const QString &name)
{
    TCodeCommand* command = getCustomTCodeCommand(name);
    m_customTCodeCommands.removeAll(*command);
    settingsChangedEvent(true);
}

void SettingsHandler::editCustomTCodeCommand(const TCodeCommand& command, const TCodeCommand& newCommand)
{
    if(m_customTCodeCommands.contains(command))
    {
        m_customTCodeCommands.replace(m_customTCodeCommands.indexOf(command), newCommand);
        settingsChangedEvent(true);
    }
    else
    {
        emit SettingsHandler::instance()->messageSend(tr("Command: ")+command.name + tr(" didnt exist!"), XLogLevel::Critical);
    }
}

void SettingsHandler::editCustomTCodeCommand(const QString& name, const TCodeCommand& newCommand)
{
    TCodeCommand* command = getCustomTCodeCommand(name);
    if(!command)
        return;
    editCustomTCodeCommand(*command, newCommand);
}

QString SettingsHandler::getSerialPort()
{
    QMutexLocker locker(&mutex);
    return serialPort;
}
QString SettingsHandler::getServerAddress()
{
    QMutexLocker locker(&mutex);
    return serverAddress;
}
QString SettingsHandler::getServerPort()
{
    QMutexLocker locker(&mutex);
    return serverPort;
}
int SettingsHandler::getPlayerVolume()
{
    QMutexLocker locker(&mutex);
    return playerVolume;
}

int SettingsHandler::getGlobalOffSet()
{
    return getSetting(SettingKeys::globalOffset).toBool();
}
void SettingsHandler::setGlobalOffSet(int value)
{
    changeSetting(SettingKeys::globalOffset, value);
}

int SettingsHandler::getGlobalOffSetWeb()
{
    return getSetting(SettingKeys::globalOffsetWeb).toBool();
}
void SettingsHandler::setGlobalOffSetWeb(int value)
{
    changeSetting(SettingKeys::globalOffsetWeb, value);
}

bool SettingsHandler::isSmartOffSet()
{
    return m_smartOffsetEnabled;
}

int SettingsHandler::getSmartOffSet()
{
    return m_smartOffsetEnabled ? m_smartOffset : 0;
}

void SettingsHandler::setSmartOffset(int value)
{
    m_smartOffset = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getDisableTCodeValidation()
{
    return getSetting(SettingKeys::disableTCodeValidation).toBool();
}
void SettingsHandler::setDisableTCodeValidation(bool value)
{
    changeSetting(SettingKeys::disableTCodeValidation, value);
}

void SettingsHandler::setAxis(QString axis, ChannelModel33 channel)
{
    QMutexLocker locker(&mutex);
    TCodeChannelLookup::setChannel(axis, channel);
    settingsChangedEvent(true);
}

void SettingsHandler::addAxis(ChannelModel33 channel)
{
    QMutexLocker locker(&mutex);
    TCodeChannelLookup::addChannel(channel.ChannelName, channel);
    settingsChangedEvent(true);
}
void SettingsHandler::deleteAxis(QString axis)
{
    QMutexLocker locker(&mutex);
    TCodeChannelLookup::deleteChannel(axis);
    settingsChangedEvent(true);
}

int SettingsHandler::getChannelUserMin(QString channel)
{
    QMutexLocker locker(&mutex);
    return TCodeChannelLookup::getChannel(channel)->UserMin;
}
int SettingsHandler::getChannelUserMax(QString channel)
{
    QMutexLocker locker(&mutex);
    return TCodeChannelLookup::getChannel(channel)->UserMax;
}
void SettingsHandler::setChannelUserMin(QString channel, int value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->UserMin = value;
        if(channel == TCodeChannelLookup::Stroke())
            TCodeChannelLookup::setLiveXRangeMin(value);
        settingsChangedEvent(true);
    }
}
void SettingsHandler::setChannelUserMax(QString channel, int value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->UserMax = value;
        if(channel == TCodeChannelLookup::Stroke())
            TCodeChannelLookup::setLiveXRangeMax(value);
        settingsChangedEvent(true);
    }
}
void SettingsHandler::setChannelUserMid(QString channel, int value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->UserMid = value;
        if(channel == TCodeChannelLookup::Stroke())
            TCodeChannelLookup::setLiveXRangeMid(value);
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getMultiplierChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->MultiplierEnabled;
    return false;
}
void SettingsHandler::setMultiplierChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->MultiplierEnabled = value;
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getChannelFunscriptInverseChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->FunscriptInverted;
    return false;
}
void SettingsHandler::setChannelFunscriptInverseChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->FunscriptInverted = value;
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getChannelFunscriptGradientChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->Gradient;
    return false;
}

void SettingsHandler::setChannelFunscriptGradientChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->Gradient = value;
        settingsChangedEvent(true);
    }
}

float SettingsHandler::getSpeedValue(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        auto channelObj = TCodeChannelLookup::getChannel(channel);
        return channelObj->SpeedValue;
    }
    return 0.0;
}
void SettingsHandler::setSpeedValue(QString channel, float value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->SpeedValue = value;
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getSpeedChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->SpeedEnabled;
    return false;
}
void SettingsHandler::setSpeedChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->SpeedEnabled = value;
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getLinkToRelatedAxisChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->LinkToRelatedMFS;
    return false;
}
void SettingsHandler::setLinkToRelatedAxisChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->LinkToRelatedMFS = value;
        settingsChangedEvent(true);
    }
}

bool SettingsHandler::getLinkToRelatedInvertedChecked(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->LinkedInverted;
    return false;
}

void SettingsHandler::setLinkToRelatedInvertedChecked(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->LinkedInverted = value;
        settingsChangedEvent(true);
    }
}

void SettingsHandler::setLinkToRelatedAxis(QString channel, QString linkedChannel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->RelatedChannel = linkedChannel;
        settingsChangedEvent(true);
    }
}

void SettingsHandler::setMotionModifierOffsetValue(QString channel, float value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->Offset = value;
        settingsChangedEvent(true);
    }
}

float SettingsHandler::getMotionModifierOffsetValue(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->Offset;
    return 0;
}

bool SettingsHandler::getChannelGamepadInverse(QString channel)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel))
        return TCodeChannelLookup::getChannel(channel)->GamepadInverted;
    return false;
}
void SettingsHandler::setChannelGamepadInverse(QString channel, bool value)
{
    QMutexLocker locker(&mutex);
    if(TCodeChannelLookup::hasChannel(channel)) {
        TCodeChannelLookup::getChannel(channel)->GamepadInverted = value;
        settingsChangedEvent(true);
    }
}


QString SettingsHandler::getDeoDnlaFunscript(QString key)
{
    QMutexLocker locker(&mutex);
    if (deoDnlaFunscriptLookup.contains(key))
    {
        return deoDnlaFunscriptLookup[key].toString();
    }
    return nullptr;
}
QHash<QString, QVariant> SettingsHandler::getDeoDnlaFunscripts()
{
    QMutexLocker locker(&mutex);
    return deoDnlaFunscriptLookup;
}

QString SettingsHandler::getSettingsBackupDirectory()
{
    return getSetting(SettingKeys::settingsBackupDirectory).toString();
}

bool SettingsHandler::getGamepadEnabled()
{
    QMutexLocker locker(&mutex);
    return _gamePadEnabled;
}

int SettingsHandler::getGamepadSpeed()
{
    QMutexLocker locker(&mutex);
    return _gamepadSpeed;
}

void SettingsHandler::setGamepadSpeed(int value)
{
    QMutexLocker locker(&mutex);
    _gamepadSpeed = value;
    settingsChangedEvent(true);
}

int SettingsHandler::getGamepadSpeedIncrement()
{
    QMutexLocker locker(&mutex);
    return _gamepadSpeedStep;
}

void SettingsHandler::setGamepadSpeedStep(int value)
{
    QMutexLocker locker(&mutex);
    _gamepadSpeedStep = value;
    settingsChangedEvent(true);
}

int SettingsHandler::getLiveGamepadSpeed()
{
    QMutexLocker locker(&mutex);
    return _liveGamepadSpeed;
}

void SettingsHandler::setLiveGamepadSpeed(int value)
{
    QMutexLocker locker(&mutex);
    _liveGamepadSpeed = value;
}
void SettingsHandler::setLiveGamepadConnected(bool value)
{
    _liveGamepadConnected = value;
}
bool SettingsHandler::getLiveGamepadConnected()
{
    return _liveGamepadConnected;
}
void SettingsHandler::setXRangeStep(int value)
{
    QMutexLocker locker(&mutex);
    _xRangeStep = value;
    settingsChangedEvent(true);
}

int SettingsHandler::getXRangeStep()
{
    QMutexLocker locker(&mutex);
    return _xRangeStep;
}

void SettingsHandler::setLiveMultiplierEnabled(bool value)
{
    QMutexLocker locker(&mutex);
    _liveMultiplierEnabled = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getMultiplierEnabled()
{
    QMutexLocker locker(&mutex);
    return (_liveMultiplierEnabled && _multiplierEnabled) || _liveMultiplierEnabled;
}

void SettingsHandler::setMultiplierEnabled(bool value)
{
    QMutexLocker locker(&mutex);
    _multiplierEnabled = value;
    _liveMultiplierEnabled = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getDisableSpeechToText()
{
    return disableSpeechToText;
}
void SettingsHandler::setDisableSpeechToText(bool value)
{
    QMutexLocker locker(&mutex);
    disableSpeechToText = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getDisableNoScriptFound()
{
    return _disableNoScriptFound;
}
void SettingsHandler::setDisableNoScriptFound(bool value)
{
    QMutexLocker locker(&mutex);
    _disableNoScriptFound = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getDisableVRScriptSelect()
{
    return _disableVRScriptSelect;
}
void SettingsHandler::setDisableVRScriptSelect(bool value)
{
    QMutexLocker locker(&mutex);
    _disableVRScriptSelect = value;
    settingsChangedEvent(true);
}

void SettingsHandler::setLibrarySortMode(int value)
{
    _librarySortMode = value;
    settingsChangedEvent(true);
}
LibrarySortMode SettingsHandler::getLibrarySortMode()
{
    return (LibrarySortMode)_librarySortMode;
}

void SettingsHandler::setShowVRInLibraryView(bool value) {
    QMutexLocker locker(&mutex);
    _showVRInLibraryView = value;
    settingsChangedEvent(true);
}
bool SettingsHandler::getShowVRInLibraryView() {
    return _showVRInLibraryView;
}

QMap<QString, QStringList>  SettingsHandler::getGamePadMap()
{
    return _gamepadButtonMap;
}

QMap<QString, QStringList> SettingsHandler::getGamePadMapInverse()
{
    _inverseGamePadMap.clear();
    foreach (auto key, _gamepadButtonMap.keys())
    {
        QStringList actions = _gamepadButtonMap.value(key);
        foreach(auto action, actions) {
            QStringList existingKeys;
            if(_inverseGamePadMap.contains(action)) {
                existingKeys = _inverseGamePadMap.value(action);
            }
            existingKeys << key;
            _inverseGamePadMap.insert(action, existingKeys);
        }
    }
    return _inverseGamePadMap;
}
QStringList SettingsHandler::getGamePadMapButton(QString gamepadButton)
{
    if (_gamepadButtonMap.contains(gamepadButton))
        return _gamepadButtonMap[gamepadButton];
    return QStringList();
}

void SettingsHandler::setGamePadMapButton(QString gamePadButton, QString action)
{
    QMutexLocker locker(&mutex);
    if(!_gamepadButtonMap[gamePadButton].contains(action))
    {
        _gamepadButtonMap[gamePadButton] << action;
    }
    settingsChangedEvent(true);
}

void SettingsHandler::removeGamePadMapButton(QString gamePadButton, QString action) {
    QMutexLocker locker(&mutex);
    _gamepadButtonMap[gamePadButton].removeAll(action);
    settingsChangedEvent(true);
}

void SettingsHandler::clearGamePadMapButton(QString gamePadButton) {
    _gamepadButtonMap[gamePadButton].clear();
    settingsChangedEvent(true);
}

QMap<QString, QStringList> SettingsHandler::getKeyboardMapInverse() {
    _inverseKeyboardMap.clear();
    foreach (auto key, _keyboardKeyMap.keys())
    {
        QStringList actions = _keyboardKeyMap.value(key);
        foreach(auto action, actions) {
            QStringList existingKeys;
            if(_inverseKeyboardMap.contains(action)) {
                existingKeys = _inverseKeyboardMap.value(action);
            }
            existingKeys.append(key);
            _inverseKeyboardMap.insert(action, existingKeys);
        }
    }
    return _inverseKeyboardMap;
}

QMap<QString, QStringList> SettingsHandler::getKeyboardMap() {
    return _keyboardKeyMap;
}

void SettingsHandler::setKeyboardMapKey(QString key, QString action) {
    QMutexLocker locker(&mutex);
    if(!_keyboardKeyMap[key].contains(action))
    {
        _keyboardKeyMap[key].append(action);
    }
    settingsChangedEvent(true);
}

void SettingsHandler::removeKeyboardMapKey(QString key, QString action) {
    QMutexLocker locker(&mutex);
    _keyboardKeyMap[key].removeAll(action);
    settingsChangedEvent(true);
}

void SettingsHandler::clearKeyboardMapKey(QString key) {
    _keyboardKeyMap[key].clear();
    settingsChangedEvent(true);
}

QStringList SettingsHandler::getKeyboardKeyActionList(int key, int modifiers)
{
    auto keyCode = getKeyboardKey(key, modifiers);
    if(!keyCode.isEmpty() && _keyboardKeyMap.contains(keyCode)) {
        return _keyboardKeyMap.value(keyCode);
    }
    return QStringList();
}
#include <QKeySequence>
QString SettingsHandler::getKeyboardKey(int key, int keyModifiers) {
    if(key == Qt::Key_unknown ||
        key == Qt::Key_Control ||
        key == Qt::Key_Shift ||
        key == Qt::Key_Alt ||
        key == Qt::Key_Meta)
    {
        return nullptr;
    }
//    if(keyModifiers & Qt::ShiftModifier)
//        key += Qt::SHIFT;
//    if(keyModifiers & Qt::ControlModifier)
//        key += Qt::CTRL;
//    if(keyModifiers & Qt::AltModifier)
//        key += Qt::ALT;
//    if(keyModifiers & Qt::MetaModifier)
//        key += Qt::META;

    return QKeySequence(keyModifiers+key).toString(QKeySequence::NativeText);
}

QMap<QString, QStringList> SettingsHandler::getTCodeCommandMap()
{
    return m_tcodeCommandMap;
}

QMap<QString, QStringList> SettingsHandler::getTCodeCommandMapInverse()
{
    m_inverseTcodeCommandMap.clear();
    foreach (auto key, m_tcodeCommandMap.keys())
    {
        QStringList actions = m_tcodeCommandMap.value(key);
        foreach(auto action, actions) {
            QStringList existingKeys;
            if(m_inverseTcodeCommandMap.contains(action)) {
                existingKeys = m_inverseTcodeCommandMap.value(action);
            }
            existingKeys << key;
            m_inverseTcodeCommandMap.insert(action, existingKeys);
        }
    }
    return m_inverseTcodeCommandMap;
}

QStringList SettingsHandler::getTCodeCommandMapCommands(QString command)
{
    if (m_tcodeCommandMap.contains(command))
        return m_tcodeCommandMap[command];
    return QStringList();
}

void SettingsHandler::setTCodeCommandMapKey(QString key, QString action)
{
    QMutexLocker locker(&mutex);
    if(!m_tcodeCommandMap[key].contains(action))
    {
        m_tcodeCommandMap[key].append(action);
    }
    settingsChangedEvent(true);
}

void SettingsHandler::removeTCodeCommandMapKey(QString key, QString action)
{
    QMutexLocker locker(&mutex);
    m_tcodeCommandMap[key].removeAll(action);
    settingsChangedEvent(true);
}

void SettingsHandler::clearTCodeCommandMapKey(QString key)
{
    m_tcodeCommandMap[key].clear();
    settingsChangedEvent(true);
}

QMap<QString, QString> SettingsHandler::getAllActions()
{
    QMap<QString, QString> actions;
    // auto tcodeVersionMap = TCodeChannelLookup::GetSelectedVersionMap();
    // for(auto __begin = tcodeVersionMap.begin(), __end = tcodeVersionMap.end();  __begin != __end; ++__begin) {
    //     auto channel = TCodeChannelLookup::getChannel(TCodeChannelLookup::ToString(__begin.key()));
    //     if(channel)
    //         actions.insert(channel->AxisName, "Channel: " + channel->FriendlyName);
    // }

    MediaActions actionsMap;
    for(auto __begin = actionsMap.Values.begin(), __end = actionsMap.Values.end();  __begin != __end; ++__begin) {
        actions.insert(__begin.key(), __begin.value());
    }

    auto otherActions = MediaActions::GetOtherActions();
    for(auto __begin = otherActions.begin(), __end = otherActions.end();  __begin != __end; ++__begin) {
        actions.insert(__begin.key(), __begin.value());
    }
    return actions;
}

// QMap<QString, TCodeCommand> SettingsHandler::getTCodeCommands()
// {
//     return m_tcodeCommands;
// }

// void SettingsHandler::setTCodeCommands(QMap<QString, TCodeCommand> commands)
// {
//     m_tcodeCommands = commands;
// }

// TCodeCommand* SettingsHandler::getTCodeCommand(QString command)
// {
//     auto itr = std::find_if(m_tcodeCommands.begin(), m_tcodeCommands.end(), [command](const TCodeCommand&  item) {
//         return item.command == command;
//     });
//     if(itr == m_tcodeCommands.end())
//         return 0;

//     return &m_tcodeCommands[itr.key()];
// }

// void SettingsHandler::addTCodeCommand(TCodeCommand command)
// {
//     m_tcodeCommands.insert(command.command, command);
// }

// void SettingsHandler::removeTCodeCommand(QString key)
// {
//     m_tcodeCommands.remove(key);
// }

void SettingsHandler::setSerialPort(QString value)
{
    QMutexLocker locker(&mutex);
    serialPort = value;
    settingsChangedEvent(true);
}
void SettingsHandler::setServerAddress(QString value)
{
    QMutexLocker locker(&mutex);
    serverAddress = value;
    settingsChangedEvent(true);
}
void SettingsHandler::setServerPort(QString value)
{
    QMutexLocker locker(&mutex);
    serverPort = value;
    settingsChangedEvent(true);
}

void SettingsHandler::setDeoAddress(QString value)
{
    QMutexLocker locker(&mutex);
    deoAddress = value;
    settingsChangedEvent(true);
}
void SettingsHandler::setDeoPort(QString value)
{
    QMutexLocker locker(&mutex);
    deoPort = value;
    settingsChangedEvent(true);
}
QString SettingsHandler::getDeoAddress()
{
    QMutexLocker locker(&mutex);
    return deoAddress;
}
QString SettingsHandler::getDeoPort()
{
    QMutexLocker locker(&mutex);
    return deoPort;
}
void SettingsHandler::setWhirligigAddress(QString value)
{
    QMutexLocker locker(&mutex);
    whirligigAddress = value;
    settingsChangedEvent(true);
}
void SettingsHandler::setWhirligigPort(QString value)
{
    QMutexLocker locker(&mutex);
    whirligigPort = value;
    settingsChangedEvent(true);
}
QString SettingsHandler::getWhirligigAddress()
{
    QMutexLocker locker(&mutex);
    return whirligigAddress;
}
QString SettingsHandler::getWhirligigPort()
{
    QMutexLocker locker(&mutex);
    return whirligigPort;
}

void SettingsHandler::setPlayerVolume(int value)
{
    QMutexLocker locker(&mutex);
    playerVolume = value;
    settingsChangedEvent(true);
}

void SettingsHandler::setLibraryView(int value)
{
    QMutexLocker locker(&mutex);
    libraryView = value;
    settingsChangedEvent(true);
}
LibraryView SettingsHandler::getLibraryView()
{
    QMutexLocker locker(&mutex);
    return (LibraryView)libraryView;
}

int SettingsHandler::getThumbSize()
{
    QMutexLocker locker(&mutex);
    if (libraryView == LibraryView::List)
    {
        return thumbSizeList;
    }
    return thumbSize;
}
void SettingsHandler::setThumbSize(int value)
{
    QMutexLocker locker(&mutex);
    if (libraryView == LibraryView::List)
    {
        thumbSizeList = value;
    }
    else
    {
        thumbSize = value;
    }
    settingsChangedEvent(true);
}

QSize SettingsHandler::getMaxThumbnailSize()
{
    QMutexLocker locker(&mutex);
    return _maxThumbnailSize;
}

int SettingsHandler::getVideoIncrement()
{
    return getSetting(SettingKeys::videoIncrement).toInt();
}
void SettingsHandler::setVideoIncrement(int value)
{
    changeSetting(SettingKeys::videoIncrement, value);
}

void SettingsHandler::setLinkedVRFunscript(QString key, QString value)
{
    QMutexLocker locker(&mutex);
    deoDnlaFunscriptLookup[key] = value;// Should be saved on edit
}
void SettingsHandler::removeLinkedVRFunscript(QString key)
{
    QMutexLocker locker(&mutex);
    deoDnlaFunscriptLookup.remove(key);// Should be saved on edit
}

void SettingsHandler::setGamepadEnabled(bool value)
{
    QMutexLocker locker(&mutex);
    _gamePadEnabled = value;
    settingsChangedEvent(true);
}

void SettingsHandler::setDecoderPriority(QList<DecoderModel> value)
{
    decoderPriority = value;
    settingsChangedEvent(true);
}
QList<DecoderModel> SettingsHandler::getDecoderPriority()
{
    return decoderPriority;
}
void SettingsHandler::setSelectedVideoRenderer(XVideoRenderer value)
{
    _selectedVideoRenderer = value;
    settingsChangedEvent(true);
}
XVideoRenderer SettingsHandler::getSelectedVideoRenderer()
{
    return _selectedVideoRenderer;
}

QMap<QString, QList<LibraryListItem27>> SettingsHandler::getPlaylists()
{
    return _playlists;
}
void SettingsHandler::setPlaylists(QMap<QString, QList<LibraryListItem27>> value)
{
    _playlists = value;
    settingsChangedEvent(true);
}
void SettingsHandler::updatePlaylist(QString name, QList<LibraryListItem27> value)
{
    _playlists.insert(name, value);
    settingsChangedEvent(true);
}
void SettingsHandler::addToPlaylist(QString name, LibraryListItem27 value)
{
    auto playlist = _playlists.value(name);
    playlist.append(value);
    _playlists.insert(name, playlist);
    settingsChangedEvent(true);
}
void SettingsHandler::addNewPlaylist(QString name)
{
    QList<LibraryListItem27> playlist;
    _playlists.insert(name, playlist);
    settingsChangedEvent(true);
}
void SettingsHandler::deletePlaylist(QString name)
{
    _playlists.remove(name);
    settingsChangedEvent(true);
}

void SettingsHandler::savePlaylists(QSettings *settingsToSaveTo)
{
    if(!settingsToSaveTo)
        settingsToSaveTo = settings;
    QVariantMap playlists;
    foreach(auto playlist, _playlists.keys())
    {
        QList<LibraryListItem27> playlistItems = _playlists[playlist];
        QVariantList variantList;
        foreach(auto playlistItem, playlistItems)
        {
            variantList.append(LibraryListItem27::toVariant(playlistItem));
        }
        playlists.insert(playlist, variantList);
    }
    settingsToSaveTo->setValue("playlists", playlists);
}

QString SettingsHandler::GetHashedPass()
{
    return _hashedPass;
}
void SettingsHandler::SetHashedPass(QString value)
{
    _hashedPass = value;
    settingsChangedEvent(true);
}

const QString &SettingsHandler::hashedWebPass()
{
    return _hashedWebPass;
}
void SettingsHandler::setHashedWebPass(const QString &newHashedWebPass)
{
    _hashedWebPass = newHashedWebPass;
}

//private
void SettingsHandler::setupGamepadButtonMap()
{
    _gamepadButtonMap = {
        { gamepadAxisNames.LeftXAxis, QStringList(TCodeChannelLookup::Twist()) },
        { gamepadAxisNames.LeftYAxis, QStringList(TCodeChannelLookup::Stroke()) },
        { gamepadAxisNames.RightYAxis, QStringList(TCodeChannelLookup::Pitch())  },
        { gamepadAxisNames.RightXAxis, QStringList(TCodeChannelLookup::Roll())  },
        { gamepadAxisNames.RightTrigger, QStringList(mediaActions.IncreaseXRange) },
        { gamepadAxisNames.LeftTrigger, QStringList(mediaActions.DecreaseXRange) },
        { gamepadAxisNames.RightBumper, QStringList(mediaActions.FastForward) },
        { gamepadAxisNames.LeftBumper, QStringList(mediaActions.Rewind) },
        { gamepadAxisNames.Select, QStringList(mediaActions.FullScreen) },
        { gamepadAxisNames.Start, QStringList(mediaActions.TogglePause) },
        { gamepadAxisNames.X, QStringList(mediaActions.TogglePauseAllDeviceActions) },
        { gamepadAxisNames.Y, QStringList(mediaActions.Loop) },
        { gamepadAxisNames.B, QStringList(mediaActions.Stop) },
        { gamepadAxisNames.A, QStringList(mediaActions.Mute) },
        { gamepadAxisNames.DPadUp, QStringList(mediaActions.IncreaseXRange) },
        { gamepadAxisNames.DPadDown, QStringList(mediaActions.DecreaseXRange) },
        { gamepadAxisNames.DPadLeft, QStringList(mediaActions.TCodeSpeedDown) },
        { gamepadAxisNames.DPadRight, QStringList(mediaActions.TCodeSpeedUp) },
        { gamepadAxisNames.RightAxisButton, QStringList(mediaActions.ToggleAxisMultiplier) },
        { gamepadAxisNames.LeftAxisButton, QStringList() },
        { gamepadAxisNames.Center, QStringList() },
        { gamepadAxisNames.Guide, QStringList() }
    };
}

void SettingsHandler::setupKeyboardKeyMap() {
    _keyboardKeyMap = {
        { getKeyboardKey(Qt::Key::Key_Space), QStringList(mediaActions.TogglePause) },
        { getKeyboardKey(Qt::Key::Key_Enter), QStringList(mediaActions.TogglePause) },
        { getKeyboardKey(Qt::Key::Key_MediaPause), QStringList(mediaActions.TogglePause) },
        { getKeyboardKey(Qt::Key::Key_MediaTogglePlayPause), QStringList(mediaActions.TogglePause) },
        { getKeyboardKey(Qt::Key::Key_F11), QStringList(mediaActions.FullScreen) },
        { getKeyboardKey(Qt::Key::Key_M), QStringList(mediaActions.Mute) },
        { getKeyboardKey(Qt::Key::Key_Escape), QStringList(mediaActions.Stop) },
        { getKeyboardKey(Qt::Key::Key_MediaStop), QStringList(mediaActions.Stop) },
        { getKeyboardKey(Qt::Key::Key_E), QStringList(mediaActions.Next) },
        { getKeyboardKey(Qt::Key::Key_MediaNext), QStringList(mediaActions.Next) },
        { getKeyboardKey(Qt::Key::Key_Q), QStringList(mediaActions.Back) },
        { getKeyboardKey(Qt::Key::Key_MediaPrevious), QStringList(mediaActions.Back) },
        { getKeyboardKey(Qt::Key::Key_W), QStringList(mediaActions.VolumeUp) },
        { getKeyboardKey(Qt::Key::Key_VolumeUp), QStringList(mediaActions.VolumeUp) },
        { getKeyboardKey(Qt::Key::Key_S), QStringList(mediaActions.VolumeDown) },
        { getKeyboardKey(Qt::Key::Key_VolumeDown), QStringList(mediaActions.VolumeDown) },
        { getKeyboardKey(Qt::Key::Key_L), QStringList(mediaActions.Loop) },
        { getKeyboardKey(Qt::Key::Key_A), QStringList(mediaActions.Rewind) },
        { getKeyboardKey(Qt::Key::Key_D), QStringList(mediaActions.FastForward) },
        { getKeyboardKey(Qt::Key::Key_X), QStringList(mediaActions.IncreaseXRange) },
        { getKeyboardKey(Qt::Key::Key_Z), QStringList(mediaActions.DecreaseXRange) },
        { getKeyboardKey(Qt::Key::Key_F), QStringList(mediaActions.DecreaseXUpperRange) },
        { getKeyboardKey(Qt::Key::Key_R), QStringList(mediaActions.IncreaseXUpperRange) },
        { getKeyboardKey(Qt::Key::Key_G), QStringList(mediaActions.DecreaseXLowerRange) },
        { getKeyboardKey(Qt::Key::Key_T), QStringList(mediaActions.IncreaseXLowerRange) },
        { getKeyboardKey(Qt::Key::Key_Y), QStringList(mediaActions.ResetLiveXRange) },
        { getKeyboardKey(Qt::Key::Key_I), QStringList(mediaActions.ToggleFunscriptInvert) },
        { getKeyboardKey(Qt::Key::Key_V), QStringList(mediaActions.ToggleAxisMultiplier) },
        { getKeyboardKey(Qt::Key::Key_P), QStringList(mediaActions.TogglePauseAllDeviceActions) },
        { getKeyboardKey(Qt::Key::Key_J), QStringList(mediaActions.SkipToMoneyShot) },
        { getKeyboardKey(Qt::Key::Key_K), QStringList(mediaActions.SkipToAction) }
    };
}

// void SettingsHandler::setupTCodeCommands()
// {
//     m_tcodeCommands = {
//         { "#edge:1", { 0, TCodeCommandType::BUTTON, "#edge:1", 0 } },
//         { "#ok:1", { 1, TCodeCommandType::BUTTON, "#ok:1", 0 } },
//         { "#left:1", { 2, TCodeCommandType::BUTTON, "#left:1", 0 } },
//         { "#right:1", { 3, TCodeCommandType::BUTTON, "#right:1", 0 } },
//     };
// }

void SettingsHandler::setupTCodeCommandMap()
{
    m_tcodeCommandMap = {
        { "#edge:1", QStringList(mediaActions.TogglePauseAllDeviceActions) },
        { "#ok:1", QStringList(mediaActions.TogglePause) },
        { "#left:1", QStringList(mediaActions.AltFunscriptNext) },
        { "#right:1", QStringList(mediaActions.SkipToMoneyShot) },
    };
    // m_tcodeCommandMap.clear();
    // for ( auto it = defaultCommands.begin(); it != defaultCommands.end(); it++ ) {
    //     auto commandObject = std::find_if(m_tcodeCommands.begin(), m_tcodeCommands.end(),  [it] (const TCodeCommand& item) {
    //         return item.command == it.key();
    //     });
    //     if(commandObject != m_tcodeCommands.end()) {
    //         m_tcodeCommandMap.insert(it.key(), defaultCommands[it.key()]);
    //     }
    // }
}

void SettingsHandler::clearFunscriptLoaded()
{
    _funscriptLoaded.clear();
}

void SettingsHandler::setFunscriptLoaded(QString key, bool loaded)
{
    _funscriptLoaded[key] = loaded;
}
bool SettingsHandler::getFunscriptLoaded(QString key)
{
    if (_funscriptLoaded.contains(key))
        return _funscriptLoaded.value(key);
    return false;
}

bool SettingsHandler::getSkipToMoneyShotPlaysFunscript()
{
    return _skipToMoneyShotPlaysFunscript;
}
void SettingsHandler::setSkipToMoneyShotPlaysFunscript(bool value)
{
    _skipToMoneyShotPlaysFunscript = value;
    settingsChangedEvent(true);
}

QString SettingsHandler::getSkipToMoneyShotFunscript()
{
    return _skipToMoneyShotFunscript;
}
void SettingsHandler::setSkipToMoneyShotFunscript(QString value)
{
    _skipToMoneyShotFunscript = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getSkipToMoneyShotSkipsVideo()
{
    return _skipToMoneyShotSkipsVideo;
}
void SettingsHandler::setSkipToMoneyShotSkipsVideo(bool value)
{
    _skipToMoneyShotSkipsVideo = value;
    settingsChangedEvent(true);
}
bool SettingsHandler::getSkipToMoneyShotStandAloneLoop()
{
    return _skipToMoneyShotStandAloneLoop;
}
void SettingsHandler::setSkipToMoneyShotStandAloneLoop(bool value)
{
    _skipToMoneyShotStandAloneLoop = value;
    settingsChangedEvent(true);
}
bool SettingsHandler::getHideStandAloneFunscriptsInLibrary()
{
    return _hideStandAloneFunscriptsInLibrary;
}
void SettingsHandler::setHideStandAloneFunscriptsInLibrary(bool value)
{
    _hideStandAloneFunscriptsInLibrary = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getSkipPlayingStandAloneFunscriptsInLibrary()
{
    return _skipPlayingSTandAloneFunscriptsInLibrary;
}
void SettingsHandler::setSkipPlayingStandAloneFunscriptsInLibrary(bool value)
{
    _skipPlayingSTandAloneFunscriptsInLibrary = value;
    settingsChangedEvent(true);
}

bool SettingsHandler::getEnableHttpServer()
{
    return _enableHttpServer;
}

void SettingsHandler::setEnableHttpServer(bool enable)
{
    QMutexLocker locker(&mutex);
    _enableHttpServer = enable;
    settingsChangedEvent(true);
}

QString SettingsHandler::getHttpServerRoot()
{
    return _httpServerRoot;
}
void SettingsHandler::setHttpServerRoot(QString value)
{
    QMutexLocker locker(&mutex);
    _httpServerRoot = value;
    settingsChangedEvent(true);
}

QString SettingsHandler::computeHttpServerRootDefault()
{
#if defined(Q_OS_WIN)
    return "www";
#elif defined(Q_OS_MAC)
    return _applicationDirPath + "/www";
#elif defined(Q_OS_LINUX)
    if(m_isAppImage) ///tmp/.mount_XTPlayMmaCGD/usr/bin/www/
        return m_appimageMountDir + "/usr/bin/www";
    else
        return _applicationDirPath + "/www";

#endif
}

QString SettingsHandler::setHttpServerRootDefault()
{
    _httpServerRoot = computeHttpServerRootDefault();
    settingsChangedEvent(true);
    return _httpServerRoot;
}

qint64 SettingsHandler::getHTTPChunkSize()
{
    return getHTTPChunkSizeMB() * 1048576;
}

void SettingsHandler::setHTTPChunkSize(qint64 value)
{
    if(value) {
        setHTTPChunkSizeMB(value / 1048576);
    } else {
        setHTTPChunkSizeMB(0);
    }
}

double SettingsHandler::getHTTPChunkSizeMB()
{
    QMutexLocker locker(&mutex);
    return getSetting(SettingKeys::httpChunkSizeMB).toDouble();
}

void SettingsHandler::setHTTPChunkSizeMB(double value)
{
    changeSetting(SettingKeys::httpChunkSizeMB, value);
}

void SettingsHandler::setWebTranscoding(bool value)
{
    changeSetting(SettingKeys::webTranscoding, value);
}

bool SettingsHandler::getWebTranscoding()
{
    QMutexLocker locker(&mutex);
    return getSetting(SettingKeys::webTranscoding).toBool();
}

int SettingsHandler::getHTTPPort()
{
    return _httpPort;
}
void SettingsHandler::setHTTPPort(int value)
{
    QMutexLocker locker(&mutex);
    _httpPort = value;
    settingsChangedEvent(true);
}
int SettingsHandler::getWebSocketPort()
{
    return _webSocketPort;
}
void SettingsHandler::setWebSocketPort(int value)
{
    QMutexLocker locker(&mutex);
    _webSocketPort = value;
    settingsChangedEvent(true);
}
int SettingsHandler::getHttpThumbQuality()
{
    return _httpThumbQuality;
}
void SettingsHandler::setHttpThumbQuality(int value)
{
    QMutexLocker locker(&mutex);
    _httpThumbQuality = value;
    settingsChangedEvent(true);
}

void  SettingsHandler::setFunscriptModifierStep(int value)
{
    QMutexLocker locker(&mutex);
    _funscriptModifierStep = value;
}
double  SettingsHandler::getFunscriptModifierStep()
{
    QMutexLocker locker(&mutex);
    return _funscriptModifierStep;
}

void  SettingsHandler::setFunscriptOffsetStep(int value)
{
    QMutexLocker locker(&mutex);
    _funscriptOffsetStep = value;
}
int  SettingsHandler::getFunscriptOffsetStep()
{
    QMutexLocker locker(&mutex);
    return _funscriptOffsetStep;
}

void SettingsHandler::setPlaybackRateStep(double value)
{
    changeSetting(SettingKeys::playbackRateStep, value);
}

double SettingsHandler::getPlaybackRateStep()
{
    QMutexLocker locker(&mutex);
    return getSetting(SettingKeys::playbackRateStep).toDouble();
}

void SettingsHandler::setDisableAutoThumbGeneration(bool value)
{
    changeSetting(SettingKeys::disableAutoThumbGeneration, value);
}

bool SettingsHandler::getDisableAutoThumbGeneration()
{
    QMutexLocker locker(&mutex);
    return getSetting(SettingKeys::disableAutoThumbGeneration).toBool();
}

void SettingsHandler::setEnableMediaManagement(bool value)
{
    changeSetting(SettingKeys::enableMediaManagement, value);
}

bool SettingsHandler::getEnableMediaManagement()
{
    QMutexLocker locker(&mutex);
    return getSetting(SettingKeys::enableMediaManagement).toBool();
}

void SettingsHandler::setLubePulseAmount(int value)
{
    QMutexLocker locker(&mutex);
    _channelPulseAmount = value;
    settingsChangedEvent(true);
}
int SettingsHandler::getLubePulseAmount()
{
    QMutexLocker locker(&mutex);
    return _channelPulseAmount;
}
void SettingsHandler::setLubePulseEnabled(bool value)
{
    QMutexLocker locker(&mutex);
    _channelPulseEnabled = value;
    settingsChangedEvent(true);
}
bool SettingsHandler::getLubePulseEnabled()
{
    QMutexLocker locker(&mutex);
    return _channelPulseEnabled;
}
void SettingsHandler::setLubePulseFrequency(int value)
{
    QMutexLocker locker(&mutex);
    _channelPulseFrequency = value;
    settingsChangedEvent(true);
}
int SettingsHandler::getLubePulseFrequency()
{
    QMutexLocker locker(&mutex);
    return _channelPulseFrequency;
}


QHash<QString, LibraryListItemMetaData258> SettingsHandler::getLibraryListItemMetaData()
{
    return _libraryListItemMetaDatas;
}

void SettingsHandler::getLibraryListItemMetaData(LibraryListItem27& item)
{
    QMutexLocker locker(&mutex);
    if(_libraryListItemMetaDatas.contains(item.nameNoExtension))
    {
        item.metadata = _libraryListItemMetaDatas.value(item.nameNoExtension);
        return;// _libraryListItemMetaDatas.value(item.path);
    }
    LibraryListItemMetaData258 newMetadata;
    newMetadata.defaultValues(item.ID, item.nameNoExtension, item.path);
    _libraryListItemMetaDatas.insert(item.nameNoExtension, newMetadata);
    item.metadata = _libraryListItemMetaDatas.value(item.nameNoExtension);
}

bool SettingsHandler::hasLibraryListItemMetaData(const LibraryListItem27& item)
{
    return !item.nameNoExtension.isEmpty() && _libraryListItemMetaDatas.contains(item.nameNoExtension);
}

void SettingsHandler::removeLibraryListItemMetaData(LibraryListItem27& item)
{
    removeLibraryListItemMetaData(item.nameNoExtension);
}

void SettingsHandler::removeLibraryListItemMetaData(const QString key)
{
    _libraryListItemMetaDatas.remove(key);
}

void SettingsHandler::updateLibraryListItemMetaData(const LibraryListItem27& item, bool sync)
{
    // Shutdown guard: called from background workers. Don't write to the
    // (possibly destroyed) QSettings while the engine is tearing down.
    if(_shuttingDown)
        return;
    QMutexLocker locker(&mutex);
    _libraryListItemMetaDatas.insert(item.nameNoExtension, item.metadata);
    if(sync)
    {
        storeMediaMetaDatas();
        Sync();
        //settingsChangedEvent(true);
    }
}

bool SettingsHandler::getForceMetaDataFullProcess()
{
    return getSetting(SettingKeys::forceMetaDataFullProcess).toBool();
}

void SettingsHandler::setForceMetaDataFullProcess(bool enable)
{
    changeSetting(SettingKeys::forceMetaDataFullProcess, enable);
}

void SettingsHandler::setForceMetaDataFullProcessComplete()
{
    changeSetting(SettingKeys::forceMetaDataFullProcess, false);
}

QSettings* SettingsHandler::settings;
bool SettingsHandler::m_isPortable = false;
bool SettingsHandler::m_isAppImage = false;
QString SettingsHandler::m_appimageMountDir;
QMap<QString, QVariant> SettingsHandler::m_changedSettings;
QString SettingsHandler::_applicationDirPath;
QFuture<void> SettingsHandler::m_syncFuture;
bool SettingsHandler::m_firstLoad;
bool SettingsHandler::_settingsChanged;
bool SettingsHandler::_hideWelcomeScreen;
QMutex SettingsHandler::mutex;
QString SettingsHandler::_appdataLocation;
QHash<QString, bool> SettingsHandler::_funscriptLoaded;
QSize SettingsHandler::_maxThumbnailSize = {500, 500};
GamepadAxisName SettingsHandler::gamepadAxisNames;
MediaActions SettingsHandler::mediaActions;
QHash<QString, QVariant> SettingsHandler::deoDnlaFunscriptLookup;
bool SettingsHandler::_showVRInLibraryView;
QString SettingsHandler::_selectedThumbsDir;
bool SettingsHandler::_useMediaDirForThumbs;
int SettingsHandler::_selectedOutputConnection;
NetworkProtocol SettingsHandler::_selectedNetworkDeviceType;
int SettingsHandler::_librarySortMode;
int SettingsHandler::playerVolume;
QList<TCodeCommand> SettingsHandler::m_customTCodeCommands;

int SettingsHandler::libraryView = LibraryView::Thumb;
int SettingsHandler::thumbSize = 175;
int SettingsHandler::thumbSizeList = 50;

bool SettingsHandler::_gamePadEnabled;
QMap<QString, QStringList> SettingsHandler::_gamepadButtonMap;
QMap<QString, QStringList> SettingsHandler::_inverseGamePadMap;
QMap<QString, QStringList> SettingsHandler::_keyboardKeyMap;
QMap<QString, QStringList> SettingsHandler::_inverseKeyboardMap;
QMap<QString, QStringList> SettingsHandler::m_tcodeCommandMap;
QMap<QString, QStringList> SettingsHandler::m_inverseTcodeCommandMap;

// QMap<QString, TCodeCommand> SettingsHandler::m_tcodeCommands;

int SettingsHandler::_gamepadSpeed;
int SettingsHandler::_gamepadSpeedStep;
int SettingsHandler::_liveGamepadSpeed;
bool SettingsHandler::_liveGamepadConnected;
bool SettingsHandler::m_smartOffsetEnabled = false;
int SettingsHandler::m_smartOffset = 0;

int SettingsHandler::_xRangeStep;
bool SettingsHandler::_liveMultiplierEnabled = false;
bool SettingsHandler::_multiplierEnabled;

QString SettingsHandler::selectedFile;
QString SettingsHandler::serialPort;
QString SettingsHandler::serverAddress;
QString SettingsHandler::serverPort;
QString SettingsHandler::deoAddress;
QString SettingsHandler::deoPort;
bool SettingsHandler::deoEnabled;
QString SettingsHandler::whirligigAddress;
QString SettingsHandler::whirligigPort;
bool SettingsHandler::whirligigEnabled;
bool SettingsHandler::_xtpWebSyncEnabled;
bool SettingsHandler::_saveOnExit = true;
bool SettingsHandler::_shuttingDown = false;
bool SettingsHandler::disableSpeechToText;
bool SettingsHandler::_disableVRScriptSelect;
bool SettingsHandler::_disableNoScriptFound;

bool SettingsHandler::_skipToMoneyShotPlaysFunscript;
QString SettingsHandler::_skipToMoneyShotFunscript;
bool SettingsHandler::_skipToMoneyShotSkipsVideo;
bool SettingsHandler::_skipToMoneyShotStandAloneLoop;

bool SettingsHandler::_hideStandAloneFunscriptsInLibrary;
bool SettingsHandler::_skipPlayingSTandAloneFunscriptsInLibrary;

bool SettingsHandler::_enableHttpServer;
QString SettingsHandler::_httpServerRoot;
int SettingsHandler::_httpPort;
int SettingsHandler::_webSocketPort;
int SettingsHandler::_httpThumbQuality;

double SettingsHandler::_funscriptModifierStep;
int SettingsHandler::_funscriptOffsetStep;

bool SettingsHandler::_channelPulseEnabled;
qint64 SettingsHandler::_channelPulseFrequency;
int SettingsHandler::_channelPulseAmount;

QString SettingsHandler::_hashedPass;
QString SettingsHandler::_hashedWebPass;

QList<DecoderModel> SettingsHandler::decoderPriority;
XVideoRenderer SettingsHandler::_selectedVideoRenderer;

// bool SettingsHandler::m_scheduleLibraryLoadEnabled;
// QTime SettingsHandler::m_scheduleLibraryLoadTime;
// bool SettingsHandler::m_scheduleLibraryLoadFullProcess;

QMap<QString, QList<LibraryListItem27>> SettingsHandler::_playlists;
QHash<QString, LibraryListItemMetaData258> SettingsHandler::_libraryListItemMetaDatas;

QTimer SettingsHandler::m_settingsChangedNotificationDebounce;

XTags SettingsHandler::m_xTags;
