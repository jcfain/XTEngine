import { Injectable } from '@angular/core';
import { BehaviorSubject, debounceTime, distinctUntilChanged, firstValueFrom, Observable, Subject, throttleTime } from 'rxjs';
import { WebsocketService } from './websocket.service';
import { AppStateService } from './app-state.service';
import { MediaType } from '../models/enums';
import { MediaItem, XTPWebMediaState } from '../models/interfaces';
import { LocalSettingsService } from './local-settings.service';
import { HttpClient } from '@angular/common/http';
import { MessageHandlerService } from './message-handler.service';
import { SettingsService } from './settings.service';
import { getMediaThumbPath } from '../utils/utils';
import { MseTranscodeService } from './mse-transcode.service';

@Injectable({
  providedIn: 'root'
})
export class VideoService {
  private volumeSubject = new BehaviorSubject<number>(0.5);
  volume$: Observable<number> = this.volumeSubject.asObservable();

  private isPlayingSubject = new BehaviorSubject<boolean>(false);
  isPlaying$: Observable<boolean> = this.isPlayingSubject.asObservable();

  private isPausedSubject = new BehaviorSubject<boolean>(false);
  isPaused$: Observable<boolean> = this.isPausedSubject.asObservable();

  private isFullScreenSubject = new BehaviorSubject<boolean>(false);
  isFullScreen$: Observable<boolean> = this.isFullScreenSubject.asObservable();

  private controlsVisibleSubject = new BehaviorSubject<boolean>(false);
  controlsVisible$: Observable<boolean> = this.controlsVisibleSubject.asObservable();
  // Full screen media sheet: an explicit on/off state the user drives with the
  // sheet gestures (wheel / mouse drag / touch drag) and Esc. Unlike the
  // controls it does NOT auto-hide - it stays open until closed, and covers
  // the whole video (including the controls) while open.
  private mediaSheetVisibleSubject = new BehaviorSubject<boolean>(false);
  mediaSheetVisible$: Observable<boolean> = this.mediaSheetVisibleSubject.asObservable();
  private videoVisibleSubject = new BehaviorSubject<boolean>(false);
  videoVisible$: Observable<boolean> = this.videoVisibleSubject.asObservable();

  private playingMediaItemSubject = new BehaviorSubject<MediaItem | null>(null);
  playingMediaItem$: Observable<MediaItem | null> = this.playingMediaItemSubject.asObservable();

  private playingMediaItemPositionSubject = new BehaviorSubject<number | null>(null);
  playingMediaItemPosition$: Observable<number | null> = this.playingMediaItemPositionSubject.asObservable();

  private controlsHideDebounceSubject = new Subject<void>();
  // controlsVisibleDebounce$: Observable<boolean> = this.controlsVisibleDebounceSubject.asObservable();

  private videoNode: HTMLVideoElement | null = null;
  // Number of active "keep controls visible" sources (e.g. the controls pin).
  // The controls auto-hide only when the last source releases, so overlapping
  // sources can't cancel each other out.
  private keepAliveCount = 0;
  // iOS Safari has no element full screen API - full screen is faked with
  // CSS (see enterFakeFullScreen) and tracked with this flag.
  private fakeFullScreen = false;
  private externalStreaming = false;
  // Tab/window that plays the media in external streaming mode. It is kept
  // open and navigated for subsequent videos so that auto-advance (which has
  // no user gesture) is not blocked by the pop-up blocker.
  private externalPlayerWindow: Window | null = null;
  private isMuted = false;
  // Server-side transcode fallback state. When the browser cannot play a file
  // as video - either because it cannot decode it at all (the element fires
  // `error`) or because it decodes only the audio track and reports success -
  // the same item is retried once through the server's H.264/AAC transcoder
  // (/transcode/<path>, see HttpHandler::handleTranscodeStream).
  // transcodeFallbackAttempted makes sure the fallback is only tried once per
  // item so a failing transcode cannot loop; the two handler fields let the
  // listeners be removed again.
  private transcodeFallbackAttempted = false;
  private transcodeFallbackHandler: (() => void) | null = null;
  private transcodeMetadataHandler: (() => void) | null = null;
  // One-shot listener on the transcode <source>/video for the case where the
  // server transcode itself fails (501 disabled / no ffmpeg, 404, network). The
  // regular fallback listeners are already detached by then, so without this the
  // failure would be silent. See reportTranscodeFailure.
  private transcodeFailureHandler: (() => void) | null = null;
  // Set when the server transcode fallback itself fails (e.g. server-side
  // transcoding is disabled, or ffmpeg is missing), so a player can surface a
  // visible notification instead of the video silently never starting. Cleared
  // whenever a new item starts playing (see playVideo).
  private transcodeFailedSubject = new BehaviorSubject<string | null>(null);
  transcodeFailed$: Observable<string | null> = this.transcodeFailedSubject.asObservable();
  // True while the element is playing a server transcode (/transcode/<path>).
  // A transcode is a forward-only pipe (chunked, no HTTP Range), so the browser
  // cannot seek it by setting video.currentTime - Chromium turns that into a
  // runaway playhead. onSeek restarts the stream at the requested position
  // instead (see restartTranscodeAt). Reset for every new item (playVideo) and
  // when the video is cleared.
  private playingViaTranscoder = false;
  // True while the server transcode is being played through Media Source
  // Extensions (the Safari-only path, see MseTranscodeService). Distinct from
  // playingViaTranscoder (which is true for BOTH transcode modes) so the seek
  // path knows to rebuild the MediaSource instead of swapping a <source> node.
  // Reset for every new item (playVideo) and when the video is cleared.
  private playingViaMse = false;
  // Position (seconds) the current transcode stream was restarted at. The
  // stream's own timestamps always start at 0 (ffmpeg -ss restarts them - see
  // Transcoder::buildTranscodeArgs), so every position the player shows or
  // reports is video.currentTime + this offset. 0 for direct playback and for
  // the first, unseeked transcode load.
  private transcodeStartOffsetSecs = 0;
  // Duration (seconds) of the item currently playing, as probed by the server,
  // and the relativePath it belongs to. Only consulted when the element itself
  // cannot report a duration - see effectiveDuration.
  private probedDurationSecs = 0;
  private probedDurationKey = '';
  private probedDurationRequest: Promise<number> | null = null;

  constructor(
    private http: HttpClient,
    private localSettingsService: LocalSettingsService,
    private websocketService: WebsocketService,
    private settingsService: SettingsService,
    private mseTranscodeService: MseTranscodeService
  ) {
    this.controlsHideDebounceSubject.pipe(
      debounceTime(3000))
      .subscribe(() => {
        // While any keep-alive source is active (e.g. the controls pin) the
        // controls stay visible; the countdown restarts when the last source
        // releases.
        if (this.keepAliveCount === 0)
          this.controlsVisibleSubject.next(false);
      });
    // Time-sync: send at most once per second. This is driven by the
    // timeupdate event (via onPositionChange -> playingMediaItemPosition$),
    // matching the old project's onVideoTimeUpdate behaviour.
    this.playingMediaItemPosition$.pipe(
      throttleTime(1000, undefined, { leading: true, trailing: true })
    ).subscribe(v => {
      this.sendMediaState();
    });
    this.localSettingsService.externalStreaming$.subscribe(v => {
      this.externalStreaming = v;
    });
    this.localSettingsService.mute$.subscribe(v => {
      this.isMuted = v;
    });
    // Keep isFullScreen$ in sync with the browser at all times. The
    // component-level fullscreenchange handler only fires while the video
    // player's template is listening; a document-level listener catches
    // every transition (including ones the UI didn't initiate) so the media
    // list overlay state can never get stuck out of sync.
    document.addEventListener('fullscreenchange', () => {
      if (!this.fakeFullScreen) {
        this.isFullScreenSubject.next(!!document.fullscreenElement);
      }
    });
    // The media sheet only exists in full screen - close it when full screen
    // exits (via the UI, the phone back button, or the system edge gesture).
    this.isFullScreen$.subscribe(v => {
      if (!v) {
        this.mediaSheetVisibleSubject.next(false);
      }
    });
  }

  postMediaState(state: XTPWebMediaState): Observable<any> {
    return this.http.post<any>(`/xtpweb`, state);
  }

  setVideoNode(node: HTMLVideoElement | null): void {
    this.videoNode = node;
  }

  get video(): HTMLVideoElement | null {
    return this.videoNode;
  }

  get playingMediaItem(): MediaItem | null {
    return this.playingMediaItemSubject.value;
  }

  set playingMediaItem(value: MediaItem | null)  {
    if(value == null)
      return;
    if(this.isItemPlaying(value))
      this.playingMediaItemSubject.next(value);
  }

  // set playingMediaItem(item: MediaItem | null) {
  //     this.playingMediaItemSubject.next(item);
  // }

  get currentPosition(): number {
    return this.playingMediaItemPositionSubject.value || 0;
  }

  get volume(): number {
    return this.volumeSubject.value;
  }

  get isPlaying(): boolean {
    return this.isPlayingSubject.value;
  }

  get isPaused(): boolean {
    return this.isPausedSubject.value;
  }

  get isFullScreen(): boolean {
    return this.isFullScreenSubject.value;
  }

  get controlsVisible(): boolean {
    return this.controlsVisibleSubject.value;
  }

  get mediaSheetVisible(): boolean {
    return this.mediaSheetVisibleSubject.value;
  }

  get videoVisible(): boolean {
    return this.videoVisibleSubject.value;
  }
  private set videoVisible(v: boolean) {
    this.videoVisibleSubject.next(v);
  }

  playVideo(item: MediaItem): void {
    if (this.playingMediaItem?.id === item.id) {
      return;
    }

    // if (this.playingMediaItem) {
    //   this.clearVideo();
    // }

    if (item.type === MediaType.ExternalType) {
      console.warn('Cannot play external media items from this interface.');
      return;
    }

    this.playingMediaItemSubject.next(item);

    // Handle subtitles
    if (item.subtitle) {
      const video = this.video;
      if (video) {
        const tracks = video.querySelectorAll('track');
        let track: HTMLTrackElement;
        if (!tracks.length) {
          track = document.createElement('track');
          track.default = true;
          video.appendChild(track);
        } else {
          track = tracks[0] as HTMLTrackElement;
        }
        if (item.subtitle.endsWith('vtt')) {
          track.src = '/media' + item.subtitleRelative;
        }
      }
    }

    // External streaming
    if (this.externalStreaming) {
      this.openExternalMedia('/media' + item.relativePath);
      return;
    }

    // Setup video source. If the browser cannot play this file's codec (HEVC
    // video, DTS audio, ...) the element fires `error`; attachTranscodeFallback
    // then retries the same item through the server-side H.264/AAC transcoder.
    this.transcodeFallbackAttempted = false;
    this.playingViaTranscoder = false;
    this.playingViaMse = false;
    // Tear down any Safari MSE session from a previous item before setting the
    // new direct source (the MSE service drives video.src; a stale session
    // would otherwise keep the old MediaSource / fetch alive).
    this.mseTranscodeService.stop();
    this.transcodeStartOffsetSecs = 0;
    this.transcodeFailedSubject.next(null);
    this.probedDurationSecs = 0;
    this.probedDurationKey = '';
    this.probedDurationRequest = null;
    this.setVideoSource('/media' + item.relativePath);
    this.attachTranscodeFallback(item);
    // this.setVideoTitle(item.name);
    // Versioned (cache-busted) animated thumb - the browser may show only the
    // first frame of an animated poster, but the URL is always the current one.
    this.setPoster(getMediaThumbPath(item));
    this.loadVideo();
    this.showVideo();

    // A new media item has started: reset the paused flag so the reported
    // state is "playing", then notify the backend immediately. (The
    // per-second updates are driven by the timeupdate event.)
    this.isPausedSubject.next(false);
    this.sendMediaState();
  }

  // Opens the media in the external player. The first video opens a new tab
  // (triggered by a user gesture); subsequent videos navigate the same tab so
  // they work without a gesture (auto-advance). If the user closed the tab,
  // fall back to opening a new one.
  openExternalMedia(url: string): void {
    if (this.externalPlayerWindow && !this.externalPlayerWindow.closed) {
      this.externalPlayerWindow.location.href = url;
    } else {
      this.externalPlayerWindow = window.open(url);
    }
  }

  clearVideo(): void {
    this.playingViaTranscoder = false;
    this.playingViaMse = false;
    this.mseTranscodeService.stop();
    this.transcodeStartOffsetSecs = 0;
    this.websocketService.sendStopMedia();
    this.pause();
    this.removeVideoSource();
    // this.clearTitle();
    this.clearPoster();
    this.loadVideo();

    const playing = this.playingMediaItem;
    if (playing) {
      playing.playing = false;
      (playing as any).stopped = true;
      // Clear the item BEFORE notifying the backend: sendMediaState() reports
      // the "nothing playing" state (with the stopped flag) only once
      // playingMediaItem is null - otherwise it would post the stale item's
      // path with a zero duration, which the backend ignores. The stopped
      // flag makes SyncHandler reset its funscript search state (and cancel
      // the sync loop) so that replaying this same item re-runs the search -
      // which is what regenerates the heat map. See
      // SyncHandler::searchForFunscript (packet.stopped).
      this.playingMediaItemSubject.next(null);
    }
    this.sendMediaState();
  }
  stopVideo(): void {
    this.clearVideo();
    this.hideControls();
    this.exitFullscreen();
    this.hideVideo();
  }

  onSetVolume(value: number): void {
    this.localSettingsService.setVolume(value);
  }

  volumeUp(): void {
    const current = this.volume;
    const next = Math.min(current + 0.05, 1.0);
    this.onSetVolume(next);
  }

  volumeDown(): void {
    const current = this.volume;
    const next = Math.max(current - 0.05, 0.0);
    this.onSetVolume(next);
  }

  toggleMute(): void {
    this.setMute(!this.isMuted);
  }

  setMute(isMuted: boolean) {
    this.localSettingsService.setMute(isMuted);
  }

  togglePause(): void {
    if (this.videoNode && this.isMediaItemPlaying()) {
      if (this.videoNode.paused || this.videoNode.ended) {
        this.unpause();
      } else {
        this.pause();
      }
    }
  }

  setPlayRate(value: number): void {
    if (this.videoNode) {
      this.videoNode.playbackRate = value;
    }
    this.websocketService.sendPlaybackRate(value);
  }

  resetPlayRate(): void {
    if (this.videoNode) {
      this.videoNode.playbackRate = 1;
    }
  }

  toggleFullScreen(): void {
    const videoContainer = document.getElementById('video-container');
    if (!videoContainer) return;
    if (document.fullscreenElement) {
      this.exitFullscreen(videoContainer);
    } else if (this.fakeFullScreen) {
      this.exitFakeFullScreen(videoContainer);
    } else if (videoContainer.requestFullscreen) {
      videoContainer.requestFullscreen().then(() => {
        // Trust the browser state over the promise - on some mobile browsers
        // the promise resolves but the element is not (yet) reported as the
        // fullscreen element, which left the media list overlay hidden.
        this.isFullScreenSubject.next(!!document.fullscreenElement);
        // Show the controls (and with them the media list overlay) right
        // after entering full screen - on touch devices nothing else resets
        // the auto-hide countdown, so without this the overlay would slide
        // away 3s later and appear to never have shown.
        this.showControls();
      }, (err) => {
        console.warn('[VideoService] requestFullscreen failed:', err);
        this.isFullScreenSubject.next(false);
      });
    } else {
      // iOS Safari has no element full screen API - fake it with CSS
      this.enterFakeFullScreen(videoContainer);
    }
  }

  exitFullscreen(videoContainer?: HTMLElement | null): void {
    if(!this.isFullScreenSubject.value)
      return;
    if (!videoContainer)
      videoContainer = document.getElementById('video-container');
    if (!videoContainer) return;
    if (document.fullscreenElement) {
      document.exitFullscreen().then(() => {
        this.isFullScreenSubject.next(false);
      });
    } else if (this.fakeFullScreen) {
      this.exitFakeFullScreen(videoContainer);
    }
  }

  private enterFakeFullScreen(videoContainer: HTMLElement): void {
    videoContainer.classList.add('video-container-fake-fullscreen');
    this.fakeFullScreen = true;
    this.isFullScreenSubject.next(true);
    this.showControls();
  }

  private exitFakeFullScreen(videoContainer: HTMLElement): void {
    videoContainer.classList.remove('video-container-fake-fullscreen');
    this.fakeFullScreen = false;
    this.isFullScreenSubject.next(false);
  }

  /** One keep-alive source starts wanting the controls visible. */
  assertControlsAlive(): void {
    this.keepAliveCount++;
    this.showControls();
  }

  /**
   * One keep-alive source stops wanting the controls visible. The controls
   * only (start to) hide when the last source releases.
   */
  releaseControlsKeepAlive(): void {
    this.keepAliveCount = Math.max(0, this.keepAliveCount - 1);
    if (this.keepAliveCount === 0) {
      this.hideControlsDebounce();
    }
  }

  showControls(forceVisible = false): void {
    // The media sheet covers the whole video (controls included) - the
    // controls stay hidden while it is open and return to normal auto-hide
    // behaviour when it closes.
    if (this.mediaSheetVisibleSubject.value) {
      return;
    }
    if (forceVisible) {
      this.assertControlsAlive();
    }
    if (!this.controlsVisibleSubject.value) {
      this.controlsVisibleSubject.next(true);
    }
    this.controlsHideDebounceSubject.next();
  }

  hideControls(forceHide = false): void {
    if (forceHide) {
      this.releaseControlsKeepAlive();
    }
    if (this.keepAliveCount > 0) return;
    this.controlsVisibleSubject.next(false);
  }

  hideControlsDebounce(forceHide = false): void {
    if (forceHide) {
      this.releaseControlsKeepAlive();
    }
    if (this.keepAliveCount > 0) return;
    this.controlsHideDebounceSubject.next();
  }

  /** Open the full screen media sheet (no-op if already open). */
  openMediaSheet(): void {
    if (!this.mediaSheetVisibleSubject.value) {
      this.mediaSheetVisibleSubject.next(true);
      // The sheet covers the whole video, so hide the controls while it is
      // open (showControls is suppressed until the sheet closes).
      this.hideControls();
    }
  }

  /** Close the full screen media sheet (no-op if already closed). */
  closeMediaSheet(): void {
    if (this.mediaSheetVisibleSubject.value) {
      this.mediaSheetVisibleSubject.next(false);
    }
  }

  toggleMediaSheet(): void {
    this.mediaSheetVisibleSubject.next(!this.mediaSheetVisibleSubject.value);
  }

  onPlay(): void {
    this.isPlayingSubject.next(true);
    this.isPausedSubject.next(false);
    this.sendMediaState();
  }

  onPause(): void {
    this.isPausedSubject.next(true);
    this.sendMediaState();
  }

  onVolumeChange(value: number): void {
    this.onSetVolume(value);
  }

  // toggleMute(isMuted?: boolean): void {
  //   if (this.videoNode) {
  //     this.videoNode.muted = isMuted || !this.videoNode.muted;
  //     let volume = 0;
  //     if (this.videoNode.muted) {
  //       this.videoNode.dataset['volume'] = String(this.videoNode.volume);
  //     } else {
  //       volume = parseFloat(this.videoNode.dataset['volume'] || '0.5');
  //     }
  //   }
  // }

  // onToggleMute(isMuted: boolean): void {
  //   // if (this.videoNode) {
  //   //   this.toggleMute(isMuted);
  //     this.localSettingsService.setMute(isMuted);
  //   // }
  // }

  onFullScreenChange(): void {
    const isFs = !!document.fullscreenElement || this.fakeFullScreen;
    this.isFullScreenSubject.next(isFs);
  }

  setVideoSource(url: string): void {
    this.removeVideoSource();
    if (this.videoNode) {
      const source = document.createElement('source');
      source.id = 'videoSourceNode';
      source.src = url;
      this.videoNode.appendChild(source);
    }
  }

  /**
   * URL of the server-side H.264/AAC transcode of `item`. Same relative path as
   * the /media URL, so the server resolves it through the media library exactly
   * like the direct URL (see HttpHandler::handleTranscodeStream).
   *
   * `startSecs` > 0 makes the server start the transcode at that position of
   * the source (-ss before -i). This is how seeking works on the transcode:
   * the pipe is forward-only, so a seek restarts the stream at the requested
   * position instead of setting video.currentTime (see restartTranscodeAt).
   */
  getTranscodeUrl(item: MediaItem, startSecs = 0): string {
    const url = '/transcode' + item.relativePath;
    return startSecs > 0 ? `${url}?start=${startSecs.toFixed(3)}` : url;
  }

  /**
   * Duration of the currently playing media in seconds, as far as it is known.
   * 0 when it is not known at all.
   *
   * video.duration is the normal source, but a server transcode is an
   * exception: it is a fragmented MP4 streamed live, and its muxer cannot seek
   * back to patch the mvhd duration once the fragments are flowing (see
   * Transcoder::probeDuration). The element then reports 0 or Infinity - or,
   * worse, a finite but meaningless span of the fragments received so far (a
   * couple of seconds right after the stream starts, growing as more arrive).
   * Any of those makes the timeline, the heat map line and the position
   * reporting scale against the wrong number, so for a transcode the
   * server-probed duration is used instead. Callers must not use
   * video.duration directly.
   */
  get effectiveDuration(): number {
    // While the element plays the transcoder's pipe its duration is never the
    // media's duration (see above), so the probed value is the only
    // authoritative one - even when video.duration happens to be finite.
    if (this.playingViaTranscoder) {
      return this.probedDurationSecs;
    }
    const d = this.videoNode ? this.videoNode.duration : 0;
    if (isFinite(d) && d > 0) {
      return d;
    }
    return this.probedDurationSecs;
  }

  /**
   * Seconds to add to video.currentTime to get the true playback position.
   *
   * 0 for direct playback. For a server transcode that has been seeked, the
   * position the stream was restarted at: the restarted stream's timestamps
   * start at 0 again, so the raw currentTime understates the position by this
   * offset. Players must add it to whatever they read from video.currentTime
   * (clock, slider, heat map line, position reports).
   */
  get positionOffsetSecs(): number {
    return this.transcodeStartOffsetSecs;
  }

  /**
   * Asks the server for the duration of `item` and remembers it.
   *
   * Needed because a transcode stream cannot carry its own duration (see
   * effectiveDuration). Resolves to the duration in seconds, or 0 when the
   * server cannot determine it - callers treat 0 as "leave the timeline alone"
   * rather than showing a wrong number.
   */
  getProbedDuration(item: MediaItem): Promise<number> {
    if (this.probedDurationKey === item.relativePath) {
      // Already probed this exact item: reuse the answer, or join the request
      // that is already in flight. Callers can arrive within milliseconds of
      // each other (the transcode fallback and the component's metadata
      // handler both ask), and a probe spawns a server-side process.
      if (this.probedDurationSecs > 0) {
        return Promise.resolve(this.probedDurationSecs);
      }
      if (this.probedDurationRequest) {
        return this.probedDurationRequest;
      }
    }
    this.probedDurationKey = item.relativePath;
    this.probedDurationRequest = firstValueFrom(
      this.http.get<{ duration: number }>('/transcodeduration' + item.relativePath)
    ).then(response => {
      const secs = response?.duration ?? 0;
      if (secs > 0) {
        this.probedDurationSecs = secs;
      }
      return secs;
    }).catch(err => {
      console.warn('[VideoService] could not determine the duration of "' + item.name + '":', err);
      // Forget the key so a later attempt can retry a probe that failed for a
      // transient reason. A probe that SUCCEEDED and still reported 0 keeps
      // its key: the server cannot determine this file's duration and asking
      // again will not change the answer.
      if (this.probedDurationKey === item.relativePath) {
        this.probedDurationKey = '';
        this.probedDurationRequest = null;
      }
      return 0;
    });
    return this.probedDurationRequest;
  }

  /**
   * Retries `item` through the server transcoder when the browser cannot play
   * it as video. Two distinct failures are covered:
   *
   *  1. `error` - the source cannot be decoded at all. With <source> children
   *     the spec fires this at the source element (it does not bubble), while a
   *     bare src failure reports on the video element, so the listener goes on
   *     both.
   *  2. `loadedmetadata` with no video track - Chromium will happily play the
   *     audio of a file whose video codec it cannot decode (HEVC in Matroska,
   *     for example) and report success, so no `error` ever fires and the item
   *     appears to "play as an audio file". A decodable video track always
   *     reports a non-zero videoWidth once metadata is loaded; a zero width
   *     means the element has no video to show and the item should go through
   *     the transcoder instead.
   *
   * Audio-only library items are excluded from check 2: they legitimately have
   * no video track and must not be pointlessly transcoded.
   */
  private attachTranscodeFallback(item: MediaItem): void {
    const video = this.videoNode;
    if (!video) {
      return;
    }
    this.detachTranscodeFallback();
    const mayHaveVideoTrack = item.type === MediaType.Video || item.type === MediaType.VR;
    const onError = () => this.retryViaTranscoder(item, 'the browser could not decode it');
    const onLoadedMetadata = () => {
      if (!mayHaveVideoTrack || this.transcodeFallbackAttempted) {
        return;
      }
      if (video.videoWidth === 0) {
        this.retryViaTranscoder(item, 'no decodable video track (audio only)');
      }
    };
    this.transcodeFallbackHandler = onError;
    this.transcodeMetadataHandler = onLoadedMetadata;
    video.addEventListener('error', onError);
    video.addEventListener('loadedmetadata', onLoadedMetadata);
    const source = video.querySelector('source');
    if (source) {
      source.addEventListener('error', onError);
    }
  }

  /**
   * Swaps the current source for the server transcode of `item` and reloads.
   * Runs at most once per item (see transcodeFallbackAttempted) so a transcode
   * that also fails cannot loop back into itself.
   */
  private retryViaTranscoder(item: MediaItem, reason: string): void {
    this.detachTranscodeFallback();
    if (this.transcodeFallbackAttempted) {
      return;
    }
    this.transcodeFallbackAttempted = true;
    // Safari cannot play the chunked fragmented-MP4 transcode through a plain
    // <source> element (it reports networkState NETWORK_NO_SOURCE and never
    // starts, no matter how fast the first fragment arrives). It needs the
    // stream fed through Media Source Extensions instead - a fully separate
    // playback mode (see MseTranscodeService). Hand off there and return; every
    // other browser (Chrome, Firefox, Vivaldi, ...) plays the <source> path
    // below fine and keeps it, untouched. Gated on Safari specifically, not just
    // "MSE available", so the blast radius is the one broken browser.
    if (MseTranscodeService.isSupported() && MseTranscodeService.isSafari()) {
      this.retryViaTranscoderMse(item, reason);
      return;
    }
    // From here on the element plays a forward-only pipe: seeks must restart
    // the stream instead of setting video.currentTime (see onSeek). The first
    // load always starts at the beginning, so the offset is 0.
    this.playingViaTranscoder = true;
    this.transcodeStartOffsetSecs = 0;
    console.warn('[VideoService] cannot play "' + item.name + '" in this browser (' + reason + '); retrying via the server transcoder.');
    this.setVideoSource(this.getTranscodeUrl(item));
    // If the transcode itself fails (server-side transcoding disabled -> 501,
    // ffmpeg missing -> 501, item gone -> 404) the element fires `error` again,
    // but the fallback listeners above are already detached so nothing would
    // surface it and the video would just never start. Watch for that and raise
    // a visible notification instead of failing silently.
    this.attachTranscodeFailureListener();
    this.loadVideo();
    // The transcode stream cannot carry its own duration (see effectiveDuration),
    // so the element will never report one. Ask the server now rather than
    // waiting for a consumer to notice: this runs for every player (the page
    // player and the XR player both reach here), and the answer lands in
    // effectiveDuration for whoever asks next.
    this.getProbedDuration(item);
  }

  /**
   * Safari playback mode for the server transcode - fully separate from the
   * <source>-element path above (see MseTranscodeService). Safari will not play
   * the chunked fragmented-MP4 transcode through a <source> child, so the same
   * stream is instead fetched and fed through Media Source Extensions, driving
   * the element via video.src (an object URL).
   *
   * Everything downstream still works unchanged: playingViaTranscoder is set so
   * effectiveDuration / position reporting / the seek-restart model all behave
   * as they do for the <source> transcode, and the probed duration is fetched
   * for the same reason. The only difference is HOW the bytes reach the element.
   */
  private retryViaTranscoderMse(item: MediaItem, reason: string): void {
    const video = this.videoNode;
    if (!video) {
      return;
    }
    this.playingViaTranscoder = true;
    this.playingViaMse = true;
    this.transcodeStartOffsetSecs = 0;
    console.warn('[VideoService] cannot play "' + item.name + '" in this browser (' + reason + '); retrying via the server transcoder (MSE).');
    // Drop the direct-playback <source> child: the MSE service drives the
    // element through video.src, and a leftover <source> would compete with it.
    this.removeVideoSource();
    this.mseTranscodeService.play(
      video,
      this.getTranscodeUrl(item),
      () => this.reportTranscodeFailure()
    );
    // The transcode stream cannot carry its own duration (see effectiveDuration),
    // so ask the server now, exactly as the <source> path does.
    this.getProbedDuration(item);
  }

  /**
   * Watches the transcode <source>/video for a load failure and, when it
   * happens, raises a visible notification (transcodeFailed$) instead of letting
   * the video silently never start. The regular fallback listeners are detached
   * before the transcode source is swapped in, so without this a 501 (server
   * transcoding disabled / ffmpeg missing) or 404 (item gone) would go
   * unreported and the player would just sit on a black frame.
   */
  private attachTranscodeFailureListener(): void {
    const video = this.videoNode;
    if (!video) {
      return;
    }
    const onTranscodeError = () => this.reportTranscodeFailure();
    this.transcodeFailureHandler = onTranscodeError;
    video.addEventListener('error', onTranscodeError);
    const source = video.querySelector('source');
    if (source) {
      source.addEventListener('error', onTranscodeError);
    }
  }

  /**
   * Publishes a human-readable reason the server transcode could not play the
   * item. When server-side transcoding is switched off in settings (the common
   * case behind a 501, and the one that confused everyone) the message says so
   * explicitly and names the setting; otherwise it stays generic (ffmpeg
   * missing, item gone, network). Guarded so the source+video double `error`
   * event only raises one notification.
   */
  private reportTranscodeFailure(): void {
    if (this.transcodeFailedSubject.value !== null) {
      return;
    }
    const setting = this.settingsService.getSetting('webTranscoding');
    const disabled = setting !== undefined && setting.value === false;
    const message = disabled
      ? 'This video cannot be played in your browser, and server-side transcoding is turned off. Enable "Server-side transcoding" in Settings to play it.'
      : 'This video cannot be played in your browser and the server transcode failed. Check that the proper drivers are installed for your hardware.';
    console.warn('[VideoService] server transcode failed:', message);
    this.transcodeFailedSubject.next(message);
  }

  private detachTranscodeFallback(): void {
    if (this.videoNode) {
      if (this.transcodeFallbackHandler) {
        this.videoNode.removeEventListener('error', this.transcodeFallbackHandler);
        this.videoNode.querySelectorAll('source').forEach(s =>
          s.removeEventListener('error', this.transcodeFallbackHandler!));
      }
      if (this.transcodeMetadataHandler) {
        this.videoNode.removeEventListener('loadedmetadata', this.transcodeMetadataHandler);
      }
      if (this.transcodeFailureHandler) {
        this.videoNode.removeEventListener('error', this.transcodeFailureHandler);
        this.videoNode.querySelectorAll('source').forEach(s =>
          s.removeEventListener('error', this.transcodeFailureHandler!));
      }
    }
    this.transcodeFallbackHandler = null;
    this.transcodeMetadataHandler = null;
    this.transcodeFailureHandler = null;
  }

  removeVideoSource(): void {
    if (this.videoNode) {
      const source = this.videoNode.querySelector('source');
      if (source) {
        this.videoNode.removeChild(source);
      }
    }
    this.detachTranscodeFallback();
  }

  setVideoTitle(title: string): void {
    if (this.videoNode) {
      this.videoNode.setAttribute('title', title);
    }
  }

  clearTitle(): void {
    if (this.videoNode) {
      this.videoNode.removeAttribute('title');
    }
  }

  setPoster(poster: string): void {
    if (this.videoNode) {
      this.videoNode.setAttribute('poster', poster);
    }
  }

  clearPoster(): void {
    if (this.videoNode) {
      this.videoNode.removeAttribute('poster');
    }
  }

  loadVideo(): void {
    if (this.videoNode) {
      this.videoNode.load();
    }
  }

  isItemPlaying(item: MediaItem): boolean {
    return this.playingMediaItemSubject.value?.id == item.id;
  }

  isMediaItemPlaying(): boolean {
    return this.playingMediaItemSubject.value != null;
  }

  unpause(): void {
    if (this.videoNode && this.isMediaItemPlaying()) {
      this.videoNode.play();
      this.isPausedSubject.next(false);
    }
  }

  pause(): void {
    if (this.videoNode && this.isMediaItemPlaying()) {
      this.videoNode.pause();
      this.isPausedSubject.next(true);
    }
  }

  hideVideo(): void {
    this.exitFullscreen()
    this.videoVisible = false;
  }

  showVideo(): void {
    this.videoVisible = true;
  }

  // skipTo(timeInSeconds: number): void {
  //   if (this.videoNode) {
  //     this.videoNode.currentTime = timeInSeconds;
  //     this.playingMediaItemPositionSubject.next(this.videoNode.currentTime);
  //   }
  // }

  /**
   * Reports the playback position. `timeInSeconds` is the element's raw
   * video.currentTime; the offset of a seeked transcode stream (whose
   * timestamps always restart at 0) is added here so every consumer - the
   * throttled media-state sync and currentPosition - sees the true position.
   */
  onPositionChange(timeInSeconds: number) {
    if (this.isMediaItemPlaying() && this.video && this.effectiveDuration > 0) {
      this.playingMediaItemPositionSubject.next(timeInSeconds + this.transcodeStartOffsetSecs);
    }
  }

  /**
   * Seeks to `timeInSeconds` (an absolute position in the media).
   *
   * Direct playback: set video.currentTime - the /media route supports HTTP
   * Range, so the browser seeks natively.
   *
   * Server transcode: the pipe is forward-only (chunked, no Range, timestamps
   * always start at 0), so setting video.currentTime makes Chromium run away
   * with the playhead instead of seeking. Restart the stream at the requested
   * position instead (see restartTranscodeAt).
   */
  onSeek(timeInSeconds: number) {
    if (this.isMediaItemPlaying() && this.video && this.effectiveDuration > 0) {
      if (this.playingViaTranscoder) {
        this.restartTranscodeAt(timeInSeconds);
        return;
      }
      this.video.currentTime = timeInSeconds;
      // this.video.currentTime = (timeInSeconds / 100) * this.video.duration;
      this.onPositionChange(this.video.currentTime);
    }
  }

  /**
   * Restarts the server transcode at `timeInSeconds` - the only way to seek a
   * forward-only pipe. The server seeks the demuxer (-ss before -i, see
   * Transcoder::buildTranscodeArgs); the new stream's timestamps start at 0
   * again, so the target is remembered as the offset every position is read
   * with (positionOffsetSecs). Playback resumes when it was running; a seek
   * while paused just loads the stream at the new position.
   */
  private restartTranscodeAt(timeInSeconds: number): void {
    const item = this.playingMediaItem;
    const video = this.video;
    if (!item || !video) {
      return;
    }
    const target = Math.max(0, Math.min(timeInSeconds, this.effectiveDuration));
    const wasPlaying = !video.paused;
    this.transcodeStartOffsetSecs = target;
    // Safari MSE mode: rebuild the MediaSource around a fresh fetch at the
    // target position (the stream is forward-only, so a seek is a restart).
    // The offset set above keeps position reporting correct for the new
    // stream, whose timestamps start at 0 again.
    if (this.playingViaMse) {
      this.mseTranscodeService.restartAt(
        video,
        this.getTranscodeUrl(item, target),
        () => this.reportTranscodeFailure()
      );
      if (wasPlaying) {
        const playPromise = video.play();
        if (playPromise) {
          playPromise.catch(() => { /* see above */ });
        }
      }
      return;
    }
    this.setVideoSource(this.getTranscodeUrl(item, target));
    this.loadVideo();
    if (wasPlaying) {
      // Seeks come from user gestures (slider, heat map, double tap), so the
      // autoplay policy allows this. The catch only silences the rare
      // rejection - the stream is loaded at the right position either way and
      // the user can press play.
      const playPromise = video.play();
      if (playPromise) {
        playPromise.catch(() => { /* see above */ });
      }
    }
  }

  sendMediaState(): void {
    const playingmediaItem = this.playingMediaItem;
    // if (playing) {
    //   this.websocketService.send('mediaState', {
    //     itemID: playing.id,
    //     playing: playing.playing || false,
    //     time: this.video?.currentTime || 0
    //   });
    // }
    
		if (this.videoNode && playingmediaItem) {
			// debug("[sendMediaState] XTPWeb playingmediaItem: time:"+ videoNode.currentTime);
			this.postMediaState({
				"path": playingmediaItem.path,
				"playing": !this.isPaused,
				// + offset: a seeked transcode stream's timestamps restart at 0,
				// so the raw currentTime understates the true position.
				"currentTime": this.videoNode.currentTime + this.transcodeStartOffsetSecs,
				// effectiveDuration, not videoNode.duration: a transcode reports
				// 0 / Infinity there, and Infinity is not representable in JSON.
				"duration": this.effectiveDuration,
				"playbackSpeed": this.videoNode.playbackRate
			}).subscribe();
		} else {
			// debug("[sendMediaState] XTPWeb playingmediaItem: null: time: 0");
			this.postMediaState({
				"path": undefined,
				"playing": false,
				"currentTime": 0,
				"duration": 0,
				"playbackSpeed": 1.0,
				// Nothing is playing: tell the backend to reset its funscript
				// search state so a later replay of the same item is not
				// deduplicated away (see SyncHandler::searchForFunscript).
				"stopped": true
			}).subscribe();
		}
  }
}
