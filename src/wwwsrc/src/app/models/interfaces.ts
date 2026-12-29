import { ConnectionInterface, 
        NetworkProtocol, 
        ConnectionStatus, 
        ChannelDimension, 
        ChannelType, 
        ChannelTimeType, 
        MediaType, 
        ScriptType, 
        ScriptContainerType,
        ThumbState, 
        FormControlType, 
        SettingProfile, 
        Track } from './enums';

// When adding dates, make sure to add it to utils.ts convertMediaItemDates
// As well for websocket transmition 
export interface MediaItem {
    id: string;
    type: MediaType;
    name: string;
    displayName: string;
    path: string;
    relativePath: string;
    subtitle: string;
    subtitleRelative: string;
    script: string;
    scriptNoExtensionRelativePath: string;
    thumb: string;
    relativeThumb: string;
    thumbSize: number;
    duration?: number;
    modifiedDate: Date;
    isMFS: boolean;
    tooltip: string;
    hasScript: boolean;
    thumbState: ThumbState;
    thumbFileLoading: string;
    thumbFileLoadingCurrent: string;
    thumbFileError: string;
    thumbFileUnknown: string;
    thumbFileExists: boolean;
    thumbVersion?: number;
    loaded: boolean;
    playing: boolean;
    managedThumb: boolean;
    // True when the thumb file contains animation (GIF, animated WebP, ...)
    animatedThumb: boolean;
    metaData: MediaItemMetaData;
}

// When adding dates, make sure to add it to utils.ts convertMediaItemDates
// As well for websocket transmition 
export interface MediaItemMetaData {
    id: string;
    key: string;
    libraryItemPath: string;
    watched: boolean;
    lastPlayPosition: string; // long
    lastLoopEnabled: boolean;
    lastLoopStart: string; // long
    lastLoopEnd: string; // long
    offset: number;
    moneyShotMillis: string; // long
    moneyShotSecs: number;
    funscriptModifier: number;
    rating: number;
    toolTip: string;
    subtitle: string;
    creator: string;
    isMFS: boolean;
    isSFMA: boolean;
    hasAlternate: boolean;
    dateAdded: Date;
    thumbExtractError: string;
    bookmarks: Bookmark[];
    tags: string[];
    MFSScripts: string[];
    MFSTracks: string[];
    scripts: ScriptInfo[];
}

export interface ChannelInfo {
    channel: string;
    friendlyName: string;
}

export interface AvailableChannels {
    [name: string]: ChannelModel;
}

export interface ChannelModel {
    // track: Track ;
    // channelName: string;
    // channel: string;
    // min: number;
    // mid: number;
    // max: number;
    // userMin: number;
    // userMid: number;
    // userMax: number;
    // dimension: ChannelDimension;
    // type: ChannelType;
    // trackName: string;
    // multiplierEnabled: boolean;
    // speedEnabled: boolean;
    // speedRandom: boolean;
    // speedValue: number;
    // funscriptInverted: boolean;
    // gamepadInverted: boolean;
    // linkToRelatedMFS: boolean;
    // relatedChannel: string;
    // offset: number;
    // gradient: boolean;
    // linkedInverted: boolean;

    axisName: string;
    channel: string;
    dimension: number;
    friendlyName: string;
    funscriptInverted: boolean;
    gamepadInverted: boolean;
    gradient: boolean;
    linkToRelatedMFS: boolean;
    linkedInverted: boolean;
    max: number;
    mid: number;
    min: number;
    multiplierEnabled: boolean;
    offset: number;
    relatedChannel: string;
    speedEnabled: boolean;
    speedRandom: boolean;
    speedValue: number;
    track: number;
    trackName: string;
    type: number;
    userMax: number;
    userMid: number;
    userMin: number;
}

export interface RemoteUserSettings {
    os: string;
    xteVersion: string;
    xteBuildTimeStamp: string;
    xteCommit: string;
    xteCommitDate: string;
    webSocketServerPort: number;
    connection: ConnectionInfo;
    hasLaunchPass: boolean;
    hasWebPass: boolean;
    allTags: string[];
    userTags: string[];
    smartTags: string[];
    settings: Setting[];
    args: string[];
    // availableChannels: AvailableChannels;
    // selectedChannelProfile: string;
    // allChannelProfileNames: string[];
    // availableChannelsArray?: ChannelModel[];
    // Pending tag changes, applied on save
    tagsToAdd?: string[];
    tagsToRemove?: string[];
    smartTagsToAdd?: string[];
    smartTagsToRemove?: string[];
}


export interface ServerChannels {
    availableChannels: AvailableChannels;
    selectedChannelProfile: string;
    allChannelProfileNames: string[];
    multiplierEnabled: boolean;
    availableChannelsArray?: ChannelModel[];
}

export interface TCodeCommand {
    name: string;
    command: string;
    hidden: boolean;
}

export interface ActiveSession {
    id: string;
    lastAccessed: string;
    expire: string;
    current: boolean;
}

export interface ConnectionInfo {
    input: ConnectionInputInfo;
    output: ConnectionOutputInfo;
}

export interface ConnectionInputInfo {
    selectedDevice: ConnectionInterface;
    gamePadEnabled: boolean;
    deoAddress: string;
    deoPort: string;
}

export interface ConnectionOutputInfo {
    selectedDevice: ConnectionInterface;
    networkAddress: string;
    networkPort: string;
    networkProtocol: NetworkProtocol;
    serialPort: string;
}

export interface Setting {
    key: string;
    label: string;
    description: string;
    type: FormControlType;
    group: string;
    value: any;
    profile: SettingProfile;
    internal?: boolean;
    requiresRestart?: boolean;
    status?: string;
    options?: { key: string; value: string }[];
}

export interface AllSettings {
    settings: Setting[];
}

export interface DeviceState {
    type: ConnectionInterface;
    status: ConnectionStatus;
    address?: string;
}

export interface WebSocketMessage {
    command: string;
    message?: any;
}

export interface ChannelStatus {
    channel: string;
    value: number;
    time: number;
    timeType: ChannelTimeType;
    type: ChannelType;
}

export interface ProfileInfo {
    name: string;
    channels: ChannelInfo[];
}

export interface BrowserInfo {
    userAgent: string;
    isDeo: boolean;
    isHereSphere: boolean;
    isMobile: boolean;
}

export interface Bookmark {
    name: string;
    time: string;// long
    channelProfile: string;
}

export interface FunscriptBookmark {
    name: string;
    time: string; // long
}

export interface FunscriptChapter {
    name: string;
    startTime: string; // long
    endTime: string; // long
}

export interface FunscriptMetadata {
    creator: string;
    original_name: string;
    url: string;
    url_video: string;
    tags: string[];
    performers: string[];
    paid: boolean;
    hasPaid: boolean;
    comment: string;
    original_total_duration_ms: string; // long
    bookmarks: FunscriptBookmark[];
    chapters: FunscriptChapter[];
}

export interface ScriptInfo {
    ///
    /// \brief name User friendly name
    ///
    name: string;
    ///
    /// \brief filename Base file name without the path no extension
    ///
    filename: string;
    ///
    /// \brief path Full path to file
    ///
    path: string;
    ///
    /// \brief track Mfs track is exists. Empty otherwise
    ///
    track: string;
    type: ScriptType;
    containerType: ScriptContainerType;
    containerTypeName: string;
    ///
    /// \brief version Funscript version from the script file. Empty if not present
    ///
    version: string;
    ///
    /// \brief inverted True if the script is marked as inverted
    ///
    inverted: boolean;
    ///
    /// \brief hasInverted True if the inverted property exists in the script file
    ///
    hasInverted: boolean;
    ///
    /// \brief metadata Funscript metadata from the script file
    ///
    metadata: FunscriptMetadata;
    ///
    /// \brief hasMetadata True if the metadata object exists in the script file
    ///
    hasMetadata: boolean;
}

export interface XTPWebMediaState {
    path: string | undefined;
    playing: boolean;
    currentTime: number;
    duration: number;
    playbackSpeed: number;
    // Set on the stop/clear notification so the backend resets its funscript
    // search state (SyncHandler::searchForFunscript reacts to packet.stopped).
    // Without it, replaying the same media item is deduplicated away and the
    // heat map is never regenerated.
    stopped?: boolean;
}