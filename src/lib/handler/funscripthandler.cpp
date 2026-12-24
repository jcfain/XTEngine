#include "funscripthandler.h"

#include <qmath.h>
#include "xmediastatehandler.h"
#include "../tool/file-util.h"

FunscriptHandler::FunscriptHandler(QObject* parent) : QObject(parent) { }

FunscriptHandler::~FunscriptHandler()
{
    m_loaded = false;
}

bool FunscriptHandler::load(const QString& funscriptString)
{
    unload();
    //LogHandler::Debug("funscriptHandler->load "+QString::number((round(timer.nsecsElapsed()) / 1000000)));
    QByteArray funData = readFile(funscriptString);
    if(funData.isEmpty())
        return false;
    QJsonObject obj = readJson(funData, funscriptString);
    if(obj.isEmpty())
        return false;

    jsonToFunscript(obj);

    m_loaded = true;
    return true;
}

bool FunscriptHandler::load(const Track &channelName, const QString &funscriptPath)
{
    QByteArray funData = readFile(funscriptPath);
    if(funData.isEmpty())
        return false;

    QJsonObject obj = readJson(funData, funscriptPath);
    if(obj.isEmpty())
        return false;

    Funscript funscript;
    jsonToFunscript(obj, funscript);
    setFunscriptSettings(channelName, funscript);
    SettingsHandler::setFunscriptLoaded(TCodeChannelLookup::ToString(channelName), true);
    m_loaded = true;
    m_funscripts[channelName] = funscript;
    return true;
}

void FunscriptHandler::unload()
{
    m_loaded = false;
    SettingsHandler::clearFunscriptLoaded();
    m_funscripts.clear();
    _firstActionExecuted = false;
}

///
/// \brief FunscriptHandler::getFunscript
/// \return Stroke funscript if exists. If not it returns the first loaded funscript or null
///
const Funscript *FunscriptHandler::getFunscript()
{
    if(!isLoaded())
        return 0;
    QMutexLocker locker(&mutex);
    if(m_funscripts.contains(Track::Stroke))
        return &m_funscripts[Track::Stroke];
    auto loaded = getLoaded();
    return &m_funscripts[loaded[0]];
}

///
/// \brief FunscriptHandler::getFunscript
/// \param channelName
/// \return null if channel not found
///
const Funscript* FunscriptHandler::getFunscript(const Track& channelName)
{
    QMutexLocker locker(&mutex);
    if(!m_funscripts.contains(channelName))
        return 0;
    return &m_funscripts[channelName];
}

bool FunscriptHandler::isLoaded()
{
    QMutexLocker locker(&mutex);
    return m_loaded;
}

bool FunscriptHandler::isLoaded(const Track &channelName)
{
    return m_funscripts.contains(channelName);
}

// void FunscriptHandler::setLoaded(const Track& channelName, const bool& value)
// {
//     QMutexLocker locker(&mutex);
//     m_loaded = value;
//     if(!value && m_funscript) {
//         delete m_funscript;
//         m_funscript = 0;
//     }
//     SettingsHandler::setFunscriptLoaded(_channel, m_loaded);
// }

qint64 FunscriptHandler::getMin(const Track& channelName) const
{
    if(!m_funscripts.contains(channelName))
        return 0;
    return m_funscripts.value(channelName).settings.min;
}

qint64 FunscriptHandler::getMax(const Track& channelName) const
{
    if(!m_funscripts.contains(channelName))
        return 0;
    return m_funscripts.value(channelName).settings.max;
}

qint64 FunscriptHandler::getNext(const Track& channelName) const
{
    if(!m_funscripts.contains(channelName))
        return 0;
    const Funscript* funscript = &m_funscripts[channelName];
    auto atList = funscript->settings.atList;
    if(funscript->settings.lastActionIndex == funscript->settings.nextActionIndex) {
        int nextAction = funscript->settings.lastActionIndex + 1;
        if(nextAction >= atList.length())
            return getMin(channelName);
        return atList[nextAction];
    }
    if(funscript->settings.nextActionIndex > -1) {
        return atList[funscript->settings.nextActionIndex];
    }
    return getMin(channelName);
}

void FunscriptHandler::jsonToFunscript(QJsonObject json)
{
    m_funscripts.clear();
    SettingsHandler::clearFunscriptLoaded();
    if (json.contains(m_sfmaJSONObjectName) && json[m_sfmaJSONObjectName].isObject())
    {
        auto jsonTracks = json[m_sfmaJSONObjectName].toObject();
        auto channels = TCodeChannelLookup::getChannels();
        foreach(QString channelName, channels)
        {
            ChannelModel33* channel = TCodeChannelLookup::getChannel(channelName);
            if(channel->Type == ChannelType::HalfOscillate)
                continue;
            QString trackName = channel->trackName;
            if(channel->track == Track::Stroke)// Modify for optional stroke in tracks object
                trackName = "stroke";
            if(jsonTracks.contains(trackName))
            {
                Funscript funscript;
                jsonToFunscript(jsonTracks[trackName].toObject(), funscript);
                setFunscriptSettings(channel->track, funscript);
                m_funscripts.insert(channel->track, funscript);
                SettingsHandler::setFunscriptLoaded(channelName, true);
            }
        }
    }
    if(!m_funscripts.contains(Track::Stroke))
    {
        Funscript funscript;
        jsonToFunscript(json, funscript);
        setFunscriptSettings(Track::Stroke, funscript);
        SettingsHandler::setFunscriptLoaded(TCodeChannelLookup::Stroke(), true);
        m_funscripts[Track::Stroke] = funscript;
    }
}

void FunscriptHandler::jsonToFunscript(const QJsonObject &json, Funscript &funscript)
{
    // if (json.contains("range"))
    //     funscript.range = json["range"].toInt();
    ScriptInfo scriptInfo;
    parseScriptInfo(json, scriptInfo);
    funscript.version = scriptInfo.version;
    funscript.inverted = scriptInfo.inverted;
    funscript.metadata = scriptInfo.metadata;
    jsonToFunscript(json, funscript.actions);
}

void FunscriptHandler::jsonToFunscript(const QJsonObject& json, QHash<qint64, int>& actions)
{
    actions.clear();
    if (json.contains("actions") && json["actions"].isArray())
    {
        QJsonArray actionArray = json["actions"].toArray();
        foreach(QJsonValue value, actionArray)
        {
            QJsonObject obj = value.toObject();
            if (obj.contains("at") && obj.contains("pos"))
            {
                actions[(qint64)obj["at"].toDouble()] = obj["pos"].toInt();
            }
        }
    }
}

void FunscriptHandler::jsonToFunscript(const QJsonObject& json, FunscriptMetadata& metadata)
{
    if(json.contains("metadata")) {
        QJsonObject metaDataJson = json["metadata"].toObject();

        if (metaDataJson.contains("creator") && metaDataJson["creator"].isString())
            metadata.creator = metaDataJson["creator"].toString();
        if (metaDataJson.contains("original_name") && metaDataJson["original_name"].isString())
            metadata.original_name = metaDataJson["original_name"].toString();
        if (metaDataJson.contains("url") && metaDataJson["url"].isString())
            metadata.url = metaDataJson["url"].toString();
        if (metaDataJson.contains("url_video") && metaDataJson["url_video"].isString())
            metadata.url_video = metaDataJson["url_video"].toString();
        if (metaDataJson.contains("tags") && metaDataJson["tags"].isArray())
        {
            QJsonArray tags = metaDataJson["tags"].toArray();;
            foreach(QJsonValue tag, tags)
                metadata.tags.append(tag.toString());
        }
        if (metaDataJson.contains("performers") && metaDataJson["performers"].isArray())
        {
            QJsonArray performers = metaDataJson["performers"].toArray();;
            foreach(QJsonValue performer, performers)
                metadata.performers.append(performer.toString());
        }
        if (metaDataJson.contains("bookmarks") && metaDataJson["bookmarks"].isArray())
        {
            QJsonArray bookmarks = metaDataJson["bookmarks"].toArray();;
            foreach(QJsonValue bookmark, bookmarks) {
                qint64 milliseconds = QTime::fromString(bookmark.toObject()["time"].toString(), Qt::DateFormat::ISODateWithMs).msecsSinceStartOfDay();
                metadata.bookmarks.append({bookmark.toObject()["name"].toString(), milliseconds});
            }
        }
        if (metaDataJson.contains("chapters") && metaDataJson["chapters"].isArray())
        {
            QJsonArray chapters = metaDataJson["chapters"].toArray();;
            foreach(QJsonValue chapter, chapters) {
                qint64 startTime = QTime::fromString(chapter.toObject()["startTime"].toString(), Qt::DateFormat::ISODateWithMs).msecsSinceStartOfDay();
                qint64 endTime = QTime::fromString(chapter.toObject()["endTime"].toString(), Qt::DateFormat::ISODateWithMs).msecsSinceStartOfDay();
                metadata.chapters.append({chapter.toObject()["name"].toString(), startTime, endTime});
            }
        }
        if (metaDataJson.contains("paid") && metaDataJson["paid"].isBool())
        {
            metadata.paid = metaDataJson["paid"].toBool();
            metadata.hasPaid = true;
        }
        if (metaDataJson.contains("comment") && metaDataJson["comment"].isString())
            metadata.comment = metaDataJson["comment"].toString();
        if (metaDataJson.contains("original_total_duration_ms"))
            metadata.original_total_duration_ms = metaDataJson["original_total_duration_ms"].toString().toLongLong();
    }
}

///
/// \brief FunscriptHandler::readScriptJson Reads a funscript file and parses it into a JSON object.
/// \param scriptPath Full path to the funscript file
/// \return Parsed JSON object. Empty if the file could not be read or parsed
///
QJsonObject FunscriptHandler::readScriptJson(QString scriptPath)
{
    return readJson(readFile(scriptPath), scriptPath);
}

///
/// \brief FunscriptHandler::parseScriptInfo Parses the version, inverted and metadata properties
/// from a funscript JSON object into a ScriptInfo. Properties that do not exist in the JSON
/// keep their default values and their has* flags stay false.
/// \param json Funscript JSON object (root of a regular funscript or a single SFMA track)
/// \param script Script info object to fill
///
void FunscriptHandler::parseScriptInfo(const QJsonObject& json, ScriptInfo& script)
{
    if (json.contains("version") && json["version"].isString())
        script.version = json["version"].toString();
    if (json.contains("inverted") && json["inverted"].isBool())
    {
        script.inverted = json["inverted"].toBool();
        script.hasInverted = true;
    }
    if (json.contains("metadata") && json["metadata"].isObject())
    {
        script.hasMetadata = true;
        jsonToFunscript(json, script.metadata);
    }
}

///
/// \brief FunscriptHandler::parseScriptInfo Reads the script file of a ScriptInfo and parses the
/// version, inverted and metadata properties into it. For SFMA files the properties of the
/// script's track are used.
/// \param script Script info object. The path (and track for SFMA files) must be set
///
void FunscriptHandler::parseScriptInfo(ScriptInfo& script)
{
    QJsonObject json = readScriptJson(script.path);
    if(json.isEmpty())
        return;
    if(json[m_sfmaJSONObjectName].isObject() && !script.track.isEmpty())
    {
        QJsonObject tracks = json[m_sfmaJSONObjectName].toObject();
        if(tracks.contains(script.track))
            json = tracks[script.track].toObject();
    }
    parseScriptInfo(json, script);
}

void FunscriptHandler::setFunscriptSettings(const Track& channelName, Funscript &funscript)
{
    funscript.settings.channel = channelName;
    funscript.settings.trackName = TCodeChannelLookup::ToString(channelName);
    funscript.settings.lastActionIndex = -1;
    funscript.settings.nextActionIndex = 1;
    funscript.settings.atList = funscript.actions.keys();
    std::sort(funscript.settings.atList.begin(), funscript.settings.atList.end());
    funscript.settings.max = funscript.settings.atList.length() > 0 ? funscript.settings.atList.last() : -1;
    funscript.settings.min = 0;
    foreach(qint64 value, funscript.settings.atList)
    {
        if(value > 0)
        {
            funscript.settings.min = value;
            break;
        }
    }

    // Compute the scale center for each action: the midpoint of the turning points
    // (strict local min/max, plus the first and last points) bracketing that action in
    // time. The amplitude modifier scales each action around its own local center, so
    // each oscillation band expands/contracts independently of the others.
    funscript.settings.centerList.clear();
    int actionCount = funscript.settings.atList.length();
    if(actionCount == 0)
        return;
    QList<int> positions;
    positions.reserve(actionCount);
    foreach(qint64 at, funscript.settings.atList)
        positions.append(funscript.actions.value(at));
    if(actionCount == 1)
    {
        funscript.settings.centerList.append((double)positions.first());
        return;
    }
    QList<int> turning;
    turning.append(0);
    for(int i = 1; i < actionCount - 1; i++)
    {
        // A turning point is a strict local max (higher than both neighbors)
        // or a strict local min (lower than both neighbors). Flat runs (equal
        // positions) produce no turning points, so they scale as one band.
        bool isMax = positions[i] > positions[i-1] && positions[i] > positions[i+1];
        bool isMin = positions[i] < positions[i-1] && positions[i] < positions[i+1];
        if(isMax || isMin)
            turning.append(i);
    }
    turning.append(actionCount - 1);
    funscript.settings.centerList.reserve(actionCount);
    int t = 0;
    for(int i = 0; i < actionCount; i++)
    {
        // Advance t while the turning point after t is strictly before i, so a
        // point that is itself a turning point belongs to the band where it is
        // the right endpoint (the last point scales with the last band).
        while(t + 1 < turning.length() && turning.value(t + 1) < i)
            t++;
        int prevT = turning.value(t);
        int nextT = (t + 1 < turning.length()) ? turning.value(t + 1) : prevT;
        funscript.settings.centerList.append(((double)positions.value(prevT) + (double)positions.value(nextT)) / 2.0);
    }
}

bool FunscriptHandler::exists(const QString& path)
{
    return QFileInfo::exists(path);
}

const QList<Track> FunscriptHandler::getLoaded()
{
    return m_funscripts.keys();
}

// int m_totalActionsExecuted = 0;
int lastOffset = -1;
///
/// \brief FunscriptHandler::getPosition
/// This method finds the action to execute to move to the next point in the script.
/// This point is in the future so wehn the previous action has finished executing
/// over the interval of time, the next action will start
/// \param channelName the track you need to fine the position via the media time
/// \param at The current media time
/// \param offset Shift the time before or after the actual time.
/// negative values is before so the current time is 100 and you shift -10 then the time will be 90
/// \return nullptr if no action is ready to be executed
///
std::shared_ptr<FunscriptAction> FunscriptHandler::getPosition(const Track& channelName, const qint64& at, const int offset)
{
    QMutexLocker locker(&mutex);
    int offsetLocal =  offset ?: getOffSet();
    if(lastOffset != offsetLocal) {
        lastOffset = offsetLocal;
        LogHandler::Debug("FunscriptHandler::getPosition offset changed: "+ QString::number(offsetLocal));
    }
    qint64 millis = at + offsetLocal;
    if(!m_funscripts.contains(channelName))
        return nullptr;
    Funscript* funscript = &m_funscripts[channelName];
    auto atList = funscript->settings.atList;
    qint64 closestMillis = findClosest(millis, atList);
    if(closestMillis == -1)
        return nullptr;
    qint64 closestIndex = atList.indexOf(closestMillis);
    // We are still moving to the next funcript point.
    if(funscript->settings.lastActionIndex == closestIndex +1)
        return nullptr;
    // We are at the end of the funscript points.
    // if(destinationEnd(funscript, nextDestinationIndex))
    //     return nullptr;
    //LogHandler::Debug("nextAction: "+ QString::number(nextAction));
    //LogHandler::Debug("nextActionIndex: "+ QString::number(nextActionIndex));
//    LogHandler::Debug("nextMillis: "+ QString::number(nextMillis));
    if (millis >= closestMillis || !_firstActionExecuted)
    {
        // m_totalActionsExecuted++;
        // if(funscript->settings.lastActionIndex > -1)
        // {
        //     int actionIndexCounter = nextActionIndex - funscript->settings.lastActionIndex;
        //     if(actionIndexCounter > 1)
        //         LogHandler::Debug("Action skipped");
        //     else
        //     {
        //         LogHandler::Debug("Executing: " + QString::number(nextActionIndex) + " Total executed: "+QString::number(m_totalActionsExecuted));
        //         // LogHandler::Debug("Difference from last: " + QString::number(actionIndexCounter));
        //     }

        // }
        // if(nextAction != funscript->settings.nextActionIndex)
        // {
        //     LogHandler::Warn("Potential action skip nextActionIndex: "+ QString::number(funscript->settings.nextActionIndex) + ", closestIndex: "+ QString::number(closestIndex));
        //     LogHandler::Warn("at: " + QString::number(closestMillis) + ", pos: "+QString::number(funscript->actions.value(closestMillis)));
        // }
        // LogHandler::Debug("millis: "+ QString::number(millis));
        // LogHandler::Debug("closestMillis: "+ QString::number(closestMillis));
        // LogHandler::Debug("closestIndex: "+ QString::number(closestIndex));
        // LogHandler::Debug("lastActionIndex: "+ QString::number(funscript->settings.lastActionIndex));
        // LogHandler::Debug("lastActionAt: "+ QString::number(funscript->settings.lastActionAt));


        qint64 currentDestinationIndex = _firstActionExecuted ? closestIndex +1 : closestIndex;
        if(currentDestinationIndex >= atList.length())
            return nullptr; // Past the last point of the script
        qint64 nextIndex = destinationEnd(funscript, currentDestinationIndex + 1) ? -1 : currentDestinationIndex + 1;
        FunscriptActionSequence currentDestinationSequence;
        actionSequence(funscript, currentDestinationIndex, currentDestinationSequence);
        // The last point has no next point: it arrives at its own time.
        qint64 currentDestinationMillis = _firstActionExecuted ? atList[nextIndex > -1 ? nextIndex : currentDestinationIndex] : XMath::constrain(closestMillis, 1000, 2500);
        int currentDestinationPos = currentDestinationSequence.currentDestinationPos;
        int currentDestinationInterval = _firstActionExecuted ? currentDestinationSequence.currentDestinationInterval : closestMillis;
        funscript->settings.nextActionPos = currentDestinationSequence.nextDestinationPos;
        funscript->settings.nextActionAt = currentDestinationSequence.nextDestinationAt;
        funscript->settings.nextActionInterval = currentDestinationSequence.nextDestinationInterval;

        // LogHandler::Debug("currentDestinationIndex: "+ QString::number(currentDestinationIndex));
        // LogHandler::Debug("nextDestinationIndex: "+ QString::number(nextIndex));
        // LogHandler::Debug("currentDestinationInterval: "+ QString::number(currentDestinationInterval));
        // LogHandler::Debug("currentDestinationPos: "+ QString::number(currentDestinationPos));

        // Amplitude modifier: scale each action around its own local band center
        // (midpoint of the bracketing turning points, precomputed at load time).
        // 100% = script as-is, 0% = no oscillation (flat at the band center),
        // clamped to the funscript spec range 0-100.
        if(funscript->settings.modifier != 1 && currentDestinationIndex < funscript->settings.centerList.length())
        {
            int ogPos = currentDestinationPos;
            double center = funscript->settings.centerList.value((int)currentDestinationIndex);
            currentDestinationPos = XMath::constrain(qRound(center + (currentDestinationPos - center) * funscript->settings.modifier), 0, 100);
            if(funscript->settings.channel == Track::Stroke)
            {
                LogHandler::Debug(funscript->settings.trackName + " Modifier: "+QString::number(funscript->settings.modifier));
                LogHandler::Debug(funscript->settings.trackName + " pos: "+QString::number(ogPos));
                LogHandler::Debug(funscript->settings.trackName + " Modified pos: "+QString::number(currentDestinationPos));
            }
        }
        calculateSpeedModifier(currentDestinationInterval);

        FunscriptActionSequence nextDestinationSequence;
        funscript->settings.nextActionIndex = nextIndex;
        if(nextIndex > -1)
        {
            actionSequence(funscript, nextIndex, nextDestinationSequence);
            calculateSpeedModifier(funscript->settings.nextActionInterval);
        }

        std::shared_ptr<FunscriptAction> nextAction(new FunscriptAction {
            funscript->settings.trackName, // channel
            currentDestinationMillis, // at
            currentDestinationPos, // pos
            currentDestinationInterval, // interval
            currentDestinationSequence, // currentSequence
            nextDestinationSequence, // nextSequence
            currentDestinationIndex // index
        });
        //LogHandler::Debug("nextAction.speed: "+ QString::number(nextAction->speed));
        if(_firstActionExecuted)
        {
            funscript->settings.lastActionIndex = currentDestinationIndex;
            funscript->settings.lastActionInterval = currentDestinationInterval;
            funscript->settings.lastActionAt = currentDestinationMillis;
        }

        _firstActionExecuted = true;

        return nextAction;
    }
    return nullptr;
}


QByteArray FunscriptHandler::readFile(QString file)
{
    if (file.isEmpty())
    {
        LogHandler::Error("[FunscriptHandler::readFile] Loading funscript failed: Empty string" );
        return QByteArray();
    }
    LogHandler::Debug("Funscript load: "+file);
    QFile loadFile(file);
    if (!loadFile.open(QIODevice::ReadOnly)) {
        LogHandler::Error("[FunscriptHandler::readFile] Loading funscript failed: Couldn't open funscript file: "+file);
        return QByteArray();
    }

    //LogHandler::Debug("funscriptHandler->load "+QString::number((round(timer.nsecsElapsed()) / 1000000)));
    return loadFile.readAll();
}

QJsonObject FunscriptHandler::readJson(QByteArray data, QString file)
{
    if (data.isEmpty())
    {
        LogHandler::Error("[FunscriptHandler::readJson] Loading funscript failed: Empty byte array for file: " +file );
        return QJsonObject();
    }

    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(data, &error);

    if(doc.isNull()) {
        LogHandler::Error("[FunscriptHandler::readJson] Loading funscript JSON failed: " + error.errorString() + " for file: "+file);
        return QJsonObject();
    }
    return doc.object();
}

qint64 FunscriptHandler::findClosest(const qint64& value, const QList<qint64>& a)
{

    if(a.length() == 0)
        return -1;
    if(value < a[0])
    {
        return a[0];
    }
    if(value > a[a.length()-1])
    {
        return a[a.length()-1];
    }

    int lo = 0;
    int hi = a.length() - 1;

    while (lo <= hi)
    {
        int mid = (hi + lo) / 2;

        if (value < a[mid]) {
            hi = mid - 1;
        } else if (value > a[mid]) {
            lo = mid + 1;
        } else {
            return a[mid];
        }
    }
    // lo == hi + 1
    return (a[lo] - value) < (value - a[hi]) ? a[lo] : a[hi];
}

void FunscriptHandler::calculateSpeedModifier(int& interval)
{
    qreal speedmodifier = XMediaStateHandler::getPlaybackSpeed();
    if(speedmodifier > 0 && speedmodifier != 1.0)
    {
        LogHandler::Debug("interval before: "+ QString::number(interval));
        // Scale the action interval by 1/speed in both directions so the device
        // motion speed matches the requested playback rate. The previous "faster"
        // branch used interval*(2-speed) (non-linear, collapsing toward 0 near 2x)
        // and a "< 2.0" guard that disabled the modifier entirely at/above 2x.
        // Clamp to >=1ms so very high speeds can't zero out the interval.
        int scaled = (int)round(interval / speedmodifier);
        interval = scaled < 1 ? 1 : scaled;
        LogHandler::Debug("interval after: "+ QString::number(interval));
    }
}

///
/// \brief FunscriptHandler::actionSequence Gets the previous, current and next pos and at
/// \param funscript
/// \param destinationIndex
/// \param future
///
void FunscriptHandler::actionSequence(const Funscript* funscript, const int &destinationIndex, FunscriptActionSequence& seq)
{
    seq.lastDestinationPos = -1;
    seq.lastDestinationAt = -1;
    seq.lastDestinationInterval = -1;
    seq.currentDestinationPos = -1;
    seq.currentDestinationAt = -1;
    seq.currentDestinationInterval = -1;
    seq.nextDestinationPos = -1;
    seq.nextDestinationAt = -1;
    seq.nextDestinationInterval = -1;
    auto atList = funscript->settings.atList;
    auto actionsList = funscript->actions;
    int atAIndex = destinationIndex - 1;
    if(atAIndex > -1)
    {
        if(destinationEnd(funscript, atAIndex))
            return;
        seq.lastDestinationAt = atList.value(atAIndex);
        seq.lastDestinationPos = funClamp(actionsList.value(seq.lastDestinationAt));
        int atZIndex = atAIndex - 1;
        if(atZIndex > -1)
        {
            qint64 lastlastDestinationAt = atList.value(atZIndex);
            seq.lastDestinationInterval = seq.lastDestinationAt - lastlastDestinationAt;
        }
    }
    int atBIndex = atAIndex + 1;
    if(atBIndex > -1) // destinationIndex could be less than -1? Just in case...
    {
        if(destinationEnd(funscript, atBIndex))
            return;
        seq.currentDestinationAt = atList.value(atBIndex);
        seq.currentDestinationPos = funClamp(actionsList.value(seq.currentDestinationAt));
        seq.currentDestinationInterval = seq.lastDestinationAt > -1 ? seq.currentDestinationAt - seq.lastDestinationAt : -1;
    }

    int atCIndex = atBIndex + 1;
    if(atCIndex > -1)
    {
        if(destinationEnd(funscript, atCIndex))
            return;
        seq.nextDestinationAt = atList.value(atCIndex);
        seq.nextDestinationPos = funClamp(actionsList.value(seq.nextDestinationAt));
        seq.nextDestinationInterval = seq.currentDestinationAt > -1 ? seq.nextDestinationAt - seq.currentDestinationAt : -1;
    }
}

int FunscriptHandler::funClamp(int pos)
{
    return XMath::constrain(pos, 0, 100);
}

///
/// \brief FunscriptHandler::destinationEnd Checks if the index extends beyong the action list.
/// \param index
/// \return
///
bool FunscriptHandler::destinationEnd(const Funscript* funscript, const int& destinationIndex)
{
    return destinationIndex >= funscript->settings.atList.length();
}

//static

void FunscriptHandler::setInverted(const bool& value)
{
    QMutexLocker locker(&mutex);
    auto loaded = getLoaded();
    foreach (auto name, loaded) {
        m_funscripts[name].inverted = value;
    }
}

bool FunscriptHandler::getInverted(const Track& channelName)
{
    QMutexLocker locker(&mutex);
    return m_funscripts.contains(channelName) ? m_funscripts.value(channelName).inverted : false;
}

void FunscriptHandler::setInverted(const Track& channelName, const bool& value)
{
    QMutexLocker locker(&mutex);
    if(m_funscripts.contains(channelName)) {
        m_funscripts[channelName].inverted = value;
    }
}

void FunscriptHandler::setModifier(double percentage)
{
    QMutexLocker locker(&mutex);
    auto loaded = getLoaded();
    foreach (auto name, loaded) {
        m_funscripts[name].settings.modifier = percentage / 100.0;
    }
}

void FunscriptHandler::resetModifier()
{
    setModifier(1.0);
}


void FunscriptHandler::setModifier(const Track& channelName, double percentage)
{
    QMutexLocker locker(&mutex);
    if(m_funscripts.contains(channelName)) {
        m_funscripts[channelName].settings.modifier = percentage / 100.0;
    }
}

double FunscriptHandler::getModifier(const Track& channelName)
{
    QMutexLocker locker(&mutex);
    return m_funscripts.contains(channelName) ? m_funscripts.value(channelName).settings.modifier * 100.0 : 1;
}

void FunscriptHandler::updateMetadata(LibraryListItemMetaData258 value)
{
    setModifier(value.funscriptModifier);
    setScriptOffset(value.offset);
}

void FunscriptHandler::resetModifier(const Track& channelName)
{
    setModifier(channelName, 1.0);
}

int FunscriptHandler::getOffSet()
{
    return m_offset ?: m_globalOffset;
}

int FunscriptHandler::getScriptOffSet()
{
    return m_offset;
}

void FunscriptHandler::setScriptOffset(int value)
{
    m_offset = value;
}

void FunscriptHandler::setGlobalOffset(int value)
{
    m_globalOffset = value;
}

void FunscriptHandler::setGlobalOffsetWeb(int value)
{
    m_globalOffsetWeb = value;
}

int FunscriptHandler::getGlobalOffsetWeb()
{
    return m_globalOffsetWeb;
}

QList<ScriptInfo> FunscriptHandler::getSFMATracks(QString libraryItemMediaPath)
{
    QList<ScriptInfo> scriptInfos;
    QString scriptPath = XFileUtil::getPathNoExtension(libraryItemMediaPath) + ".funscript";
    QByteArray bytes = readFile(scriptPath);
    if(bytes.isEmpty())
        return scriptInfos;
    QJsonObject json = readJson(bytes, scriptPath);
    if(json.isEmpty())
        return scriptInfos;

    // scriptInfos.append({"Default", libraryItemMediaPathNoExt, scriptPath, TCodeChannelLookup::ToString(Track::Stroke), ScriptType::MAIN, ScriptContainerType::BASE, "" });
    if(!json[m_sfmaJSONObjectName].isNull())
    {
        QString libraryItemMediaNameNoExt = XFileUtil::getNameNoExtension(libraryItemMediaPath);
        auto jsonTracks = json[m_sfmaJSONObjectName].toObject();
        auto channels = TCodeChannelLookup::getChannels();
        foreach(QString channelName, channels)
        {
            ChannelModel33* channel = TCodeChannelLookup::getChannel(channelName);
            if(channel->Type == ChannelType::HalfOscillate || channel->track == Track::Stroke)
                continue;
            if(jsonTracks.contains(channel->trackName)) {
                scriptInfos.append({libraryItemMediaNameNoExt, libraryItemMediaNameNoExt, scriptPath, channel->trackName, ScriptType::MAIN, ScriptContainerType::SFMA, "" });
            }
        }
    }
    return scriptInfos;
}

bool FunscriptHandler::isSFMA(QString libraryItemMediaPath)
{
    QString scriptPath = XFileUtil::getPathNoExtension(libraryItemMediaPath) + ".funscript";
    QByteArray bytes = readFile(scriptPath);
    if(bytes.isEmpty())
        return false;
    QJsonObject json = readJson(bytes, scriptPath);
    if(json.isEmpty() || json[m_sfmaJSONObjectName].isNull())
        return false;

    auto jsonTracks = json[m_sfmaJSONObjectName].toObject();
    auto channels = TCodeChannelLookup::getChannels();
    foreach(QString channelName, channels)
    {
        ChannelModel33* channel = TCodeChannelLookup::getChannel(channelName);
        if(channel->Type == ChannelType::HalfOscillate || channel->track == Track::Stroke)
            continue;
        if(jsonTracks.contains(channel->trackName))
            return true;
    }
    return false;
}

bool FunscriptHandler::isMFS(QString libraryItemMediaPath)
{
    QString libraryItemMediaPathNoExt = XFileUtil::getPathNoExtension(libraryItemMediaPath);
    auto channels = TCodeChannelLookup::getChannels();
    foreach(QString channelName, channels)
    {
        ChannelModel33* channel = TCodeChannelLookup::getChannel(channelName);
        if(channel->Type == ChannelType::HalfOscillate || channel->track == Track::Stroke || channel->trackName.isEmpty() || libraryItemMediaPath.endsWith("."+channel->trackName+".funscript"))
            continue;
        if(QFileInfo::exists(libraryItemMediaPathNoExt+"."+channel->trackName+".funscript")) {
            return true;
        }
    }
    return false;
}

///
/// \brief FunscriptHandler::getMFSTracks Searches all funscripts in the libraryItemMediaPath directore for scripts matching MFS standard.
/// \param libraryItemMediaPath
/// \param scriptPath
/// \return A list of script info objects to the found scripts
///
QList<ScriptInfo> FunscriptHandler::getMFSTracks(QString libraryItemMediaPath)
{
    QList<ScriptInfo> scriptInfos;
    QString libraryItemMediaPathNoExt = XFileUtil::getPathNoExtension(libraryItemMediaPath);
    auto channels = TCodeChannelLookup::getChannels();
    foreach(QString channelName, channels)
    {
        ChannelModel33* channel = TCodeChannelLookup::getChannel(channelName);
        if(channel->Type == ChannelType::HalfOscillate || channel->track == Track::Stroke || channel->trackName.isEmpty() || libraryItemMediaPath.endsWith("."+channel->trackName+".funscript"))
            continue;
        auto scriptPath = libraryItemMediaPathNoExt+"."+channel->trackName+".funscript";
        if(QFileInfo::exists(scriptPath)) {
            scriptInfos.append({libraryItemMediaPathNoExt, libraryItemMediaPathNoExt, scriptPath, channel->trackName, ScriptType::MAIN, ScriptContainerType::MFS, "" });
        }
    }
    return scriptInfos;
}
