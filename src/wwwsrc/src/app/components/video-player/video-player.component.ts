import { Component, OnInit, OnDestroy, ViewChild, ViewChildren, QueryList, ElementRef, AfterViewInit, ChangeDetectionStrategy, NgZone } from '@angular/core';
import { DomSanitizer, SafeHtml } from '@angular/platform-browser';

import { FormsModule } from '@angular/forms';
import { Subscription } from 'rxjs';
import { VideoService } from '../../services/video.service';
import { MediaItem } from '../../models/interfaces';
import { MediaListService } from '../../services/media-list-service';
import { WebsocketService } from '../../services/websocket.service';
import { MessageHandlerService } from '../../services/message-handler.service';
import { LocalSettingsService } from '../../services/local-settings.service';
import { MediaItemPropertiesComponent } from '../media-item-properties/media-item-properties.component';
import { MediaItemAltScriptsComponent } from '../media-item-alt-scripts/media-item-alt-scripts.component';
import { MediaListOverlayService } from '../../services/media-list-overlay.service';
import { ScriptStatusComponent } from '../script-status/script-status.component';
import { MotionProfilesComponent } from '../motion-profiles/motion-profiles.component';
import { TCodeCommandsPanelComponent } from '../tcode-commands-panel/tcode-commands-panel.component';
import { ServerService } from '../../services/server.service';
import { SettingsService } from '../../services/settings.service';
import { SettingsComponent } from '../settings/settings.component';
import { AppMenuService } from '../../services/app-menu.service';
import { DeviceConnectionService } from '../../services/device-connection.service';
import { AlertsComponent } from '../alerts/alerts.component';
import { ConfirmDialogComponent } from '../confirm-dialog/confirm-dialog.component';
import { AlertService } from '../../services/alert.service';

@Component({
    selector: 'app-video-player',
    imports: [
      FormsModule, 
      MediaItemPropertiesComponent, 
      MediaItemAltScriptsComponent, 
      ScriptStatusComponent, 
      MotionProfilesComponent, 
      TCodeCommandsPanelComponent, 
      SettingsComponent,
      AlertsComponent,
      ConfirmDialogComponent
    ],
    templateUrl: './video-player.component.html',
    changeDetection: ChangeDetectionStrategy.Eager,
    styleUrl: './video-player.component.css',
    host: { '(document:click)': 'onDocumentClick($event)' }
})
export class VideoPlayerComponent implements OnInit, OnDestroy, AfterViewInit {
  @ViewChild('videoNode', { static: false }) videoNodeRef!: ElementRef<HTMLVideoElement>;
  // Debug playback stats overlay (?stats=1 in the page URL); see
  // startStatsOverlay. Rendered only while the gate is on.
  @ViewChild('statsOverlay', { static: false }) statsOverlayRef?: ElementRef<HTMLDivElement>;
  @ViewChild('progressInput', { static: false }) progressBarNodeRef!: ElementRef<HTMLVideoElement>;
  @ViewChild('progressTooltip', { static: false }) seekToolTipNodeRef!: ElementRef<HTMLVideoElement>;
  @ViewChild('heatmapLine', { static: false }) heatmapLineRef?: ElementRef<HTMLDivElement>;
  // Host for the media list overlay (re-parented here while full screen)
  @ViewChild('fullscreenMediaListHost', { static: false }) fullscreenMediaListHost?: ElementRef<HTMLDivElement>;
  // The controls only exist while the video is visible (inside an @if
  // block), so track them with ViewChildren queries instead of plain
  // ViewChild.
  @ViewChildren('topControls') topControlsQuery?: QueryList<ElementRef<HTMLElement>>;
  @ViewChildren('bottomControls') bottomControlsQuery?: QueryList<ElementRef<HTMLElement>>;

  isPlaying = false;
  isPaused = false;
  isFullScreen = false;
  get controlsVisible(): boolean {
    return this.mediaItem != null && this.m_controlsVisible;
  };
  videoVisible = false;
  videoVisibleEmbedded = true;
  set volume(value: number) {
    this.localSettingsService.setVolume(value);
  }
  get volume(): number {
    return this.m_volume;
  }
  m_volume = 0.5;
  currentTime = '00:00:00';
  duration = '00:00:00';
  durationSecs = 0.0;
  progressTooltipText = "00:00:00";
  loading = false;
  mediaItem: MediaItem | null = null;
  muted: boolean = false;
  m_progress = 0;
  // True while the user is actively dragging the seek slider (see
  // onSeekSliderInput / onSeekSliderChange). While dragging, onTimeUpdate must
  // not overwrite m_progress, or the thumb fights the mouse.
  private isSeeking = false;
  scriptStatusOpen = false;
  get motionProfilesOpen() {
    return this.m_motionProfilesOpen && this.controlsVisible;
  };
  // TCode commands panel (expanding row under the motion profiles row). Same
  // local-toggle pattern as the motion profiles - independent of the landing
  // page's TCode drawer.
  get tcodeCommandsOpen() {
    return this.m_tcodeCommandsOpen && this.controlsVisible;
  };
  mediaSettingsOpen = false;
  altScriptsOpen = false;
  // Media popover (properties + subtitles toggle).
  mediaPopoverOpen = false;
  subtitleEnabled = false;
  get hasSubtitle(): boolean {
    return !!this.mediaItem?.subtitle;
  }
  // Seconds to seek on a double click/tap (left half = backward, right half =
  // forward). Kept in sync with the server "videoIncrement" setting.
  videoIncrementSecs = 10;
  // Double gesture detection: the single click/tap action is delayed so a
  // double gesture can cancel it before it fires.
  private lastTapTime = 0;
  private pendingTapTimer: any = null;
  private pendingClickTimer: any = null;
  private m_motionProfilesOpen = false;
  private m_tcodeCommandsOpen = false;
  // Settings modal (rendered inside the video container so it also shows in
  // full screen). 
  settingsOpen = false;
  // mediaLoaded mirrors the old app-level gate: the modal
  // binds to the server settings, which are only fetched once the media list
  // has loaded.
  mediaLoaded = false;
  get inputDeviceConnected() {
    return this.deviceConnectionService.selectedInputConnected;
  }
  heatmapSvg: string | null = null;
  controlsPinned = false;
  // The heat map SVG is generated by the XTEngine server (trusted). It must
  // be marked safe because the HTML sanitizer only whitelists HTML elements
  // and would strip the svg/rect/path tags.
  heatmapSvgSafe: SafeHtml | null = null;
  disableHeatmap = false;
  get showHeatmap(): boolean {
    return !this.disableHeatmap && this.heatmapSvg !== null;
  }
  disableFullscreenMediaList = false;
  // Debug playback stats overlay. Driven by the persisted "playbackStats"
  // local setting, toggled from the media popover in the player controls;
  // ?stats=1 in the page URL force-enables it as well (handy from a script,
  // or when the controls are not reachable). See startStatsOverlay.
  get statsEnabled(): boolean {
    return this.statsSetting || new URLSearchParams(window.location.search).has('stats');
  }
  private statsSetting = false;
  // Stats overlay tick handle (see startStatsOverlay).
  private statsTimerId: any = null;

  private playRateFocusedAndPinned = false;

  setHeatmapSvg(svg: string | null): void {
    console.log('[heatmap] setHeatmapSvg:', svg ? `svg (${svg.length} chars) for ${this.mediaItem?.name}` : 'cleared for', this.mediaItem?.name);
    this.heatmapSvg = svg;
    this.heatmapSvgSafe = svg ? this.sanitizer.bypassSecurityTrustHtml(svg) : null;
  }

  set progress(value: string) {
    this.m_progress = parseFloat(value);
    this.onSeek(value);
  }
  get progress(): string {
    return String(this.m_progress);
  }

  private hasMotionProfiles = false;
  // True when at least one TCode command is visible (not hidden). The button
  // and its row stay out of the controls entirely with 0 commands.
  private hasTCodeCommands = false;
  private subscriptions: Subscription[] = [];
  private m_controlsVisible = false;
  // The full screen media sheet covers the whole video (controls included),
  // so the cursor must stay visible while it is open even though the
  // controls are hidden (see the .hide-cursor binding in the template).
  mediaSheetVisible = false;
  // Dialog overlay state (from AlertService): while a confirm dialog or a
  // toast is open the cursor must stay visible (see the .hide-cursor
  // binding in the template).
  confirmDialogOpen = false;
  alertsVisible = false;
  private deviceIsPaused = false;
  private heatmapRafId: number | null = null;
  private bottomControlsState: { el: HTMLElement | null; observer: ResizeObserver | null } = { el: null, observer: null };
  private topControlsState: { el: HTMLElement | null; observer: ResizeObserver | null } = { el: null, observer: null };

  constructor(
    private localSettingsService: LocalSettingsService,
    private serverService: ServerService,
    private webSocketService: WebsocketService,
    private messageHandlerService: MessageHandlerService, 
    private deviceConnectionService: DeviceConnectionService,
    private videoService: VideoService,
    private mediaListService: MediaListService,
    private mediaListOverlayService: MediaListOverlayService,
    private sanitizer: DomSanitizer,
    private ngZone: NgZone,
    private appMenuService: AppMenuService,
    private settingsService: SettingsService,
    private alertService: AlertService
  ) {
    this.subscriptions.push(
      this.serverService.serverChannels$.subscribe(settings => {
          if (!settings) {
              return;
          }
          this.hasMotionProfiles = settings.allChannelProfileNames?.length > 1 || false;
      }),
      this.serverService.tcodeCommands$.subscribe(commands => {
          this.hasTCodeCommands = (commands as { hidden: boolean }[] | null)?.some(cmd => !cmd.hidden) || false;
      }),
      this.settingsService.settings$.subscribe(settings => {
        const setting = settings.find(s => s.key === 'videoIncrement');
        if (setting) {
          this.videoIncrementSecs = setting.value;
        }
      }),
      // Live update when the setting is changed from another client/tab.
      this.messageHandlerService.settingChange$.subscribe(v => {
        if (v && v.key === 'videoIncrement') {
          this.videoIncrementSecs = v.value;
        }
      }),
      this.messageHandlerService.stopAllMedia$.subscribe(() => {
        this.stop()
      }),
      this.messageHandlerService.skipToNextAction$.subscribe(v => {
        if(v)
          this.skipToNextAction(v);
      }),
      this.messageHandlerService.skipToMoneyShot$.subscribe(v => {
          this.skipToMoneyShot();
      }),
      this.messageHandlerService.scriptTogglePaused$.subscribe(v => {
        this.deviceIsPaused = v;
      })
    );
  }

  ngOnInit(): void {
    this.subscriptions.push(
      this.videoService.isPlaying$.subscribe(v => { this.isPlaying = v; }),
      this.videoService.isPaused$.subscribe(v => { this.isPaused = v; }),
      this.videoService.isFullScreen$.subscribe(v => {
        this.isFullScreen = v;
        // The embedded (half-height) video is only used when NOT full screen.
        // Syncing from the service (instead of toggling on the
        // fullscreenchange event) also covers the CSS fake full screen mode
        // used on iOS, where no fullscreenchange event fires.
        this.videoVisibleEmbedded = !v;
      }),
      this.videoService.controlsVisible$.subscribe(v => this.m_controlsVisible = v),
      this.videoService.mediaSheetVisible$.subscribe(v => this.mediaSheetVisible = v),
      this.videoService.videoVisible$.subscribe(v => this.videoVisible = v),
      // A server transcode that fails (e.g. server-side transcoding disabled ->
      // 501, or ffmpeg missing) would otherwise leave the video silently stuck on
      // a black frame. Surface the reason as a toast so it is never a mystery.
      this.videoService.transcodeFailed$.subscribe(message => {
        if (message) {
          this.alertService.warning(message);
        }
      }),
      this.videoService.playingMediaItem$.subscribe(v => {
        const previous = this.mediaItem;
        this.mediaItem = v;
        // A new item starts with subtitles on when it has a sidecar (the
        // video service adds the <track> element with default = true).
        this.subtitleEnabled = !!v?.subtitle;
        this.mediaPopoverOpen = false;
        // Only drop the heat map when a *different* video starts (or none).
        // The playing item is re-emitted on metadata updates for the same
        // item, and those must not wipe a heat map that just arrived.
        if (!v || !previous || v.id !== previous.id) {
          this.setHeatmapSvg(null);
        }
      }),
      this.localSettingsService.volume$.subscribe(v => this.m_volume = v),
      this.localSettingsService.mute$.subscribe(v => this.muted = v),
      this.localSettingsService.disableHeatmap$.subscribe(v => this.disableHeatmap = v),
      this.localSettingsService.playbackStats$.subscribe(v => {
        this.statsSetting = v;
        // Start/stop live: the toggle sits in the controls popover, so it can
        // be flipped while a video is playing. The BehaviorSubject fires once
        // immediately here - before the view exists - and startStatsOverlay
        // guards on that (ngAfterViewInit retries once the node is there).
        if (v) {
          this.startStatsOverlay();
        } else {
          this.stopStatsOverlay();
        }
      }),
      this.localSettingsService.disableFullScreenMediaList$.subscribe(v => this.disableFullscreenMediaList = v),
      this.messageHandlerService.heatmap$.subscribe(v => this.setHeatmapSvg(v)),
      this.mediaListService.mediaListDisplayed$.subscribe(list => {
        // undefined until the first load - the same gate the old app-level
        // modal used (the media list's rendered event).
        this.mediaLoaded = list !== undefined;
      }),
      this.appMenuService.settingsToggle$.subscribe(() => {
        if (!this.mediaLoaded) {
          return;
        }
        this.settingsOpen = !this.settingsOpen;
        if (this.settingsOpen) {
          // The app-level modal (external player mode) may still be open from
          // a mode switch - close it so only one settings modal shows.
          this.appMenuService.closeAppSettings();
        }
      }),
      this.localSettingsService.externalStreaming$.subscribe(v => {
        // Switching to external player mode removes this component (and its
        // settings modal) from the DOM. If the settings were open, hand off
        // to the app-level modal so they stay open.
        if (v && this.settingsOpen) {
          this.appMenuService.openAppSettings();
        }
      }),
      this.alertService.confirmDialog$.subscribe(d => this.confirmDialogOpen = d !== null),
      this.alertService.alerts$.subscribe(a => this.alertsVisible = a.length > 0)
    );
  }

  ngAfterViewInit(): void {
    this.videoService.setVideoNode(this.videoNodeRef.nativeElement);
    if (this.fullscreenMediaListHost) {
      this.mediaListOverlayService.registerFullscreenHost(this.fullscreenMediaListHost.nativeElement);
    }
    // The controls are created/destroyed with the video visibility, so watch
    // the queries for changes and observe whichever instance exists.
    this.bottomControlsQuery?.changes.subscribe(() =>
      this.trackControlsHeight(this.bottomControlsQuery, this.bottomControlsState, '--video-controls-height', VideoPlayerComponent.bottomControlsVisualHeight));
    this.topControlsQuery?.changes.subscribe(() =>
      this.trackControlsHeight(this.topControlsQuery, this.topControlsState, '--video-top-controls-height'));
    this.trackControlsHeight(this.bottomControlsQuery, this.bottomControlsState, '--video-controls-height', VideoPlayerComponent.bottomControlsVisualHeight);
    this.trackControlsHeight(this.topControlsQuery, this.topControlsState, '--video-top-controls-height');
    this.startHeatmapLineUpdates();
    if (this.statsEnabled) {
      this.startStatsOverlay();
    }
  }

  ngOnDestroy(): void {
    this.subscriptions.forEach(s => s.unsubscribe());
    this.cancelPendingTap();
    if (this.pendingClickTimer) {
      clearTimeout(this.pendingClickTimer);
      this.pendingClickTimer = null;
    }
    this.videoService.setVideoNode(null);
    this.bottomControlsState.observer?.disconnect();
    this.bottomControlsState.observer = null;
    this.topControlsState.observer?.disconnect();
    this.topControlsState.observer = null;
    this.stopHeatmapLineUpdates();
    this.stopStatsOverlay();
  }

  // Debug playback stats overlay (?stats=1). Once per second it writes, into a
  // corner of the player: which source the element is ACTUALLY playing (the
  // direct /media URL or the server transcode), how many seconds are buffered
  // ahead, the real rendered frame rate (requestVideoFrameCallback fires once
  // per frame the compositor presents - the honest "is the renderer keeping
  // up" number), Chromium's dropped-frame counters and the decoded resolution.
  // A choppy session then tells itself apart without a devtools session:
  //   ahead shrinking      -> the server/network is starving the element
  //   ahead healthy, fps low, dropped climbing -> the renderer/decode is
  //   src = /media/...     -> the element never switched to the transcode
  // Written straight to the DOM outside Angular (like the heat map line), so
  // the tick costs no change detection.
  private startStatsOverlay(): void {
    if (this.statsTimerId !== null) {
      return;
    }
    const video = this.videoNodeRef?.nativeElement;
    if (!video) {
      // View not ready yet (the settings subscription fires before
      // ngAfterViewInit); ngAfterViewInit retries once the node exists.
      return;
    }
    this.ngZone.runOutsideAngular(() => {
      let rvfcCount = 0;
      // Rendered frames per second over the last tick. Re-armed per frame;
      // while paused (or between sources) no frames are presented and the
      // rate reads 0, which is the point.
      const videoAny = video as any;
      if (typeof videoAny.requestVideoFrameCallback === 'function') {
        const countFrame = (): void => {
          rvfcCount++;
          videoAny.requestVideoFrameCallback(countFrame);
        };
        videoAny.requestVideoFrameCallback(countFrame);
      }
      let lastTickAt = performance.now();
      this.statsTimerId = setInterval(() => {
        const now = performance.now();
        const fps = (rvfcCount * 1000) / (now - lastTickAt);
        rvfcCount = 0;
        lastTickAt = now;
        const quality = typeof video.getVideoPlaybackQuality === 'function'
          ? video.getVideoPlaybackQuality() : null;
        const ahead = video.buffered.length
          ? video.buffered.end(video.buffered.length - 1) - video.currentTime : -1;
        // Strip the origin so the line stays short: /transcode/... vs /media/...
        // is the whole point of the first line.
        const src = (video.currentSrc || '(none)').replace(/^https?:\/\/[^/]+/, '');
        const lines = [
          'src ' + src,
          't ' + video.currentTime.toFixed(2) + '  rate ' + video.playbackRate.toFixed(2),
          'ahead ' + (ahead < 0 ? 'n/a' : ahead.toFixed(2)) + 's  fps ' + fps.toFixed(1),
          'dropped ' + (quality ? quality.droppedVideoFrames : '?') + '/' + (quality ? quality.totalVideoFrames : '?'),
          'readyState ' + video.readyState + '  ' + video.videoWidth + 'x' + video.videoHeight,
        ];
        const el = this.statsOverlayRef?.nativeElement;
        if (el) {
          el.textContent = lines.join('\n');
        }
      }, 1000);
    });
  }

  private stopStatsOverlay(): void {
    if (this.statsTimerId !== null) {
      clearInterval(this.statsTimerId);
      this.statsTimerId = null;
    }
  }

  // Moves the heat map's blue progress line with requestAnimationFrame
  // (the video's timeupdate event only fires ~4x/second, which looks
  // choppy). The style is written directly to the DOM outside the Angular
  // zone so it costs nothing per frame.
  private startHeatmapLineUpdates(): void {
    if (this.heatmapRafId !== null) {
      return;
    }
    this.ngZone.runOutsideAngular(() => {
      const tick = (): void => {
        this.heatmapRafId = requestAnimationFrame(tick);
        const line = this.heatmapLineRef?.nativeElement;
        const video = this.videoNodeRef?.nativeElement;
        if (line && video && this.durationSecs > 0) {
          // + positionOffsetSecs: a seeked transcode stream's timestamps start
          // at 0; the offset keeps the line at the true position. While the
          // restarted stream buffers, currentTime reads 0, so the line simply
          // holds at the seek target instead of jumping back to the start.
          line.style.left = ((video.currentTime + this.videoService.positionOffsetSecs) / this.durationSecs) * 100 + '%';
        }
      };
      this.heatmapRafId = requestAnimationFrame(tick);
    });
  }

  private stopHeatmapLineUpdates(): void {
    if (this.heatmapRafId !== null) {
      cancelAnimationFrame(this.heatmapRafId);
      this.heatmapRafId = null;
    }
  }

  // The full screen "drag up for media list" hint pokes above the bottom
  // bar (top: -30px), so the bar's offsetHeight under-reports its visual
  // height. Add the hint's overflow so --video-controls-height covers the
  // full extent (the script status wrapper offsets itself by this
  // variable).
  private static bottomControlsVisualHeight(el: HTMLElement): number {
    const hint = el.querySelector<HTMLElement>('.media-list-hint');
    if (!hint) {
      return el.offsetHeight;
    }
    const overflow = el.getBoundingClientRect().top - hint.getBoundingClientRect().top;
    return el.offsetHeight + Math.max(0, overflow);
  }

  // Exposes a controls bar height as a CSS variable on the video container.
  // The media list overlay sits between the top and bottom controls on touch
  // devices and uses the variables to offset itself by exactly the bar
  // heights, which vary with screen size as the control buttons wrap.
  private trackControlsHeight(
    query: QueryList<ElementRef<HTMLElement>> | undefined,
    state: { el: HTMLElement | null; observer: ResizeObserver | null },
    cssVar: string,
    measure: (el: HTMLElement) => number = (el) => el.offsetHeight
  ): void {
    const el = query?.first?.nativeElement ?? null;
    if (el === state.el) {
      return;
    }
    state.observer?.disconnect();
    state.observer = null;
    state.el = el;
    if (el) {
      state.observer = new ResizeObserver(() => {
        const h = measure(el);
        if (h > 0) {
          document.getElementById('video-container')?.style.setProperty(cssVar, h + 'px');
        }
      });
      state.observer.observe(el);
    }
  }

  // Re-measures a tracked bar's height (see trackControlsHeight) without
  // re-attaching the observer. Used when the bar's visual height changes
  // without its own box changing - e.g. the full screen media list hint
  // appearing/disappearing above the bottom bar.
  private updateControlsHeight(
    state: { el: HTMLElement | null; observer: ResizeObserver | null },
    cssVar: string,
    measure: (el: HTMLElement) => number
  ): void {
    const el = state.el;
    if (!el) {
      return;
    }
    const h = measure(el);
    if (h > 0) {
      document.getElementById('video-container')?.style.setProperty(cssVar, h + 'px');
    }
  }

  onFullScreenChange() {
    this.videoService.onFullScreenChange();
    // The full screen media list hint is added/removed with full screen and
    // pokes above the bottom bar, but the bar's own box doesn't change, so
    // the ResizeObserver won't fire - re-measure once the view has updated.
    setTimeout(() =>
      this.updateControlsHeight(this.bottomControlsState, '--video-controls-height', VideoPlayerComponent.bottomControlsVisualHeight));
  }

  onPlayNext(): void {
    this.mediaListService.playNextVideo();
  }

  onPlayPrevious(): void {
    this.mediaListService.playPreviousVideo();
  }

  onPlay(): void {
    this.videoService.onPlay();
  }

  onPause(): void {
    this.videoService.onPause();
  }

  onStop(): void {
    this.videoService.stopVideo();
  }

  onWaiting() {
    this.loading = true;
  }

  onPlaying() {
    this.loading = false;
  }

  onSkipToMoneyShot(): void {
    //this.mediaService.skipToMoneyShot();
    this.webSocketService.sendSkipToMoneyShot();
  }

  onSkipToNextAction(): void {
    // this.mediaService.skipToNextAction();
    this.webSocketService.sendSkipToNextAction();
  }

  togglePauseAllDeviceActions() {
    this.webSocketService.togglePauseAllDeviceActions();
  }

  skipToMoneyShot(): void {
    const playing = this.videoService.playingMediaItem;
    if (playing) {
      const moneyShotSecs = (playing as any).metaData?.moneyShotSecs;
      if (moneyShotSecs && moneyShotSecs > 0) {
        this.onSeek(moneyShotSecs);
      }
    }
  }

  skipToNextAction(nextAction: number): void {
      this.videoService.onSeek(nextAction);
  }

  onLoadedMetadata(): void {
    this.refreshDuration();
    // A server transcode is a live fragmented MP4 whose mvhd carries no
    // duration (the muxer cannot seek back to patch it), so video.duration is
    // 0 / Infinity and there is nothing to scale the timeline or heat map
    // against. Ask the server for the real one and apply it when it arrives -
    // it will not have arrived by the time metadata is loaded.
    const item = this.mediaItem;
    if (item && this.videoService.effectiveDuration <= 0) {
      this.videoService.getProbedDuration(item).then(() => this.refreshDuration());
    }
  }

  // Sets the displayed duration and the value the heat map line and the seek
  // bar scale against. Uses the service's effectiveDuration, which falls back
  // to the server-probed duration when the element cannot report one.
  private refreshDuration(): void {
    const videoDurationSecs = Math.round(this.videoService.effectiveDuration);
    const time = this.formatTime(videoDurationSecs);
    this.duration = `${time.hours}:${time.minutes}:${time.seconds}`;
    this.durationSecs = videoDurationSecs;
  }

  onTimeUpdate(): void {
    const video = this.videoNodeRef.nativeElement;
    // + positionOffsetSecs: a seeked server transcode restarts its stream at
    // the target position but its timestamps start at 0 again - the service
    // remembers the offset, so the clock and the slider show the true position.
    const position = video.currentTime + this.videoService.positionOffsetSecs;
    const time = this.formatTime(Math.round(position));
    this.currentTime = `${time.hours}:${time.minutes}:${time.seconds}`;
    // Move the slider with playback, but never while the user is dragging it
    // (that would fight the mouse), and never with a non-finite position -
    // a server transcode reports duration Infinity and Chromium can hand back a
    // garbage currentTime mid-seek, which would otherwise shoot the thumb to the
    // end of the bar (see onSeekSliderInput).
    if (!this.isSeeking && isFinite(position)) {
      this.m_progress = position;
    }
    // this.m_progress = video.duration > 0 ? (video.currentTime / video.duration) * 100 : 0;
    this.videoService.onPositionChange(video.currentTime);
  }

  // Seek slider drag: move the thumb with the mouse for visual feedback, but do
  // NOT seek yet. Seeking on every input event of a drag hammers
  // video.currentTime; a server transcode is a non-seekable live pipe (no HTTP
  // Range, always streamed from byte 0 - see HttpHandler::handleTranscodeStream)
  // and Chromium turns those repeated sets into a runaway playhead that shoots
  // across the whole timeline. The real seek happens once, on (change).
  onSeekSliderInput(event: Event): void {
    this.isSeeking = true;
    const value = parseFloat((event.target as HTMLInputElement).value);
    if (isFinite(value)) {
      this.m_progress = value;
    }
  }

  // Seek slider released: seek once to the final position and resume following
  // playback (onTimeUpdate).
  onSeekSliderChange(event: Event): void {
    this.isSeeking = false;
    const value = parseFloat((event.target as HTMLInputElement).value);
    if (isFinite(value)) {
      this.onSeek(String(value));
    }
  }

  // Clicking the heat map seeks the video to the clicked position and the blue
  // progress line follows the new time via onTimeUpdate.
  onHeatmapClick(event: MouseEvent): void {
    if (!this.durationSecs) {
      return;
    }
    const rect = (event.currentTarget as HTMLElement).getBoundingClientRect();
    if (rect.width <= 0) {
      return;
    }
    const ratio = Math.min(1, Math.max(0, (event.clientX - rect.left) / rect.width));
    this.onSeek(String(ratio * this.durationSecs));
  }

  // updateSeekTooltip uses the position of the mouse on the progress bar to
  // roughly work out what point in the video the user will skip to if
  // the progress bar is clicked at that point
  updateSeekTooltip(event: MouseEvent) {
    const progressBar = this.progressBarNodeRef.nativeElement;
    const seekToolTip = this.seekToolTipNodeRef.nativeElement;
    const maxvalue = progressBar.getAttribute('max') || "0";
    const skipTo = Math.round(
      (event.offsetX / progressBar.clientWidth) *
      parseInt(maxvalue, 10)
    );
    seekToolTip.setAttribute('data-seek', String(skipTo));
    const t = this.formatTime(skipTo);
    this.progressTooltipText = `${t.hours}:${t.minutes}:${t.seconds}`;
    const rect = progressBar.getBoundingClientRect();
    seekToolTip.style.left = `${event.pageX - rect.left}px`;
  }

  onVideoEnd(): void {
    this.playNext();
  }

  togglePause(): void {
    this.videoService.togglePause();
  }

  // Clicking the video toggles pause, but only for real mouse clicks. On touch
  // devices a tap fires touchstart followed by a synthetic click, so we record
  // the touch time and ignore the click if a touch just happened.
  private lastVideoTouchTime = 0;
  // Set after a sheet drag gesture so the trailing synthetic click (mouse drag
  // release) isn't misread as a pause.
  private lastSheetGestureTime = 0;

  // Full screen media sheet gesture state. The gestures are attached to the
  // video container (the full screen element) so they work over both the video
  // (sheet closed) and the sheet itself (sheet open). A vertical drag past the
  // threshold opens (up) / closes (down) the sheet; a tap (no movement) toggles
  // the controls. The threshold keeps taps from being read as drags.
  private static readonly SHEET_DRAG_THRESHOLD = 40; // px
  private sheetTouchStartY = 0;
  private sheetTouchDragged = false;
  private sheetMouseStartY = 0;
  private sheetMouseDragging = false;
  // True while a touch that started on the player controls is in flight, so the
  // container-level tap handler doesn't double-toggle the controls on top of the
  // control's own touchstart handler.
  private touchOnControls = false;

  // Gestures that start on the player controls (buttons, sliders) or on the
  // dialog overlays (confirm dialog / toasts) are left alone - they must not
  // drive the sheet, toggle the controls, or seek the video.
  private isOnControls(target: EventTarget | null): boolean {
    return !!(target as HTMLElement | null)?.closest?.('.video-controls, .confirm-dialog, .alerts-container');
  }

  // The media list's scroll element. The "down" (close) gesture only fires when
  // the list is scrolled to the top, so scrolling the list down doesn't
  // accidentally close the sheet (standard pull-to-close behaviour).
  private mediaListAtTop(): boolean {
    const list = document.querySelector('.media-list') as HTMLElement | null;
    return !list || list.scrollTop <= 0;
  }

  private toggleControlsOnTap(): void {
    if (this.controlsVisible) {
      this.videoService.hideControls();
    } else {
      this.videoService.showControls();
    }
  }

  // Touch: a tap toggles the controls; a vertical drag past the threshold
  // opens (up) / closes (down) the full screen media sheet. We deliberately do
  // NOT preventDefault() here so the browser's system gestures (e.g. Android's
  // edge-swipe to exit full screen) keep working.
  onVideoTouchStart(event: TouchEvent): void {
    this.lastVideoTouchTime = Date.now();
    this.touchOnControls = this.isOnControls(event.target);
    if (this.touchOnControls) {
      this.cancelPendingTap();
      return; // let the control's own handler deal with it
    }
    if (!this.isFullScreen || !this.videoVisible) {
      // Not full screen: a tap toggles the controls (existing behaviour),
      // delayed so a double tap can cancel it and seek instead.
      this.onTapGesture(event.touches[0].clientX, event.touches[0].clientY);
      return;
    }
    this.sheetTouchStartY = event.touches[0].clientY;
    this.sheetTouchDragged = false;
  }

  onVideoTouchMove(event: TouchEvent): void {
    if (!this.isFullScreen || !this.videoVisible || this.sheetTouchDragged) {
      return;
    }
    const deltaY = this.sheetTouchStartY - event.touches[0].clientY; // + = up
    if (Math.abs(deltaY) > VideoPlayerComponent.SHEET_DRAG_THRESHOLD) {
      this.sheetTouchDragged = true;
      this.lastSheetGestureTime = Date.now();
      this.cancelPendingTap();
      if (deltaY > 0) {
        this.videoService.openMediaSheet();
      } else if (this.mediaListAtTop()) {
        this.videoService.closeMediaSheet();
      }
    }
  }

  onVideoTouchEnd(event: TouchEvent): void {
    if (this.touchOnControls) {
      this.touchOnControls = false;
      this.cancelPendingTap();
      return;
    }
    if (!this.isFullScreen || !this.videoVisible) {
      return;
    }
    if (this.sheetTouchDragged) {
      // It was a drag, not a tap - don't toggle the controls.
      this.sheetTouchDragged = false;
      this.cancelPendingTap();
      return;
    }
    const touch = event.changedTouches[0];
    if (touch) {
      this.onTapGesture(touch.clientX, touch.clientY);
    }
  }

  // A tap on the video (outside the controls): a single tap toggles the
  // controls, a double tap seeks by the video increment (left half backward,
  // right half forward). The single tap action is delayed so the double tap
  // can cancel it.
  private onTapGesture(clientX: number, clientY: number): void {
    const now = Date.now();
    if (now - this.lastTapTime < 300) {
      // Second tap of a double tap: cancel the pending single tap action and
      // seek.
      this.cancelPendingTap();
      this.lastTapTime = 0;
      this.seekByTapSide(clientX, clientY);
      return;
    }
    this.lastTapTime = now;
    this.cancelPendingTap();
    this.pendingTapTimer = setTimeout(() => {
      this.pendingTapTimer = null;
      this.toggleControlsOnTap();
    }, 300);
  }

  private cancelPendingTap(): void {
    if (this.pendingTapTimer) {
      clearTimeout(this.pendingTapTimer);
      this.pendingTapTimer = null;
    }
  }

  // Open the full screen media sheet (from the media list button on the
  // controls).
  openMediaSheet(): void {
    this.videoService.openMediaSheet();
  }

  // Desktop: a vertical mouse drag past the threshold opens (up) / closes
  // (down) the full screen media sheet.
  onSheetMouseDown(event: MouseEvent): void {
    if (!this.isFullScreen || !this.videoVisible) {
      return;
    }
    if (this.isOnControls(event.target)) {
      return;
    }
    this.sheetMouseStartY = event.clientY;
    this.sheetMouseDragging = true;
  }

  onSheetMouseMove(event: MouseEvent): void {
    if (!this.sheetMouseDragging) {
      return;
    }
    const deltaY = this.sheetMouseStartY - event.clientY; // + = up
    if (Math.abs(deltaY) > VideoPlayerComponent.SHEET_DRAG_THRESHOLD) {
      this.sheetMouseDragging = false;
      this.lastSheetGestureTime = Date.now();
      if (deltaY > 0) {
        this.videoService.openMediaSheet();
      } else if (this.mediaListAtTop()) {
        this.videoService.closeMediaSheet();
      }
    }
  }

  onSheetMouseUp(): void {
    this.sheetMouseDragging = false;
  }

  onVideoClick(event: MouseEvent): void {
    if (Date.now() - this.lastVideoTouchTime < 500) {
      return;
    }
    if (Date.now() - this.lastSheetGestureTime < 500) {
      return;
    }
    // Delay the single click action so a double click can cancel it and seek
    // instead (see onVideoDblClick).
    if (this.pendingClickTimer) {
      clearTimeout(this.pendingClickTimer);
      this.pendingClickTimer = null;
    }
    this.pendingClickTimer = setTimeout(() => {
      this.pendingClickTimer = null;
      this.togglePause();
    }, 250);
  }

  onVideoDblClick(event: MouseEvent): void {
    if (Date.now() - this.lastVideoTouchTime < 500) {
      return;
    }
    if (Date.now() - this.lastSheetGestureTime < 500) {
      return;
    }
    if (this.pendingClickTimer) {
      clearTimeout(this.pendingClickTimer);
      this.pendingClickTimer = null;
    }
    this.seekByTapSide(event.clientX, event.clientY);
  }

  // Seek by the video increment: left half of the video = backward,
  // right half = forward.
  seekByTapSide(clientX: number, clientY: number): void {
    const video = this.videoService.video;
    if (!video) {
      return;
    }
    // effectiveDuration: a transcode reports 0 / Infinity on video.duration.
    const duration = this.videoService.effectiveDuration;
    if (!duration) {
      return;
    }
    const rect = video.getBoundingClientRect();
    if (rect.width <= 0) {
      return;
    }
    const direction = clientX < rect.left + rect.width / 2 ? -1 : 1;
    // True position = raw currentTime + the offset of a seeked transcode
    // stream (whose timestamps restart at 0), so the increment is applied to
    // where the user actually is, not to the stream-relative time.
    const position = video.currentTime + this.videoService.positionOffsetSecs;
    const newTime = Math.max(0, Math.min(duration, position + direction * this.videoIncrementSecs));
    this.videoService.onSeek(newTime);
  }

  stop() {
    this.setHeatmapSvg(null);
    this.videoService.stopVideo();
  }

  toggleFullScreen(): void {
    this.videoService.toggleFullScreen();
  }

  toggleMute(): void {
    this.localSettingsService.setMute(!this.muted);
  }

  playNext(): void {
    this.mediaListService.playNextVideo();
  }

  playPrevious(): void {
    this.mediaListService.playPreviousVideo();
  }

  // volumeUp(): void {
  //   this.videoService.volumeUp();
  // }

  // volumeDown(): void {
  //   this.videoService.volumeDown();
  // }

  setPlayRate(value: string): void {
    const valueNum = parseFloat(value);
    this.videoService.setPlayRate(valueNum);
    this.videoService.showControls();
  }

  onPlayRateFocus() {
    if(!this.controlsPinned) {
      this.playRateFocusedAndPinned = true;
      this.toggleControlsPin();
    }
  }
  onPlayRateBlur() {
    if(this.playRateFocusedAndPinned) {
      this.toggleControlsPin();
      this.playRateFocusedAndPinned = false;
    }
  }

  onSeek(valueString: string): void {
    // const value = parseFloat((event.target as HTMLInputElement).value);
    const value = parseFloat(valueString);
    this.videoService.onSeek(value);
  }

  showControls(): void {
    // A mobile tap fires a synthetic mousemove right after touchstart, which would
    // immediately re-show the controls we just hid on the second tap. Ignore the
    // call if a touch just happened.
    if (Date.now() - this.lastVideoTouchTime < 500) {
      return;
    }
    if(this.videoVisible)
      this.videoService.showControls();
  }

  hideControls(): void {
    this.videoService.hideControls();
  }

  hideControlsDebounce(): void {
    this.videoService.hideControlsDebounce();
  }

  // Pin: while pinned the player holds a keep-alive on the controls, so the
  // auto-hide (mouse idle / touch) never hides them. Unpinning releases it.
  toggleControlsPin(): void {
    this.controlsPinned = !this.controlsPinned;
    if (this.controlsPinned) {
      this.videoService.showControls(true);
    } else {
      this.videoService.hideControlsDebounce(true);
    }
  }

  isVideoFixedLowHeight(): boolean {
    return document.documentElement.clientHeight < 600 && !this.isFullScreen && this.videoVisible;
  }

  openMediaSettings(): void {
    if (!this.mediaItem) {
      return;
    }
    this.mediaPopoverOpen = false;
    this.mediaSettingsOpen = true;
  }

  onSettings(): void {
    this.mediaPopoverOpen = false;
    this.appMenuService.openSettings();
  }

  closeMediaSettings(): void {
    this.mediaSettingsOpen = false;
  }

  toggleMediaPopover(): void {
    this.mediaPopoverOpen = !this.mediaPopoverOpen;
  }

  // Closes the media popover when clicking anywhere outside of it.
  onDocumentClick(event: MouseEvent): void {
    if (!this.mediaPopoverOpen) {
      return;
    }
    const target = event.target as HTMLElement | null;
    if (target && !target.closest('.media-popover')) {
      this.mediaPopoverOpen = false;
    }
  }

  // Toggles the <track> element added by the video service for items that
  // have a subtitle sidecar.
  toggleSubtitles(): void {
    if (!this.hasSubtitle) {
      return;
    }
    this.subtitleEnabled = !this.subtitleEnabled;
    const video = this.videoNodeRef?.nativeElement;
    const track = video?.textTracks?.[0];
    if (track) {
      track.mode = this.subtitleEnabled ? 'showing' : 'hidden';
    }
  }

  // Toggles the debug playback stats overlay (persisted local setting; see
  // startStatsOverlay). The popover checkbox mirrors statsEnabled.
  togglePlaybackStats(): void {
    this.localSettingsService.setPlaybackStats(!this.statsSetting);
  }

  openAltScripts(): void {
    if (!this.mediaItem) {
      return;
    }
    this.altScriptsOpen = true;
  }

  closeAltScripts(): void {
    this.altScriptsOpen = false;
  }

  // The script status panel is rendered in-flow inside the video container
  // (see .script-status-panel) - it just toggles its visibility here.
  toggleScriptStatus(): void {
    this.scriptStatusOpen = !this.scriptStatusOpen;
  }

  // The motion profiles panel is rendered in-flow inside the video container
  // (see .motion-profiles-panel) - it just toggles its visibility here.
  toggleMotionProfiles(): void {
    this.m_motionProfilesOpen = !this.m_motionProfilesOpen;
  }

  // The TCode commands panel is rendered in-flow inside the video container
  // (expanding row under the motion profiles row) - it just toggles its
  // visibility here.
  toggleTCodeCommands(): void {
    this.m_tcodeCommandsOpen = !this.m_tcodeCommandsOpen;
  }
  
  private formatTime(timeInSeconds: number): { hours: string; minutes: string; seconds: string } {
    if (!timeInSeconds) {
      return { hours: '00', minutes: '00', seconds: '00' };
    }
    const hours = Math.floor(timeInSeconds / 3600);
    const minutes = Math.floor((timeInSeconds % 3600) / 60);
    const seconds = Math.floor(timeInSeconds % 60);
    return {
      hours: hours < 10 ? '0' + hours : String(hours),
      minutes: minutes < 10 ? '0' + minutes : String(minutes),
      seconds: seconds < 10 ? '0' + seconds : String(seconds),
    };
  }
}