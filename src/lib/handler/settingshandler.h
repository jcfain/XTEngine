#ifndef SETTINGSHANDLER_H
#define SETTINGSHANDLER_H
#include "XTEngine_global.h"

#include <QCoreApplication>
#include <QSettings>
#include <QObject>
#include <QMutex>
#include <QHash>
#include <QSize>
#include <QProcess>
#include <QTranslator>
#include <QStandardPaths>
#include <QDirIterator>
#include <QImageWriter>
#include <QtConcurrent/QtConcurrent>
#include "loghandler.h"
#include "../settings/medialibrarysettings.h"
#include "../lookup/enum.h"
#include "../lookup/Track.h"
#include "../lookup/tcodechannellookup.h"
#include "../lookup/GamepadAxisNames.h"
#include "../lookup/MediaActions.h"
#include "../lookup/xvideorenderer.h"
#include "../lookup/SettingMap.h"
// #include "../tool/qsettings_json.hpp"
#include "../tool/xmath.h"
#include "../struct/ChannelModel33.h"
#include "../struct/DecoderModel.h"
#include "../struct/LibraryListItem27.h"
#include "../struct/LibraryListItemMetaData258.h"
#include "../struct/xmessage.h"
#include "lib/lookup/TCodeCommand.h"
#include "../lookup/xtags.h"
#include "../struct/NetworkConnectionInfo.h"
#include "../struct/TCodeCommand.h"
#include "../tool/array-util.h"
#include "../tool/qsettings_json.h"

#define ORGANIZATION_NAME "cUrbSide prOd"
#define APPLICATION_NAME "XTEngine"

#define _STRINGIFY(x) #x
#define STRINGIFY(x) _STRINGIFY(x)

#define VERSION_STR(A,B,C,D) STRINGIFY(A) "." STRINGIFY(B) "." STRINGIFY(C) STRINGIFY(D)
#define VERSION_STRING VERSION_STR(VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION, VERSION_PHASE)

class XTENGINE_EXPORT SettingsHandler: public QObject
{
    Q_OBJECT
signals:
    void settingChange(QString settingName, QVariant value);
    void settingsChanged(bool dirty);
    void settingsExported(QString message, QString path, bool success);
    void settingsImported(QString message, QString path, bool success);
    void messageSend(QString message, XLogLevel loglevel);
    void messageSendWait(QString message, XLogLevel loglevel, QFunctionPointer callback);
    void restartRequired(bool enabled);
    void tagsChanged();

public slots:
    static void changeSetting(QString settingName, QVariant value);
    static void changeSetting(QString settingName, QVariant value, bool needsRestart);
    void setMoneyShot(LibraryListItem27& selectedLibraryListItem27, qint64 currentPosition, bool userSet = true);
    void addBookmark(LibraryListItem27& LibraryListItem27, QString name, qint64 currentPosition);
    static void systemReady();
    static void addStartupMessage(XMessage message, QSettings* settingsToSaveTo = nullptr);

public:
    static SettingsHandler* instance()
    {
        static SettingsHandler instance;
        return &instance;
    }

    static void setSaveOnExit(bool enabled);
    static bool getFirstLoad();
    static void init(QObject* parent = nullptr);
    static void Load(QSettings* settingsToLoadFrom = 0);
    static void Save(QSettings* settingsToSaveTo = 0);
    static void Sync(QSettings* settingsToSaveTo = 0);
    static void SaveLinkedFunscripts(QSettings* settingsToSaveTo = nullptr);
    static void PersistSelectSettings();
    static void Default();
    static void Clear();
    static void Quit(bool restart);
    static void Restart();
    // Marks the engine as shutting down. Called from XTEngine's destructor body
    // (before the QSettings child is torn down) so any in-flight background
    // worker that is about to write to the (about-to-be-destroyed) QSettings
    // bails out instead of segfaulting in QSettings::setValue.
    static void shutdown();
    static bool isShuttingDown() { return _shuttingDown; }
    static bool Import(QString file, QSettings::Format format);
    static bool ImportQuick(QString file, QSettings::Format format = JSONSettingsFormatter::JsonFormat);
    static bool Export(QString file, QSettings::Format format, QSettings* settingsToExport = nullptr);
    static bool ExportQuick(QString file = nullptr, QSettings::Format format = JSONSettingsFormatter::JsonFormat, QSettings* settingsToExport = nullptr);
    static QString getExportFileName(QString version);
    static QString getExportFileNamePrefix();
    static QSettings* getSettings();
    static void copy(const QSettings* from, QSettings* into);
    static QVariant getSetting(const QString& settingName);
    static QVariant getSetting(const QString& settingName, const QSettings* getFrom);
    static void getSetting(const QString& settingName, QJsonObject& json);
    static QString getSettingPath(const SettingMap &setting);
    static QString getSettingPath(const QString &settingName);
    static const QString XTEVersion;
    static const QString XTEVersionTimeStamp;
    static const QString XTEBuildTimeStamp;
    static const QString XTECommit;
    static const QString XTECommitDate;

    static const int XTEVersionMajor;
    static const int XTEVersionMinor;
    static const int XTEVersionRevision;
    static const QString XTEVersionPhase;
    static bool getSettingsChanged();

    // Human-readable hardware-decode status for the FFmpeg backend: the user's
    // preference, the GPU backends the FFmpeg build is compiled with, and the
    // effective decode mode for AV1. Cached (the probe + preference don't change
    // at runtime - the preference requires a restart). Exposed to the WebUI as a
    // "status" field on the useHardwareDecoding setting.
    static QString hardwareDecodeStatus(const QString& pref);

    // The user's hardware-decode preference as a normalized string: "disabled",
    // "auto", or a specific backend name (e.g. "cuda"). Normalizes the legacy
    // boolean value (true -> "auto", false -> "disabled") so old settings files
    // keep working now that the control is a combo, not a checkbox.
    static QString hardwareDecodePreference();

    // The hardware-decode options to offer: always "disabled" and "auto", plus
    // the specific backends the FFmpeg build is compiled with (filtered, so no
    // dead options). Shared by the WebUI (via the API) and the desktop dialog.
    static QStringList hardwareDecodeOptions();

    // __DATE__ is "Mmm DD YYYY" (e.g. "Nov 25 2026") and __TIME__ is "HH:MM:SS".
    // Reformat them into ISO 8601 ("YYYY-MM-DDTHH:MM:SS") so the WebUI can build a
    // valid JS Date with a plain `new Date(...)` and display it like BUILD_VERSION.
    // (The old "%1T%2" form, e.g. "Nov 25 2026T01:41:23", is not a valid ISO date
    // and `new Date(...)` returns Invalid Date in most browsers.)
    static QString buildTimeStampFromMacros(const char* date, const char* time);

    static inline MediaLibrarySettings* mediaLibrarySettings = 0;

    static bool getHideWelcomeScreen();
    static void setHideWelcomeScreen(bool value);
    static int getTCodePadding();

    static void changeSelectedTCodeVersion(TCodeVersion key);
    static QString getDeoDnlaFunscript(QString key);
    static QHash<QString, QVariant> getDeoDnlaFunscripts();


    // static QStringList getSelectedFunscriptLibrary();
    // static QString getLastSelectedFunscriptLibrary();
    // static bool addSelectedFunscriptLibrary(QString value, QStringList &messages);
    // static void removeSelectedFunscriptLibrary(QString value);

    // static QStringList getVRLibrary();
    // static QString getLastSelectedVRLibrary();
    // static bool addSelectedVRLibrary(QString value, QStringList &messages);
    // static void removeSelectedVRLibrary(QString value);
    // static void removeAllVRLibraries();

    // static QStringList getLibraryExclusions();
    // static bool addToLibraryExclusions(QString values, QStringList& errors);
    // static void removeFromLibraryExclusions(QList<int> indexes);

    static QString getSettingsBackupDirectory();
    static QString getSelectedThumbsDir();
    static QString getManagedThumbPathNoExtension(const LibraryListItem27* item);
    static void setSelectedThumbsDir(QString thumbDir);
    static void setSelectedThumbsDirDefault();
    static void setUseMediaDirForThumbs(bool value);
    static bool getUseMediaDirForThumbs();
    static ConnectionInterface getSelectedOutputDevice();
    static void setSelectedOutputConnection(ConnectionInterface deviceName);
    static ConnectionInterface getSelectedInputDevice();
    static void setSelectedInputConnection(ConnectionInterface deviceName);
    static void setSelectedNetworkProtocol(NetworkProtocol value);
    static NetworkProtocol getSelectedNetworkProtocol();
    static QList<TCodeCommand> getCustomTCodeCommands();
    static void setCustomTCodeCommands(const QList<TCodeCommand>& commands);
    static TCodeCommand* getCustomTCodeCommand(const QString& name);
    static void addCustomTCodeCommand(const TCodeCommand& command);
    static void removeCustomTCodeCommand(const TCodeCommand& command);
    static void removeCustomTCodeCommand(const QString& name);
    static void editCustomTCodeCommand(const TCodeCommand& command, const TCodeCommand& newCommand);
    static void editCustomTCodeCommand(const QString& name, const TCodeCommand& newCommand);

    static void setSerialPort(QString value);
    static void setServerAddress(QString value);
    static void setServerPort(QString value);
    static QString getSerialPort();
    static QString getServerAddress();
    static QString getServerPort();

    static int getPlayerVolume();
    static bool getDisableTCodeValidation();
    static void setDisableTCodeValidation(bool value);

    static int getChannelUserMin(QString channel);
    static int getChannelUserMax(QString channel);
    static void setChannelUserMin(QString channel, int value);
    static void setChannelUserMax(QString channel, int value);
    static void setChannelUserMid(QString channel, int value);

    static LibraryView getLibraryView();
    static int getVideoIncrement();

    static bool getGamepadEnabled();
    static int getGamepadSpeed();
    static int getLiveGamepadSpeed();
    static int getGamepadSpeedIncrement();

    static bool getDisableSpeechToText();
    static void setDisableSpeechToText(bool value);
    static bool getDisableNoScriptFound();
    static void setDisableNoScriptFound(bool value);
    static bool getDisableVRScriptSelect();
    static void setDisableVRScriptSelect(bool value);

    static void setLinkedVRFunscript(QString key, QString value);
    static void removeLinkedVRFunscript(QString key);

    static QString getDeoAddress();
    static QString getDeoPort();
    static void setDeoAddress(QString value);
    static void setDeoPort(QString value);

    static QString getWhirligigAddress();
    static QString getWhirligigPort();
    static void setWhirligigAddress(QString value);
    static void setWhirligigPort(QString value);

    static void setPlayerVolume(int value);

    static int getGlobalOffSet();
    static void setGlobalOffSet(int value);
    static int getGlobalOffSetWeb();
    static void setGlobalOffSetWeb(int value);

    static bool getMultiplierChecked(QString channel);
    static void setMultiplierChecked(QString channel, bool value);

    static bool getChannelFunscriptInverseChecked(QString channel);
    static void setChannelFunscriptInverseChecked(QString channel, bool value);
    static bool getChannelFunscriptGradientChecked(QString channel);
    static void setChannelFunscriptGradientChecked(QString channel, bool value);
    static bool getChannelGamepadInverse(QString channel);
    static void setChannelGamepadInverse(QString channel, bool value);

    static float getSpeedValue(QString channel);
    static void setSpeedValue(QString channel, float value);
    static bool getSpeedChecked(QString channel);
    static void setSpeedChecked(QString channel, bool value);
    static bool getLinkToRelatedAxisChecked(QString channel);
    static void setLinkToRelatedAxisChecked(QString channel, bool value);
    static bool getLinkToRelatedInvertedChecked(QString channel);
    static void setLinkToRelatedInvertedChecked(QString channel, bool value);
    static void setLinkToRelatedAxis(QString channel, QString linkedChannel);
    static void setMotionModifierOffsetValue(QString channel, float value);
    static float getMotionModifierOffsetValue(QString channel);

    static void setLibraryView(int value);
    static void setThumbSize(int value);
    static int getThumbSize();
    static void setVideoIncrement(int value);

    static void setLibrarySortMode(int value);
    static LibrarySortMode getLibrarySortMode();

    static void setShowVRInLibraryView(bool value);
    static bool getShowVRInLibraryView();

    static void setGamepadEnabled(bool value);
    ///Returns assigned actions per gamepad button
    static QMap<QString, QStringList> getGamePadMap();
    ///Returns assigned gamepad buttons per action
    static QMap<QString, QStringList> getGamePadMapInverse();
    static QStringList getGamePadMapButton(QString gamepadButton);
    static void setGamePadMapButton(QString gamePadButton, QString action);
    static void removeGamePadMapButton(QString gamePadButton, QString action);
    static void clearGamePadMapButton(QString gamePadButton);

    static QMap<QString, QStringList> getKeyboardMap();
    static QMap<QString, QStringList> getKeyboardMapInverse();
    static QStringList getKeyboardKeyActionList(int key, int modifiers);
    static void setKeyboardMapKey(QString key, QString action);
    static void removeKeyboardMapKey(QString key, QString action);
    static void clearKeyboardMapKey(QString key);
    static QString getKeyboardKey(int key, int modifiers = 0);

    static QMap<QString, QStringList> getTCodeCommandMap();
    static QMap<QString, QStringList> getTCodeCommandMapInverse();
    static QStringList getTCodeCommandMapCommands(QString command);
    static void setTCodeCommandMapKey(QString key, QString action);
    static void removeTCodeCommandMapKey(QString key, QString action);
    static void clearTCodeCommandMapKey(QString key);

    static QMap<QString, QString> getAllActions();

    // static QMap<QString, TCodeCommand> getTCodeCommands();
    // static void setTCodeCommands(QMap<QString, TCodeCommand> commands);
    // static TCodeCommand* getTCodeCommand(QString command);
    // static void addTCodeCommand(TCodeCommand command);
    // static void removeTCodeCommand(QString key);

    static void setAxis(QString axis, ChannelModel33 channel);
    static void addAxis(ChannelModel33 channel);
    static void deleteAxis(QString axis);
    static void setGamepadSpeed(int value);
    static void setGamepadSpeedStep(int value);
    static void setLiveGamepadSpeed(int value);

    static void setXRangeStep(int value);
    static int getXRangeStep();

    static bool getMultiplierEnabled();
    static void setMultiplierEnabled(bool value);
    static void setLiveMultiplierEnabled(bool value);
    static bool getLiveGamepadConnected();
    static void setLiveGamepadConnected(bool value);
    static bool isSmartOffSet();
    static int getSmartOffSet();
    static void setSmartOffset(int value);

    static void setDecoderPriority(QList<DecoderModel> value);
    static QList<DecoderModel> getDecoderPriority();
    static void setSelectedVideoRenderer(XVideoRenderer value);
    static XVideoRenderer getSelectedVideoRenderer();

    static QMap<QString, QList<LibraryListItem27>> getPlaylists();
    static void setPlaylists(QMap<QString, QList<LibraryListItem27>> value);
    static void addToPlaylist(QString name, LibraryListItem27 value);
    static void updatePlaylist(QString name, QList<LibraryListItem27> value);
    static void addNewPlaylist(QString name);
    static void deletePlaylist(QString name);
    static void savePlaylists(QSettings* settingsToSaveTo = nullptr);

    static void clearFunscriptLoaded();
    static void setFunscriptLoaded(QString key, bool loaded);
    static bool getFunscriptLoaded(QString key);

    static QHash<QString, LibraryListItemMetaData258> getLibraryListItemMetaData();
    static void getLibraryListItemMetaData(LibraryListItem27& item);
    static bool hasLibraryListItemMetaData(const LibraryListItem27& item);
    static void removeLibraryListItemMetaData(LibraryListItem27& item);
    static void removeLibraryListItemMetaData(const QString key);
    static void updateLibraryListItemMetaData(const LibraryListItem27& item, bool sync = true);
    static bool getForceMetaDataFullProcess();
    static void setForceMetaDataFullProcess(bool enable);
    static void setForceMetaDataFullProcessComplete();

    static XTags getAvailableTags();

    static QString GetHashedPass();
    static void SetHashedPass(QString value);

    static QSize getMaxThumbnailSize();

    static bool getSkipToMoneyShotPlaysFunscript();
    static void setSkipToMoneyShotPlaysFunscript(bool value);
    static QString getSkipToMoneyShotFunscript();
    static void setSkipToMoneyShotFunscript(QString value);
    static bool getSkipToMoneyShotSkipsVideo();
    static void setSkipToMoneyShotSkipsVideo(bool value);
    static bool getSkipToMoneyShotStandAloneLoop();
    static void setSkipToMoneyShotStandAloneLoop(bool value);


    static void setHideStandAloneFunscriptsInLibrary(bool value);
    static bool getHideStandAloneFunscriptsInLibrary();
    static void setSkipPlayingStandAloneFunscriptsInLibrary(bool value);
    static bool getSkipPlayingStandAloneFunscriptsInLibrary();

    static bool getEnableHttpServer();
    static void setEnableHttpServer(bool enable);
    static QString getHttpServerRoot();
    static void setHttpServerRoot(QString value);
    static QString setHttpServerRootDefault();
    static QString computeHttpServerRootDefault();
    static qint64 getHTTPChunkSize();
    static void setHTTPChunkSize(qint64 value);
    static double getHTTPChunkSizeMB();
    static void setHTTPChunkSizeMB(double value);
    static bool getWebTranscoding();
    static void setWebTranscoding(bool value);
    static int getHTTPPort();
    static void setHTTPPort(int value);
    static int getWebSocketPort();
    static void setWebSocketPort(int value);
    static int getHttpThumbQuality();
    static void setHttpThumbQuality(int value);

    static void setFunscriptModifierStep(int value);
    static double getFunscriptModifierStep();
    static void setFunscriptOffsetStep(int value);
    static int getFunscriptOffsetStep();
    static void setPlaybackRateStep(double value);
    static double getPlaybackRateStep();
    static void setDisableAutoThumbGeneration(bool value);
    static bool getDisableAutoThumbGeneration();
    static void setEnableMediaManagement(bool value);
    static bool getEnableMediaManagement();

    static void setLubePulseAmount(int value);
    static int getLubePulseAmount();
    static void setLubePulseEnabled(bool value);
    static bool getLubePulseEnabled();
    static void setLubePulseFrequency(int value);
    static int getLubePulseFrequency();

    static void SetGamepadMapDefaults();
    static void SetKeyboardKeyDefaults();
    // static void SetTCodeCommandDefaults();
    static void SetTCodeCommandMapDefaults();
    static void SetSmartTagDefaults();
    static void SetUserTagDefaults();
    static void SetSystemTagDefaults();
    static void setDisableHeartBeat(bool value);
    static bool getDisableHeartBeat();
    static void setUseDTRAndRTS(bool value);
    static bool getUseDTRAndRTS();
    static int getThumbExtractionTimeoutMS();
    static int getThumbExtractionTimeout();
    static void setThumbExtractionTimeout(int seconds);


    static const QStringList& getVideoExtensions()
    {
        static QStringList ext = QStringList()
                                 << "mp4"
                                 << "avi"
                                 << "mpg"
                                 << "wmv"
                                 << "mkv"
                                 << "webm"
                                 << "mp2"
                                 << "mpeg"
                                 << "mpv"
                                 << "ogg"
                                 << "m4p"
                                 << "m4v"
                                 << "mov"
                                 << "qt"
                                 << "flv"
                                 << "swf"
                                 << "avchd";
        return ext;
    }
    static const QStringList& getAudioExtensions()
    {
        static QStringList ext = QStringList()
                                 << "m4a"
                                 << "mp3"
                                 << "aac"
                                 << "flac"
                                 << "wav"
                                 << "wma";
        return ext;
    }
    static const QStringList& getSubtitleExtensions()
    {
        static QStringList ext = QStringList()
                                 << "vtt"
                                 << "srt";
        return ext;
    }
    static const QStringList& getImageExtensions()
    {
        static QStringList ext = QStringList()
                                 << "jpg"
                                 << "jpeg"
                                 << "png"
                                 << "jfif"
                                 << "webp"
                                 << "gif"
                                 << "avif";
        return ext;
    }

    static QString getThumbFormatExtension() {
        // Prefer webp, but fall back to jpg when the webp image-format plugin is
        // not available at runtime (e.g. an AppImage that linuxdeployqt did not
        // bundle imageformats/libqwebp.so into). Every path build / save / file
        // lookup goes through this helper, so the choice stays consistent.
        // Computed once after the Qt plugin system is up (first call happens
        // during library loading, well after QGuiApplication init).
        static QString ext = []() {
            const QList<QByteArray> supported = QImageWriter::supportedImageFormats();
            return supported.contains(QByteArray("webp")) ? "webp" : "jpg";
        }();
        return ext;
    }

    static const QString &hashedWebPass();
    static void setHashedWebPass(const QString &newHashedWebPass);

    static XTags getXTags();
    static QStringList getTags();
    static QStringList getUserTags();
    static QStringList getUserSmartTags();
    static bool removeUserTag(QString tag);
    static void addUserTag(QString tag);
    static bool hasTag(QString tag);
    static bool removeUserSmartTag(QString tag);
    static void addUserSmartTag(QString tag);
    static bool hasSmartTag(QString tag);

    static int getViewedThreshold();
    static void setViewedThreshold(int value);

    static bool scheduleLibraryLoadEnabled();
    static void setScheduleLibraryLoadEnabled(bool value);

    static QTime scheduleLibraryLoadTime();
    static void setScheduleLibraryLoadTime(QTime value);

    static bool scheduleLibraryLoadFullProcess();
    static void setScheduleLibraryLoadFullProcess(bool value);

    static bool processMetadataOnStart();
    static void setProcessMetadataOnStart(bool value);

    static bool scheduleSettingsSync();
    static void setScheduleSettingsSync(bool value);


private:
    SettingsHandler();
    ~SettingsHandler();
    static bool m_isPortable;
    static bool m_isAppImage;
    static QString m_appimageMountDir;
    static QMap<QString, QVariant> m_changedSettings;
    static QString _applicationDirPath;
    static QFuture<void> m_syncFuture;
    static bool _settingsChanged;
    static void settingsChangedEvent(bool dirty);
    static void SetMapDefaults();
    static void setupGamepadButtonMap();
    static void setupKeyboardKeyMap();
    // static void setupTCodeCommands();
    static void setupTCodeCommandMap();

    static void SaveChannelMap(QSettings* settingsToSaveTo = 0);
    static void SaveTCodeCommandMap(QSettings* settingsToSaveTo = 0);
    // static void SaveTCodeCommands(QSettings* settingsToSaveTo = 0);

    static void storeMediaMetaDatas(QSettings* settingsToSaveTo = 0);

    static bool versionEqual(int major, int minor, int rev, QString phase);
    static bool versionGreater(int major, int minor, int rev, QString phase);
    static bool versionLess(int major, int minor, int rev, QString phase);
    static bool versionEqual(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2);
    static bool versionGreater(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2);
    static bool versionLess(int major1, int minor1, int rev1, QString phase1, int major2, int minor2, int rev2, QString phase2);

    static QString _appdataLocation;
    static GamepadAxisName gamepadAxisNames;
    static MediaActions mediaActions;
    static QSize _maxThumbnailSize;
    static bool _hideWelcomeScreen;

    static QHash<QString, QVariant> deoDnlaFunscriptLookup;
    static QString _selectedThumbsDir;
    static bool _useMediaDirForThumbs;
    static QString selectedFile;
    static int _selectedOutputConnection;
    static NetworkProtocol _selectedNetworkDeviceType;
    static QString serialPort;
    static QString serverAddress;
    static QString serverPort;
    static QString deoAddress;
    static QString deoPort;
    static bool deoEnabled;
    static QString whirligigAddress;
    static QString whirligigPort;
    static bool m_firstLoad;
    static bool whirligigEnabled;
    static bool _xtpWebSyncEnabled;
    static int playerVolume;
    static QList<TCodeCommand> m_customTCodeCommands;

    static bool _gamePadEnabled;
    static QMap<QString, QStringList> _gamepadButtonMap;
    static QMap<QString, QStringList> _inverseGamePadMap;
    static QMap<QString, QStringList> _keyboardKeyMap;
    static QMap<QString, QStringList> _inverseKeyboardMap;
    static QMap<QString, QStringList> m_tcodeCommandMap;
    static QMap<QString, QStringList> m_inverseTcodeCommandMap;

    // static QMap<QString, TCodeCommand> m_tcodeCommands;

    static int _gamepadSpeed;
    static int _gamepadSpeedStep;
    static int _liveGamepadSpeed;
    static bool _liveGamepadConnected;
    static bool m_smartOffsetEnabled;
    static int m_smartOffset;

    static int _xRangeStep;
    static bool _liveMultiplierEnabled;
    static bool _multiplierEnabled;

    static int libraryView;
    static int _librarySortMode;
    static int thumbSize;
    static int thumbSizeList;

    static QList<DecoderModel> decoderPriority;
    static XVideoRenderer _selectedVideoRenderer;
    static QMap<QString, QList<LibraryListItem27>> _playlists;
    static QHash<QString, LibraryListItemMetaData258> _libraryListItemMetaDatas;

    static bool _disableVRScriptSelect;
    static bool _disableNoScriptFound;
    static bool disableSpeechToText;
    static bool _saveOnExit;
    static QString _hashedPass;
    static QString _hashedWebPass;

    static bool _skipToMoneyShotPlaysFunscript;
    static QString _skipToMoneyShotFunscript;
    static bool _skipToMoneyShotSkipsVideo;
    static bool _skipToMoneyShotStandAloneLoop;

    static bool _hideStandAloneFunscriptsInLibrary;
    static bool _skipPlayingSTandAloneFunscriptsInLibrary;
    static bool _enableHttpServer;
    static QString _httpServerRoot;
    //static qint64 _httpChunkSize;
    static int _httpPort;
    static int _httpThumbQuality;
    static int _webSocketPort;
    static bool _showVRInLibraryView;


    static double _funscriptModifierStep;
    static int _funscriptOffsetStep;

    static bool _channelPulseEnabled;
    static QString _channelPulseChannel;
    static qint64 _channelPulseFrequency;
    static int _channelPulseAmount;

    // static bool m_scheduleLibraryLoadEnabled;
    // static QTime m_scheduleLibraryLoadTime;
    // static bool m_scheduleLibraryLoadFullProcess;

    static XTags m_xTags;

    static QTimer m_settingsChangedNotificationDebounce;
    static QHash<QString, bool> _funscriptLoaded;
    static QSettings* settings;
    static inline const QString m_exportFileNamePrefix = "xsettings";
    static QMutex mutex;
    static inline bool m_initialized = false;
    // Set to true in XTEngine's destructor body before the QSettings child is
    // destroyed. Guards the settings-writing paths (storeMediaMetaDatas, etc.)
    // so a background worker racing shutdown never touches a dead QSettings.
    static bool _shuttingDown;
};

#endif // SETTINGSHANDLER_H
